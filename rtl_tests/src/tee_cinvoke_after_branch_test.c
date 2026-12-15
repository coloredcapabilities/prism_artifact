/*
 * tee_cinvoke_after_branch_test.c — cinvoke immediately after branches.
 *
 * Tests pipeline behavior when cinvoke follows immediately after taken/
 * not-taken branches. The branch predictor may speculatively fetch past
 * the cinvoke, and the TEE redirect logic must correctly squash those.
 *
 * Pattern:
 *   - Taken branch → cinvoke (branch resolves, then cinvoke redirect)
 *   - Not-taken branch → cinvoke (straight-line into cinvoke)
 *   - Loop back-edge → cinvoke (predictor likely predicts taken)
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_cinvoke_after_branch_test OUT=tee_after_branch
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (counter A wrong)
 * tohost = 5: FAIL (counter B wrong)
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 6

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t counter_a = 0;
volatile uint64_t counter_b = 0;

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_br_a(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, counter_a       \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "cld   a3, 0(ca0)           \n"
        "addi  a3, a3, 1            \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_br_a_end(void) { __asm__ volatile("nop"); }

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_br_b(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, counter_b       \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "cld   a3, 0(ca0)           \n"
        "addi  a3, a3, 1            \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_br_b_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t a_base = (uint64_t)(uintptr_t)&tee_enclave_br_a;
    uint64_t a_top  = (uint64_t)(uintptr_t)&tee_enclave_br_a_end;
    uint64_t b_base = (uint64_t)(uintptr_t)&tee_enclave_br_b;
    uint64_t b_top  = (uint64_t)(uintptr_t)&tee_enclave_br_b_end;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(a_base);
    csrw_tee_cam_top(a_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

    csrw_tee_cam_idx(1);
    csrw_tee_cam_base(b_base);
    csrw_tee_cam_top(b_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | (TEE_OTYPE + 1));

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability ddc = __builtin_cheri_global_data_get();

    void *__capability code_a = __builtin_cheri_address_set(pcc, a_base);
    code_a = __builtin_cheri_bounds_set(code_a, a_top - a_base);
    code_a = __builtin_cheri_cc_set_type(code_a, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability data_a = ddc;
    data_a = __builtin_cheri_perms_and(data_a, ~(uint64_t)0x2);
    data_a = __builtin_cheri_cc_set_type(data_a, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability code_b = __builtin_cheri_address_set(pcc, b_base);
    code_b = __builtin_cheri_bounds_set(code_b, b_top - b_base);
    code_b = __builtin_cheri_cc_set_type(code_b, TEE_OTYPE_OF(TEE_OTYPE + 1));

    void *__capability data_b = ddc;
    data_b = __builtin_cheri_perms_and(data_b, ~(uint64_t)0x2);
    data_b = __builtin_cheri_cc_set_type(data_b, TEE_OTYPE_OF(TEE_OTYPE + 1));

    if (!__builtin_cheri_tag_get(code_a) || !__builtin_cheri_tag_get(data_a) ||
        !__builtin_cheri_tag_get(code_b) || !__builtin_cheri_tag_get(data_b)) {
        tohost = 9;
        while(1);
    }

    /*
     * Pattern 1: Taken branch immediately before cinvoke (8 iterations).
     * The branch predictor will see the loop branch, then cinvoke.
     */
    for (int i = 0; i < 8; i++) {
        volatile int cond = (i & 1);  /* alternating taken/not-taken */
        if (cond) {
            /* taken branch → cinvoke A */
            __asm__ volatile(
                "cllc    ca2, 1f      \n"
                "cinvoke %0, %1       \n"
                "1:                   \n"
                :: "C"(code_a), "C"(data_a)
                : "ra", "a0", "a1", "a2", "a3", "memory"
            );
        } else {
            /* not-taken (fall through) → cinvoke B */
            __asm__ volatile(
                "cllc    ca2, 1f      \n"
                "cinvoke %0, %1       \n"
                "1:                   \n"
                :: "C"(code_b), "C"(data_b)
                : "ra", "a0", "a1", "a2", "a3", "memory"
            );
        }
    }

    /*
     * Pattern 2: Tight loop with cinvoke at the end of each iteration.
     * Loop back-edge prediction + cinvoke redirect in same cycle window.
     */
    for (int i = 0; i < 8; i++) {
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_a), "C"(data_a)
            : "ra", "a0", "a1", "a2", "a3", "memory"
        );
    }

    /* Expected: counter_a = 4 (pattern 1 odd) + 8 (pattern 2) = 12 */
    /* Expected: counter_b = 4 (pattern 1 even) */
    if (counter_a != 12) {
        tohost = 3;
        while(1);
    }
    if (counter_b != 4) {
        tohost = 5;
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
