/*
 * tee_ld_after_cinvoke_test.c — Memory op immediately after cinvoke return.
 *
 * Tests the OOO pipeline for correct behavior when a load instruction
 * appears immediately after the cinvoke return point. After texit redirects
 * to the return sentry (ca2 → label 1f), the very first instruction is a
 * load. This stresses:
 *   - Pipeline refetch after texit
 *   - CAM deactivation timing vs. post-return memory ops
 *   - The load after return uses uncolored PCC and should NOT be checked
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_ld_after_cinvoke_test OUT=tee_ld_after
 *
 * tohost = 1: PASS
 * tohost = 5: FAIL (load after return faulted unexpectedly)
 * tohost = 7: FAIL (enclave didn't write marker)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 10

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t enclave_marker = 0;
volatile uint64_t post_return_val = 0xBEEF;  /* known value to read after return */
volatile uint64_t trap_fired = 0;

__attribute__((naked, aligned(4)))
void trap_handler(void)
{
    __asm__ volatile(
        "csrrw a0, mscratch, a0     \n"
        "cspecialr ca1, ddc         \n"
        "cllc  ca3, trap_fired      \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca1, ca1, a3      \n"
        "li    a0, 1                \n"
        "csd   a0, 0(ca1)           \n"
        "csrr  a0, mepc             \n"
        "addi  a0, a0, 4            \n"
        "csrw  mepc, a0             \n"
        "csrrw a0, mscratch, a0     \n"
        "mret                       \n"
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_ld_after(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, enclave_marker  \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "li    a3, 0xAA             \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_ld_after_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    __asm__ volatile(
        "cllc      ct0, trap_handler \n"
        "li        t1, 1             \n"
        "csetflags ct0, ct0, t1      \n"
        "cspecialw mtcc, ct0         \n"
        ::: "t0", "t1"
    );

    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_ld_after;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_ld_after_end;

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

    /*
     * Key test: immediately after return (label 1f), we do a LOAD.
     * PCC after texit is unsealed (otype_unsealed) so the load's authority
     * (via DDC or cap-mode base) has color 0 → no CAM check.
     * This should NOT fault even though the CAM entry is valid (inactive).
     */
    uint64_t loaded_val = 0;
    __asm__ volatile(
        "cllc    ca2, 1f              \n"
        "cinvoke %1, %2               \n"
        "1:                           \n"
        /* Immediately load post_return_val via DDC (cap-mode, register bounds) */
        "cllc    ca3, post_return_val  \n"
        "cld     %0, 0(ca3)           \n"
        : "=r"(loaded_val)
        : "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "memory"
    );

    if (enclave_marker != 0xAA) {
        tohost = 7;
        while(1);
    }

    if (trap_fired) {
        tohost = 5;  /* load after return faulted — should not! */
        while(1);
    }

    if (loaded_val != 0xBEEF) {
        tohost = 5;  /* wrong value loaded */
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
