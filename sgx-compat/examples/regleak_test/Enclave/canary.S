/*
 * canary.S — register-leak probes (purecap).
 *
 * Canary for register n: (0x5CA7 << 48) | (n << 4) | 0x5, a value that cannot
 * occur by accident and identifies the register it was loaded into. The host
 * recomputes the same values (App/App.c, canary_value()).
 *
 * Register discipline:
 *   - ra and sp are never overwritten: both hold real, non-zero values at the
 *     exit, so "zero after exit" is still a real check for them.
 *   - callee-saved s0-s11 are only overwritten on paths that never return to
 *     the C dispatcher (abort, fault) or that save/restore them themselves
 *     (OCALL via the trampoline's SSA save, spin via our own frame).
 *   - cs1 additionally receives a TAGGED capability (the enclave data cap) on
 *     the OCALL/abort/spin/fault paths, so tag clearing is tested too.
 */

#define CANARY_HI 0x5CA7

/* \reg = canary(\n). Uses only \reg itself. */
.macro CANARY reg, n
    li      \reg, CANARY_HI
    slli    \reg, \reg, 48
    ori     \reg, \reg, (\n << 4) | 0x5
.endm

/* Caller-saved only (safe before returning into C): gp, tp, t0-t6, a1-a7. */
.macro CANARIES_CALLER_SAVED
    CANARY  gp, 3
    CANARY  tp, 4
    CANARY  t0, 5
    CANARY  t1, 6
    CANARY  t2, 7
    CANARY  a1, 11
    CANARY  a2, 12
    CANARY  a3, 13
    CANARY  a4, 14
    CANARY  a5, 15
    CANARY  a6, 16
    CANARY  a7, 17
    CANARY  t3, 28
    CANARY  t4, 29
    CANARY  t5, 30
    CANARY  t6, 31
.endm

/* Callee-saved except s1 (which gets the tagged data cap). */
.macro CANARIES_CALLEE_SAVED
    CANARY  s0, 8
    CANARY  s2, 18
    CANARY  s3, 19
    CANARY  s4, 20
    CANARY  s5, 21
    CANARY  s6, 22
    CANARY  s7, 23
    CANARY  s8, 24
    CANARY  s9, 25
    CANARY  s10, 26
    CANARY  s11, 27
.endm

#define CAPBYTES 16
#define FRAME    (14 * CAPBYTES)

.macro SAVE_CALLEE_SAVED
    cincoffset csp, csp, -FRAME
    csc     cra,  (0*CAPBYTES)(csp)
    csc     cs0,  (1*CAPBYTES)(csp)
    csc     cs1,  (2*CAPBYTES)(csp)
    csc     cs2,  (3*CAPBYTES)(csp)
    csc     cs3,  (4*CAPBYTES)(csp)
    csc     cs4,  (5*CAPBYTES)(csp)
    csc     cs5,  (6*CAPBYTES)(csp)
    csc     cs6,  (7*CAPBYTES)(csp)
    csc     cs7,  (8*CAPBYTES)(csp)
    csc     cs8,  (9*CAPBYTES)(csp)
    csc     cs9,  (10*CAPBYTES)(csp)
    csc     cs10, (11*CAPBYTES)(csp)
    csc     cs11, (12*CAPBYTES)(csp)
.endm

.macro RESTORE_CALLEE_SAVED
    clc     cra,  (0*CAPBYTES)(csp)
    clc     cs0,  (1*CAPBYTES)(csp)
    clc     cs1,  (2*CAPBYTES)(csp)
    clc     cs2,  (3*CAPBYTES)(csp)
    clc     cs3,  (4*CAPBYTES)(csp)
    clc     cs4,  (5*CAPBYTES)(csp)
    clc     cs5,  (6*CAPBYTES)(csp)
    clc     cs6,  (7*CAPBYTES)(csp)
    clc     cs7,  (8*CAPBYTES)(csp)
    clc     cs8,  (9*CAPBYTES)(csp)
    clc     cs9,  (10*CAPBYTES)(csp)
    clc     cs10, (11*CAPBYTES)(csp)
    clc     cs11, (12*CAPBYTES)(csp)
    cincoffset csp, csp, FRAME
.endm

    .text

/* ---- [1] normal return -------------------------------------------------- */
    .globl ecall_canary_return
    .hidden ecall_canary_return
    .type  ecall_canary_return, @function
    .p2align 2
ecall_canary_return:
    CANARIES_CALLER_SAVED
    li      a0, 1                   /* retval seen by the host via ms->retval */
    cret
    .size ecall_canary_return, . - ecall_canary_return

/* ---- [2] OCALL exit + resume -------------------------------------------- */
    .globl ecall_canary_ocall
    .hidden ecall_canary_ocall
    .type  ecall_canary_ocall, @function
    .p2align 2
