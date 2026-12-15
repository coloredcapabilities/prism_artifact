/*
 * tee_cinvoke_ecall.S — Extended cinvoke wrapper that passes ecall_args.
 *
 * uint64_t tee_cinvoke_ecall(void *code_cap, void *data_cap, void *ecall_args);
 *
 * ca0 = code_cap (consumed by cinvoke → PCC)
 * ca1 = data_cap (consumed by cinvoke → DDC/ct6)
 * ca2 = ecall_args (third C argument)
 *
 * We shuttle ecall_args into ca3 (caller-saved, survives cinvoke),
 * then set ca2 = return sentry, then cinvoke.
 *
 * After cinvoke, the enclave sees:
 *   ca2 = return sentry
 *   ca3 = ecall_args (unsealed host capability; it points at host memory,
 *         which is outside every CAM region, so the enclave may dereference
 *         it. The HAM hue check only applies to addresses inside a region.)
 *   ct6 = data cap (unsealed, base = .text start, length = enclave region;
 *         also installed as DDC)
 *
 * On return (texit, or the HMM redirecting an interrupted or faulted
 * enclave here), all GPRs may be zero, so host state is restored from a
 * PCC-relative save slot.
 */

#define CAPBYTES 16
#define FRAME_SIZE (15 * CAPBYTES)

    .data
    .p2align 4
    .globl tee_ecall_saved_csp
    .hidden tee_ecall_saved_csp
    .type tee_ecall_saved_csp, @object
    .size tee_ecall_saved_csp, CAPBYTES
tee_ecall_saved_csp:
    .fill CAPBYTES, 1, 0

    /* a1 as delivered by the last exit (the HMM passes mcause here on a
     * TEE_FAULT_MAGIC exit; otherwise whatever the enclave left). */
    .p2align 4
    .globl __prism_last_a1
    .hidden __prism_last_a1
    .type __prism_last_a1, @object
    .size __prism_last_a1, 8
__prism_last_a1:
    .fill 8, 1, 0

    .text
    .globl tee_cinvoke_ecall
    .type  tee_cinvoke_ecall, @function
    .p2align 2
tee_cinvoke_ecall:
    /*
     * On entry: ca0 = code_cap, ca1 = data_cap, ca2 = ecall_args.
     * Save callee-saved registers, shuttle ecall_args to ca3, cinvoke.
     */

    /* Allocate stack frame */
    cincoffset csp, csp, -FRAME_SIZE

    /* Save callee-saved registers + ctp */
    csc     cra,  (0*CAPBYTES)(csp)
    csc     cgp,  (1*CAPBYTES)(csp)
    csc     ctp,  (2*CAPBYTES)(csp)
    csc     cs0,  (3*CAPBYTES)(csp)
    csc     cs1,  (4*CAPBYTES)(csp)
    csc     cs2,  (5*CAPBYTES)(csp)
    csc     cs3,  (6*CAPBYTES)(csp)
    csc     cs4,  (7*CAPBYTES)(csp)
    csc     cs5,  (8*CAPBYTES)(csp)
    csc     cs6,  (9*CAPBYTES)(csp)
    csc     cs7,  (10*CAPBYTES)(csp)
    csc     cs8,  (11*CAPBYTES)(csp)
    csc     cs9,  (12*CAPBYTES)(csp)
    csc     cs10, (13*CAPBYTES)(csp)
    csc     cs11, (14*CAPBYTES)(csp)

    /* Save csp to static slot via captable */
1:  auipcc  ct0, %captab_pcrel_hi(tee_ecall_saved_csp)
    clc     ct0, %pcrel_lo(1b)(ct0)
    csc     csp, 0(ct0)

    /* Shuttle ecall_args (ca2) → ca3 (survives cinvoke) */
    cmove   ca3, ca2

    /* Set ca2 = return sentry */
    cllc    ca2, .Lecall_return

    /* cinvoke: PCC ← ca0, DDC ← ca1; ca2, ca3 pass through */
    cinvoke ca0, ca1

    /*
     * Return point. Arrives via texit or interrupt resume.
     * All GPRs may be zero except PCC. Use auipcc to find save slot.
     */
.Lecall_return:
1:  auipcc  ct0, %captab_pcrel_hi(__prism_last_a1)
    clc     ct0, %pcrel_lo(1b)(ct0)
    csd     a1, 0(ct0)
1:  auipcc  ct0, %captab_pcrel_hi(tee_ecall_saved_csp)
    clc     ct0, %pcrel_lo(1b)(ct0)
    clc     csp, 0(ct0)

    /* Restore callee-saved registers + ctp */
    clc     cra,  (0*CAPBYTES)(csp)
    clc     cgp,  (1*CAPBYTES)(csp)
    clc     ctp,  (2*CAPBYTES)(csp)
    clc     cs0,  (3*CAPBYTES)(csp)
    clc     cs1,  (4*CAPBYTES)(csp)
    clc     cs2,  (5*CAPBYTES)(csp)
    clc     cs3,  (6*CAPBYTES)(csp)
    clc     cs4,  (7*CAPBYTES)(csp)
    clc     cs5,  (8*CAPBYTES)(csp)
    clc     cs6,  (9*CAPBYTES)(csp)
    clc     cs7,  (10*CAPBYTES)(csp)
    clc     cs8,  (11*CAPBYTES)(csp)
    clc     cs9,  (12*CAPBYTES)(csp)
    clc     cs10, (13*CAPBYTES)(csp)
    clc     cs11, (14*CAPBYTES)(csp)

    /* Deallocate stack frame */
    cincoffset csp, csp, FRAME_SIZE

    /* Return to caller (retval in ca0 — enclave may have set it) */
    cret

    .size tee_cinvoke_ecall, . - tee_cinvoke_ecall
