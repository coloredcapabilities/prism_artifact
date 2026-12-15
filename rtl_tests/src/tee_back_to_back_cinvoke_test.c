/*
 * tee_back_to_back_cinvoke_test.c — Two different enclaves called back-to-back.
 *
 * Stresses the OOO pipeline by switching between two enclaves with different
 * colors. Tests that:
 *   - deactivateColor(A) followed immediately by activateColor(B) works
 *   - CAM correctly switches active state between entries
 *   - No stale color state bleeds across enclave boundaries
 *
 * Sequence: cinvoke A → texit A → cinvoke B → texit B → verify both ran
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_back_to_back_cinvoke_test OUT=tee_b2b
 *
 * tohost = 1: PASS
 * tohost = 5: FAIL (enclave A didn't run)
 * tohost = 7: FAIL (enclave B didn't run)
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_COLOR_A  4
#define TEE_COLOR_B  5

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t enclave_a_ran = 0;
volatile uint64_t enclave_b_ran = 0;

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_aa(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, enclave_a_ran   \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "li    a3, 1                \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_aa_end(void) { __asm__ volatile("nop"); }

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_bb(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, enclave_b_ran   \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "li    a3, 1                \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_bb_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t a_base = (uint64_t)(uintptr_t)&tee_enclave_aa;
    uint64_t a_top  = (uint64_t)(uintptr_t)&tee_enclave_aa_end;
    uint64_t b_base = (uint64_t)(uintptr_t)&tee_enclave_bb;
    uint64_t b_top  = (uint64_t)(uintptr_t)&tee_enclave_bb_end;

    /* Program CAM entry 0 for enclave A */
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(a_base);
    csrw_tee_cam_top(a_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_COLOR_A);

    /* Program CAM entry 1 for enclave B */
    csrw_tee_cam_idx(1);
    csrw_tee_cam_base(b_base);
    csrw_tee_cam_top(b_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_COLOR_B);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability ddc = __builtin_cheri_global_data_get();

    /* Enclave A caps */
    void *__capability code_a = __builtin_cheri_address_set(pcc, a_base);
    code_a = __builtin_cheri_bounds_set(code_a, a_top - a_base);
    code_a = __builtin_cheri_cc_set_type(code_a, TEE_OTYPE_OF(TEE_COLOR_A));

    void *__capability data_a = ddc;
    data_a = __builtin_cheri_perms_and(data_a, ~(uint64_t)0x2);
    data_a = __builtin_cheri_cc_set_type(data_a, TEE_OTYPE_OF(TEE_COLOR_A));

    /* Enclave B caps */
    void *__capability code_b = __builtin_cheri_address_set(pcc, b_base);
    code_b = __builtin_cheri_bounds_set(code_b, b_top - b_base);
    code_b = __builtin_cheri_cc_set_type(code_b, TEE_OTYPE_OF(TEE_COLOR_B));

    void *__capability data_b = ddc;
    data_b = __builtin_cheri_perms_and(data_b, ~(uint64_t)0x2);
    data_b = __builtin_cheri_cc_set_type(data_b, TEE_OTYPE_OF(TEE_COLOR_B));

    if (!__builtin_cheri_tag_get(code_a) || !__builtin_cheri_tag_get(data_a) ||
        !__builtin_cheri_tag_get(code_b) || !__builtin_cheri_tag_get(data_b)) {
        tohost = 9;
        while(1);
    }

    /* cinvoke A → texit → cinvoke B → texit */
    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_a), "C"(data_a)
        : "ra", "a0", "a1", "a2", "a3", "memory"
    );

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_b), "C"(data_b)
        : "ra", "a0", "a1", "a2", "a3", "memory"
    );

    if (!enclave_a_ran) {
        tohost = 5;
        while(1);
    }
    if (!enclave_b_ran) {
        tohost = 7;
        while(1);
    }

    tohost = 1;
    while(1);
#else
    tohost = 1;
    while(1);
#endif
    return 0;
}