ecall_canary_ocall:
    SAVE_CALLEE_SAVED
    /* ocall_buf->ocall_id = OCALL_OCALL_PING (0) */
1:  auipcc  ct0, %pcrel_hi(__tee_get_ocall_buf)
    cjalr   cra, ct0, %pcrel_lo(1b)
    csd     zero, 0(ca0)
    /* cs1 = tagged enclave data capability */
1:  auipcc  ct0, %pcrel_hi(__tee_get_data_cap)
    cjalr   cra, ct0, %pcrel_lo(1b)
    cmove   cs1, ca0
    CANARIES_CALLEE_SAVED
    CANARIES_CALLER_SAVED
    /* __tee_ocall_exit saves cra/csp/cs0-cs11 to the SSA, scrubs, texits with
     * OCALL_MAGIC; the host re-enters and the trampoline crets back here. */
1:  auipcc  ct0, %pcrel_hi(__tee_ocall_exit)
    cjalr   cra, ct0, %pcrel_lo(1b)
    /* Resumed: cs1 must still be tagged (SSA round trip). Report it. */
    cgettag a0, cs1
    addi    a0, a0, 1               /* 2 = resumed with tag intact */
    RESTORE_CALLEE_SAVED
    cret
    .size ecall_canary_ocall, . - ecall_canary_ocall

/* ---- [3] abort() ---------------------------------------------------------- */
    .globl ecall_canary_abort
    .hidden ecall_canary_abort
    .type  ecall_canary_abort, @function
    .p2align 2
ecall_canary_abort:
1:  auipcc  ct0, %pcrel_hi(__tee_get_data_cap)
    cjalr   cra, ct0, %pcrel_lo(1b)
    cmove   cs1, ca0
    CANARIES_CALLEE_SAVED
    CANARIES_CALLER_SAVED
1:  auipcc  ct0, %pcrel_hi(abort)
    cjalr   cra, ct0, %pcrel_lo(1b)
    /* not reached */
    j       .
    .size ecall_canary_abort, . - ecall_canary_abort

/* ---- [4] spin until a timer interrupt checkpoints us ---------------------- */
    .globl ecall_canary_spin
    .hidden ecall_canary_spin
    .type  ecall_canary_spin, @function
    .p2align 2
ecall_canary_spin:
    SAVE_CALLEE_SAVED
    csc     ca0, (13*CAPBYTES)(csp)             /* iters */
1:  auipcc  ct0, %pcrel_hi(__tee_get_data_cap)
    cjalr   cra, ct0, %pcrel_lo(1b)
    cmove   cs1, ca0
    cld     a0, (13*CAPBYTES)(csp)
    CANARIES_CALLEE_SAVED
    CANARIES_CALLER_SAVED
    /* a0 = loop counter; everything else holds a canary (cs1: tagged cap). */
2:  addi    a0, a0, -1
    bnez    a0, 2b
    /* Checksum = sum of every canary register + tag(cs1). Any register the
     * HMM failed to restore after an interrupt changes the sum; a cleared
     * tag drops the +1. a0 accumulates (it was the counter, now 0). */
    cgettag a0, cs1
    add     a0, a0, gp
    add     a0, a0, tp
    add     a0, a0, t0
    add     a0, a0, t1
    add     a0, a0, t2
    add     a0, a0, s0
    add     a0, a0, a1
    add     a0, a0, a2
    add     a0, a0, a3
    add     a0, a0, a4
    add     a0, a0, a5
    add     a0, a0, a6
    add     a0, a0, a7
    add     a0, a0, s2
    add     a0, a0, s3
    add     a0, a0, s4
    add     a0, a0, s5
    add     a0, a0, s6
    add     a0, a0, s7
    add     a0, a0, s8
    add     a0, a0, s9
    add     a0, a0, s10
    add     a0, a0, s11
    add     a0, a0, t3
    add     a0, a0, t4
    add     a0, a0, t5
    add     a0, a0, t6
    RESTORE_CALLEE_SAVED
    cret
    .size ecall_canary_spin, . - ecall_canary_spin

/* ---- [5] CHERI fault (tag violation on a null capability) ----------------- */
    .globl ecall_canary_fault
    .hidden ecall_canary_fault
    .type  ecall_canary_fault, @function
    .p2align 2
ecall_canary_fault:
1:  auipcc  ct0, %pcrel_hi(__tee_get_data_cap)
    cjalr   cra, ct0, %pcrel_lo(1b)
    cmove   cs1, ca0
    CANARIES_CALLEE_SAVED
    CANARIES_CALLER_SAVED
    cmove   ct0, cnull
    cld     t1, 0(ct0)              /* CapEx tag violation -> HMM tee_enclave_fault */
    j       .
    .size ecall_canary_fault, . - ecall_canary_fault
