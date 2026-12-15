/*
 * tee_multi_enclave_test.c — Sequential entry into two enclaves.
 *
 * Tests: cinvoke A → branch inside A → texit → cinvoke B → branch inside B → texit.
 * This stresses the pipeline's handling of TEE otype transitions between two
 * different colors, branch prediction pollution across enclave boundaries, and
 * proper CAM activate/deactivate sequencing.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_multi_enclave_test OUT=tee_multi_enclave
 *
 * tohost = 1:  PASS
 * tohost = 3:  FAIL (enclave A didn't complete)
 * tohost = 5:  FAIL (enclave A wrong result)
 * tohost = 7:  FAIL (enclave B didn't complete)
 * tohost = 9:  FAIL (enclave B wrong result)
 * tohost = 11: FAIL (cap tag lost)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_COLOR_A  1
#define TEE_COLOR_B  2

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t result_a = 0;
volatile uint64_t result_b = 0;

/*
 * Enclave A (color 1): loop i=1..4, acc += i → result = 10
 * Uses DDC for writing result (uncolored, M-mode bypass).
 */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enc_a(void)
{
    __asm__ volatile(
        "li    a1, 0                \n"  /* acc = 0 */
        "li    a5, 1                \n"  /* i = 1 */
        "li    a4, 5                \n"  /* limit */
        "100:                       \n"
        "add   a1, a1, a5           \n"  /* acc += i */
        "addi  a5, a5, 1            \n"  /* i++ */
        "blt   a5, a4, 100b        \n"  /* loop */
        /* Store result via DDC */
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, result_a        \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "csd   a1, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enc_a_end(void) { __asm__ volatile("nop"); }

/*
 * Enclave B (color 2): loop i=1..4, acc += i*2 → result = 20
 * Uses DDC for writing result (uncolored, M-mode bypass).
 */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enc_b(void)
{
    __asm__ volatile(
        "li    a1, 0                \n"  /* acc = 0 */
        "li    a5, 1                \n"  /* i = 1 */
        "li    a4, 5                \n"  /* limit */
        "200:                       \n"
        "slli  a3, a5, 1            \n"  /* a3 = i*2 */
        "add   a1, a1, a3           \n"  /* acc += i*2 */
        "addi  a5, a5, 1            \n"  /* i++ */
        "blt   a5, a4, 200b        \n"  /* loop */
        /* Store result via DDC */
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, result_b        \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "csd   a1, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enc_b_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t a_base = (uint64_t)(uintptr_t)&tee_enc_a;
    uint64_t a_top  = (uint64_t)(uintptr_t)&tee_enc_a_end;
    uint64_t b_base = (uint64_t)(uintptr_t)&tee_enc_b;
    uint64_t b_top  = (uint64_t)(uintptr_t)&tee_enc_b_end;

    /* Program CAM entry 0 for enclave A (color 1) */
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(a_base);
    csrw_tee_cam_top(a_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_COLOR_A);

    /* Program CAM entry 1 for enclave B (color 2) */
    csrw_tee_cam_idx(1);
    csrw_tee_cam_base(b_base);
    csrw_tee_cam_top(b_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_COLOR_B);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability ddc = __builtin_cheri_global_data_get();

    /* Create sealed caps for enclave A */
    void *__capability code_a = __builtin_cheri_address_set(pcc, a_base);
    code_a = __builtin_cheri_bounds_set(code_a, a_top - a_base);
    code_a = __builtin_cheri_cc_set_type(code_a, TEE_OTYPE_OF(TEE_COLOR_A));

    void *__capability data_a = ddc;
    data_a = __builtin_cheri_perms_and(data_a, ~(uint64_t)0x2);
    data_a = __builtin_cheri_cc_set_type(data_a, TEE_OTYPE_OF(TEE_COLOR_A));

    /* Create sealed caps for enclave B */
    void *__capability code_b = __builtin_cheri_address_set(pcc, b_base);
    code_b = __builtin_cheri_bounds_set(code_b, b_top - b_base);
    code_b = __builtin_cheri_cc_set_type(code_b, TEE_OTYPE_OF(TEE_COLOR_B));

    void *__capability data_b = ddc;
    data_b = __builtin_cheri_perms_and(data_b, ~(uint64_t)0x2);
    data_b = __builtin_cheri_cc_set_type(data_b, TEE_OTYPE_OF(TEE_COLOR_B));

    if (!__builtin_cheri_tag_get(code_a) || !__builtin_cheri_tag_get(data_a) ||
        !__builtin_cheri_tag_get(code_b) || !__builtin_cheri_tag_get(data_b)) {
        tohost = 11;
        while(1);
    }

    /* Enter enclave A */
    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_a), "C"(data_a)
        : "ra", "a0", "a1", "a2", "a3", "a4", "a5", "memory"
    );

    /* Verify enclave A result: sum(1..4) = 10 */
    if (result_a == 0) {
        tohost = 3;
        while(1);
    }
    if (result_a != 10) {
        tohost = 5;
        while(1);
    }

    /* Enter enclave B */
    __asm__ volatile(
        "cllc    ca2, 2f      \n"
        "cinvoke %0, %1       \n"
        "2:                   \n"
        :: "C"(code_b), "C"(data_b)
        : "ra", "a0", "a1", "a2", "a3", "a4", "a5", "memory"
    );

    /* Verify enclave B result: sum(2,4,6,8) = 20 */
    if (result_b == 0) {
        tohost = 7;
        while(1);
    }
    if (result_b != 20) {
        tohost = 9;
        while(1);
    }

    tohost = 1;  /* PASS */
    while(1);
#else
    tohost = 1;
    while(1);
#endif
    return 0;
}
