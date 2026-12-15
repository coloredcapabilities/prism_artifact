/*
 * regleak_cinvoke.S — host entry stub that DUMPS the register file at the
 * return sentry before restoring anything (purecap).
 *
 * uint64_t regleak_cinvoke(void *code_cap, void *data_cap, void *ecall_args,
 *                          void *dump);   // dump: 32 capability slots
 *
 * Same frame/sentry protocol as urts/tee_cinvoke_ecall.S. At the sentry every
 * register x1..x31 except ca2 is stored as a 16-byte capability (tag included)
 * into dump[regnum]; ca2 is consumed to hold the dump pointer, so dump[12] is
 * written as null and dump[0] is unused. The caller inspects dump[] to see
 * exactly what the enclave (or the HMM) left in the register file.
 */

#define CAPBYTES 16
#define FRAME_SIZE (15 * CAPBYTES)

    .data
    .p2align 4
    .globl regleak_saved_csp
    .hidden regleak_saved_csp
    .type regleak_saved_csp, @object
    .size regleak_saved_csp, CAPBYTES
regleak_saved_csp:
    .fill CAPBYTES, 1, 0
    .p2align 4
    .globl regleak_dump_slot
    .hidden regleak_dump_slot
    .type regleak_dump_slot, @object
    .size regleak_dump_slot, CAPBYTES
regleak_dump_slot:
    .fill CAPBYTES, 1, 0

    .text
    .globl regleak_cinvoke
    .type  regleak_cinvoke, @function
    .p2align 2
regleak_cinvoke:
    cincoffset csp, csp, -FRAME_SIZE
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

1:  auipcc  ct0, %captab_pcrel_hi(regleak_saved_csp)
    clc     ct0, %pcrel_lo(1b)(ct0)
    csc     csp, 0(ct0)
1:  auipcc  ct0, %captab_pcrel_hi(regleak_dump_slot)
    clc     ct0, %pcrel_lo(1b)(ct0)
    csc     ca3, 0(ct0)

    cmove   ca3, ca2                /* ecall_args */
    cllc    ca2, .Lregleak_return   /* return sentry */
    cinvoke ca0, ca1

.Lregleak_return:
    /* Nothing may be trusted here except PCC. Fetch the dump pointer into
     * ca2 (the sentry register, whose value is ours by construction). */
1:  auipcc  ca2, %captab_pcrel_hi(regleak_dump_slot)
    clc     ca2, %pcrel_lo(1b)(ca2)     /* ca2 = &regleak_dump_slot */
    clc     ca2, 0(ca2)                 /* ca2 = dump buffer (32 cap slots) */
    csc     c1,  (1*CAPBYTES)(ca2)
    csc     c2,  (2*CAPBYTES)(ca2)
    csc     c3,  (3*CAPBYTES)(ca2)
    csc     c4,  (4*CAPBYTES)(ca2)
    csc     c5,  (5*CAPBYTES)(ca2)
    csc     c6,  (6*CAPBYTES)(ca2)
    csc     c7,  (7*CAPBYTES)(ca2)
    csc     c8,  (8*CAPBYTES)(ca2)
    csc     c9,  (9*CAPBYTES)(ca2)
    csc     c10, (10*CAPBYTES)(ca2)
    csc     c11, (11*CAPBYTES)(ca2)
    csc     cnull, (12*CAPBYTES)(ca2)   /* ca2 itself: consumed, not dumped */
    csc     c13, (13*CAPBYTES)(ca2)
    csc     c14, (14*CAPBYTES)(ca2)
    csc     c15, (15*CAPBYTES)(ca2)
    csc     c16, (16*CAPBYTES)(ca2)
    csc     c17, (17*CAPBYTES)(ca2)
    csc     c18, (18*CAPBYTES)(ca2)
    csc     c19, (19*CAPBYTES)(ca2)
    csc     c20, (20*CAPBYTES)(ca2)
    csc     c21, (21*CAPBYTES)(ca2)
    csc     c22, (22*CAPBYTES)(ca2)
    csc     c23, (23*CAPBYTES)(ca2)
    csc     c24, (24*CAPBYTES)(ca2)
    csc     c25, (25*CAPBYTES)(ca2)
    csc     c26, (26*CAPBYTES)(ca2)
    csc     c27, (27*CAPBYTES)(ca2)
    csc     c28, (28*CAPBYTES)(ca2)
    csc     c29, (29*CAPBYTES)(ca2)
    csc     c30, (30*CAPBYTES)(ca2)
    csc     c31, (31*CAPBYTES)(ca2)

    /* Restore host state exactly like tee_cinvoke_ecall.S. */
1:  auipcc  ct0, %captab_pcrel_hi(regleak_saved_csp)
    clc     ct0, %pcrel_lo(1b)(ct0)
    clc     csp, 0(ct0)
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
    cincoffset csp, csp, FRAME_SIZE
    cret
    .size regleak_cinvoke, . - regleak_cinvoke
