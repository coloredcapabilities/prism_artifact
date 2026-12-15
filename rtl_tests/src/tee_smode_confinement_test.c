/*
 * tee_smode_confinement_test.c — Confinement and re-locking from S-mode (OS privilege).
 *
 * Same test as tee_umode_confinement_test.c, but the stub and the enclave run in
 * S-mode (the privilege level of the operating system). M-mode is exempt from
 * the HAM check; S-mode must not be: an OS that enters an enclave's hue
 * capability space, or reads enclave memory without the hue, is denied.
 *   M-mode:  program HAM entry 0 (hue 1) over the enclave page, satp = 0 (bare),
 *            medeleg = 0 (S-mode faults trap to M-mode), mret into an S-mode stub.
 *   S-mode stub: cinvoke -> enclave:
 *       (1) load  from a PA outside the region through the hue cap -> expect cause 5
 *       (2) store to  a PA outside the region through the hue cap -> expect cause 7
 *     texit -> stub:
 *       (3) hue-less read of the enclave page (region valid, inactive) -> expect cause 5
 *       ecall (cause 9) -> M-mode handler evaluates the recorded causes.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_smode_confinement_test OUT=tee_smode_conf
 *
 * tohost = 1: PASS (causes 5, 7, 5 observed, then the ecall)
 * tohost = 3 + 2*n: FAIL, n = number of faults recorded before the ecall
 *                   (n != 3 or wrong causes); 3 = no denial at all.
 * tohost = 7: FAIL (capability tag lost)
 */
#include <stdint.h>
#include <cheriintrin.h>
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_HUE 1
#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;
volatile uint64_t trap_log[8];
volatile uint64_t trap_count = 0;
volatile uint64_t outside_buf[4];            /* in .data, outside the enclave region */

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

/* M-mode trap handler. mcause 9 (S-mode ecall) ends the test; any other cause
 * is logged and the faulting (4-byte) instruction skipped. */
__attribute__((naked, aligned(4)))
void trap_handler(void)
{
    /* Uses only t0-t2 / ct3-ct5, which neither the stub (ca0-ca4) nor the
     * enclave (a0, a1, a3, c31, ca2 = texit return sentry) relies on. */
    __asm__ volatile(
        ".option norvc                \n"
        "csrr  t1, mcause             \n"
        "li    t2, 9                  \n"
        "beq   t1, t2, 9f             \n"
        "cspecialr ct3, ddc           \n"      /* M-mode: HAM exempt, any cap works */
#ifdef REPORT_FIRST_TRAP
        "cllc  ct4, tohost            \n"
        "cgetaddr t0, ct4             \n"
        "csetaddr ct4, ct3, t0        \n"
        "ori   t1, t1, 0x100          \n"
        "csd   t1, 0(ct4)             \n"
        "5:    j 5b                   \n"
#endif
        /* trap_log[trap_count++] = mcause */
        "cllc  ct4, trap_count        \n"
        "cgetaddr t0, ct4             \n"
        "csetaddr ct4, ct3, t0        \n"
        "cld   t2, 0(ct4)             \n"
        "cllc  ct5, trap_log          \n"
        "cgetaddr t0, ct5             \n"
        "csetaddr ct5, ct3, t0        \n"
        "slli  t0, t2, 3              \n"
        "cincoffset ct5, ct5, t0      \n"
        "csd   t1, 0(ct5)             \n"
        "addi  t2, t2, 1              \n"
        "csd   t2, 0(ct4)             \n"
        /* skip the faulting (4-byte) instruction, resume in the trapping mode */
        "csrr  t0, mepc               \n"
        "addi  t0, t0, 4              \n"
        "csrw  mepc, t0               \n"
        "mret                         \n"
        /* ---- ecall from the S-mode stub: evaluate ---- */
        "9:                           \n"
        "cspecialr ct3, ddc           \n"
        "cllc  ct4, trap_count        \n"
        "cgetaddr t0, ct4             \n"
        "csetaddr ct4, ct3, t0        \n"
        "cld   t2, 0(ct4)             \n"      /* t2 = number of faults */
        "cllc  ct5, trap_log          \n"
        "cgetaddr t0, ct5             \n"
        "csetaddr ct5, ct3, t0        \n"
        "li    t0, 3                  \n"
        "bne   t2, t0, 8f             \n"
        "cld   t1, 0(ct5)             \n"
        "li    t0, 5                  \n"
        "bne   t1, t0, 8f             \n"
        "cld   t1, 8(ct5)             \n"
        "li    t0, 7                  \n"
        "bne   t1, t0, 8f             \n"
        "cld   t1, 16(ct5)            \n"
        "li    t0, 5                  \n"
        "bne   t1, t0, 8f             \n"
        "li    t0, 1                  \n"      /* PASS */
        "j     7f                     \n"
        "8:                           \n"
        "slli  t0, t2, 1              \n"
        "addi  t0, t0, 3              \n"      /* FAIL: 3 + 2*count */
        "7:                           \n"
        "cllc  ct4, tohost            \n"
        "cgetaddr t1, ct4             \n"
        "csetaddr ct4, ct3, t1        \n"
        "csd   t0, 0(ct4)             \n"
        "6:    j 6b                   \n"
    );
}

