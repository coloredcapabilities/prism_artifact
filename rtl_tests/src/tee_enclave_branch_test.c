/*
 * tee_enclave_branch_test.c — Enclave contains branches and loops.
 *
 * Stresses the branch predictor interaction with TEE-colored PCC.
 * The enclave contains:
 *   - Forward branches (if/else)
 *   - Backward branches (loops)
 *
 * When enclave code mispredicts a branch, the pipeline must:
 *   - Redirect within enclave (fetch still uses TEE-colored PCC)
 *   - Not accidentally lose the TEE color on redirect
 *   - CAM still allows fetch of enclave instructions after mispredict
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_enclave_branch_test OUT=tee_branch
 *
 * tohost = 1: PASS
 * tohost = 5: FAIL (wrong result — branch logic corrupted)
 * tohost = 7: FAIL (enclave didn't complete)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 11

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t enclave_result = 0;

/*
 * Enclave code with branches:
 * - Outer loop: i = 0..7
 *   - If i is even: acc += i
 *   - If i is odd:  acc += i*2
 * - Result: even(0+2+4+6=12) + odd(2+6+10+14=32) = 44
 * Stores result via DDC (uncolored).
 */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_branch(void)
{
    __asm__ volatile(
        "li    a1, 0                \n"  /* acc = 0 */
        "li    a6, 0                \n"  /* i = 0 */
        "li    a4, 8                \n"  /* limit */
        "200:                       \n"  /* outer loop */
        "andi  a3, a6, 1            \n"  /* a3 = i & 1 */
        "bnez  a3, 201f             \n"  /* if odd, jump */
        /* even path: acc += i */
        "add   a1, a1, a6           \n"
        "j     202f                 \n"
        "201:                       \n"
        /* odd path: acc += i*2 */
        "slli  a3, a6, 1            \n"
        "add   a1, a1, a3           \n"
        "202:                       \n"
        "addi  a6, a6, 1            \n"  /* i++ */
        "blt   a6, a4, 200b        \n"  /* loop */
        /* Store result via DDC */
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, enclave_result  \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "csd   a1, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_branch_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_branch;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_branch_end;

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

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "a4", "memory"
    );

    if (enclave_result == 0) {
        tohost = 7;
        while(1);
    }

    if (enclave_result != 44) {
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
