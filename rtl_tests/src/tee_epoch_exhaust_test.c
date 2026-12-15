/*
 * tee_epoch_exhaust_test.c — Stress epoch allocation across many cinvokes.
 *
 * Each TEE cinvoke consumes one epoch (incrementEpoch in doTeeCCallRedirect).
 * With NUM_EPOCHS=4, after 3 cinvokes we need prev_checked_epoch to advance
 * or incrementEpoch will block. This test does many rapid cinvoke/texit to
 * verify epoch recycling works under pressure.
 *
 * Also tests that texit (which may mispredict and redirect from ALU) doesn't
 * consume an extra epoch that could cause exhaustion.
 *
 * Does 64 cinvoke/texit pairs — well over any reasonable NUM_EPOCHS.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_epoch_exhaust_test OUT=tee_epoch_exhaust
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (counter mismatch)
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE    2
#define NUM_ITERS   64

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t counter = 0;

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_epoch(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, counter         \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "cld   a3, 0(ca0)           \n"
        "addi  a3, a3, 1            \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_epoch_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_epoch;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_epoch_end;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enclave_top - enclave_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = ddc;
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) {
        tohost = 9;
        while(1);
    }

    /* Tight cinvoke/texit loop — maximal epoch pressure */
    for (int i = 0; i < NUM_ITERS; i++) {
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_cap), "C"(data_cap)
            : "ra", "a0", "a1", "a2", "a3", "memory"
        );
    }

    if (counter != NUM_ITERS) {
        tohost = 3;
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
