/*
 * tee_transition_cycles_test.c — Cycle cost of PRISM domain transitions on Toooba.
 *
 * Runs in M-mode (Bluesim/FPGA). Programs one HAM entry via the HMM CSRs,
 * builds hue-sealed code/data capabilities, then measures with mcycle:
 *   (a) N iterations of a plain capability call/return (cjalr + cret) to a
 *       function that immediately returns — the ordinary call baseline;
 *   (b) N iterations of cinvoke -> enclave -> texit — the PRISM round trip
 *       (HAM activate on entry, deactivate on exit, no trap, no monitor).
 * Reports both per-iteration cycle counts in the tohost word:
 *   [63:32] cycles per cinvoke+texit round trip, [31:8] cycles per plain call,
 *   [7:0] = 1 (PASS). run_tee_rtl_tests.sh decodes it.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_transition_cycles_test OUT=tee_transition_cycles
 *
 * tohost low byte = 1: PASS (cycle counts in the upper bits)
 * tohost = 5: FAIL (CAM write readback)
 * tohost = 7: FAIL (capability tag lost)
 * tohost = 9: FAIL (enclave did not run on every iteration)
 */
#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 1
#define ITERS 1000
#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;
static volatile uint64_t entries;      /* incremented by the enclave on every entry */

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }
static inline uint64_t csrr_tee_cam_color(void)   { uint64_t v; __asm__ volatile("csrr %0, 0x396" : "=r"(v)); return v; }
static inline uint64_t rdcycle(void)              { uint64_t v; __asm__ volatile("csrr %0, mcycle" : "=r"(v)); return v; }

/* Enclave: count the entry, then texit through ca2 (x12). */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_code(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc        \n"
        "cllc  ca3, entries        \n"
        "cgetaddr a3, ca3          \n"
        "csetaddr ca0, ca0, a3     \n"
        "cld   a3, 0(ca0)          \n"
        "addi  a3, a3, 1           \n"
        "csd   a3, 0(ca0)          \n"
        TEXIT("x12"));
}
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_end(void) { __asm__ volatile("nop"); }

/* Baseline callee: plain capability-mode function that returns immediately. */
__attribute__((noinline, optnone)) void plain_callee(void) { __asm__ volatile("" ::: "memory"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_code;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_end;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    uint64_t color_val = ((uint64_t)1 << 16) | TEE_OTYPE;        /* valid=1, hue=1 */
    csrw_tee_cam_color(color_val);
    if (csrr_tee_cam_color() != color_val) { tohost = 5; while (1); }

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enclave_top - enclave_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));
    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = __builtin_cheri_address_set(ddc, enclave_base);
    data_cap = __builtin_cheri_bounds_set(data_cap, enclave_top - enclave_base);
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));
    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) { tohost = 7; while (1); }

    /* (a) plain call/return baseline */
    uint64_t t0 = rdcycle();
    for (int i = 0; i < ITERS; i++) plain_callee();
    uint64_t t1 = rdcycle();

    /* (b) cinvoke -> texit round trips */
    entries = 0;
    uint64_t t2 = rdcycle();
    for (int i = 0; i < ITERS; i++) {
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_cap), "C"(data_cap)
            : "ra", "a0", "a2", "a3", "memory");
    }
    uint64_t t3 = rdcycle();

    uint64_t call_cyc = (t1 - t0) / ITERS;
    uint64_t trip_cyc = (t3 - t2) / ITERS;
    if (entries != ITERS) { tohost = 9; while (1); }
    /* Result word: [63:32] cycles per cinvoke+texit round trip,
     *              [31:8]  cycles per plain cjalr+cret call, [7:0] = 1 (PASS). */
    tohost = (trip_cyc << 32) | ((call_cyc & 0xFFFFFF) << 8) | 1;
    while (1);
#else
    tohost = 1; while (1);
#endif
    return 0;
}