/* S-mode stub: enters the enclave, then probes the re-locked region, then ecall. */
__attribute__((naked, aligned(16)))
void smode_stub(void)
{
    __asm__ volatile(
        ".option norvc                \n"
        "cllc    ca2, 1f              \n"
        "cinvoke ca0, ca1             \n"
        "1:                           \n"
        /* (3) hue-less host read of the enclave page: region valid but inactive -> denied */
        "cllc  ca3, tee_enclave_code  \n"
        "cld   a4, 0(ca3)             \n"
        "ecall                        \n"
        "2:    j 2b                   \n"
    );
}

/* Enclave (S-mode, hue 1): out-of-region load and store through the hue data cap. */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_code(void)
{
    __asm__ volatile(
        ".option norvc                \n"
        "cllc  ca3, outside_buf       \n"
        "cgetaddr a3, ca3             \n"
        "csetaddr ca0, c31, a3        \n"      /* c31 = data cap (hue 1, all-RAM bounds) */
        "cld   a1, 0(ca0)             \n"      /* (1) expect HAM confinement denial, cause 5 */
        "csd   a1, 8(ca0)             \n"      /* (2) expect HAM confinement denial, cause 7 */
        TEXIT("x12")
        "nop                          \n"
    );
}
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    __asm__ volatile(
        "cllc      ct0, trap_handler  \n"
        "li        t1, 1              \n"
        "csetflags ct0, ct0, t1       \n"
        "cspecialw mtcc, ct0          \n" ::: "t0", "t1");

    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_code;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_end;
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_HUE);          /* valid, hue 1 */

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enclave_top - enclave_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_HUE));
    void *__capability data_cap = __builtin_cheri_global_data_get();   /* all RAM */
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_HUE));
    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) { tohost = 7; while (1); }

    /* Drop to S-mode at smode_stub with the caps in ca0/ca1. */
    __asm__ volatile(
        "csrr  t0, mstatus            \n"
        "li    t1, 0x1800             \n"      /* MPP mask */
        "not   t1, t1                 \n"
        "and   t0, t0, t1             \n"
        "li    t1, 0x0800             \n"
        "or    t0, t0, t1             \n"      /* MPP = S */
        "csrw  mstatus, t0            \n"
        "csrw  satp, zero             \n"      /* bare: no translation */
        "csrw  medeleg, zero          \n"      /* S-mode faults trap to M-mode */
        "cllc  ct0, smode_stub        \n"
        "cspecialw mepcc, ct0         \n"
        "cmove ca0, %0                \n"
        "cmove ca1, %1                \n"
        "mret                         \n"
        :: "C"(code_cap), "C"(data_cap) : "t0", "t1", "a0", "a1", "memory");
#endif
    tohost = 3; while (1);                                        /* not reached */
    return 0;
}
