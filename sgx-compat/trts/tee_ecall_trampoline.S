/*
 * tee_ecall_trampoline.S — Enclave entry with ECALL/OCALL support (purecap).
 *
 * Flow (every entry arrives via cinvoke at tee_entry):
 *   1. cinvoke → tee_entry
 *   2. SSA interrupt magic (TEE_SSA_MAGIC) set → interrupt resume: execute
 *      TEE_RESUME_GATE, which traps to the monitor (M-mode) to restore all 32
 *      GPRs from the SSA and mret to the interrupted PC. We do NOT restore in
 *      U-mode (a U-mode jump would clobber one register — see .Lresume_ssa).
 *   3. SSA OCALL magic set → OCALL resume (restore callee-saved, cret to caller)
 *   4. Otherwise: first entry, dispatch ECALL
 *
 * OCALL flow:
 *   - Enclave C code writes request to host-memory ocall_buf (via the
 *     unsealed host capability stored in the ecall_args struct; the buffer
 *     is host memory, outside every CAM region, so the HAM lets the enclave
 *     dereference it. The hue check only guards addresses INSIDE a CAM region.)
 *   - Calls __tee_ocall_exit() which saves callee-saved regs + OCALL magic in
 *     the SSA, scrubs the register file, and texits with OCALL_MAGIC in a0
 *   - Host dispatches OCALL, then re-cinvokes
 *   - tee_entry sees OCALL magic → restores callee-saved → cret to OCALL caller
 *
 * Memory layout within enclave region (offsets from enclave/.text base):
 *   [0x000 .. ~0x248)   Trampoline code (this file's .text.trampoline)
 *   [0x800 .. 0xC00)    SSA (state save area; BBL writes it via M-mode)
 *   [0xC00 ..)          Rest of compiled enclave code, then globals, then a
 *                       separate multi-MB stack region (see enclave.ld)
 * Interrupts are checkpointed by the monitor wherever they land, including
 * inside this trampoline: the SSA checkpoint saves all 32 GPRs plus the
 * dispatch word it displaces (saved_magic, SSA offset 560), and the monitor
 * resume reinstates both, so every path below is resumable at any
 * instruction. The one exception is an interrupt taken between re-entry and
 * the resume gate while a checkpoint is already pending: the monitor just
 * redirects again (this prefix is restart-idempotent).
 *
 * cinvoke delivers:
 *   PCC = sealed code cap (TEE-colored)
 *   ct6 (c31) = data cap: unsealed, base = .text start (= mmap base, the
 *               HMM's va_base), length = enclave region (power of two),
 *               no EXECUTE permission
 *   ca2 = return sentry
 *   ca3 = ecall_args (unsealed host capability pointing at host memory,
 *         which lies outside every CAM region, so the enclave may read it)
 */

#define SSA_OFF_MAGIC     0
#define SSA_OFF_PC        8
#define SSA_OFF_PCC       16
#define SSA_OFF_USER_RET  32
#define SSA_OFF_REGS      48
#define CAPBYTES          16

/*
 * SCRUB_GPRS_FOR_EXIT — zero the enclave's general-purpose registers before a
 * voluntary exit (texit / OCALL) so no enclave secret is left live in the
 * register file when control returns to untrusted code. Confidentiality on the
 * asynchronous (timer) path is handled by BBL's scrub; this covers the
 * synchronous exits, which the hardware does NOT scrub.
 *
 * Zeroes every integer register except two:
 *   ca2   - the return sentry that texit jumps through
 *   a0    - the exit signal / status the host reads
 * a1 is zeroed too: on synchronous exits it carries nothing (the HMM uses it
 * for mcause only on its own fault path). csp is zeroed as well: texit is a
 * plain unsealing jump (QEMU helper_texit, Toooba Exec.bsv) and needs no
 * stack, and the host stub reloads its own csp from a PCC-relative slot
 * before touching the stack. The caller must have already placed a0/ca2 and
 * finished using any other register before invoking this macro. Integer
 * 'li rd, 0' fully clears a capability register (writes an untagged null),
 * so no secret bits or tags survive.
 */
.macro SCRUB_GPRS_FOR_EXIT
    li      ra, 0
    li      sp, 0
    li      a1, 0
    li      gp, 0
    li      tp, 0
    li      t0, 0
    li      t1, 0
    li      t2, 0
    li      s0, 0
    li      s1, 0
    li      a3, 0
    li      a4, 0
    li      a5, 0
    li      a6, 0
    li      a7, 0
    li      s2, 0
    li      s3, 0
    li      s4, 0
    li      s5, 0
    li      s6, 0
    li      s7, 0
    li      s8, 0
    li      s9, 0
    li      s10, 0
    li      s11, 0
    li      t3, 0
    li      t4, 0
    li      t5, 0
    li      t6, 0
.endm

/*
 * OCALL state save area: starts at offset 0x240 (576) from the SSA base.
 * BBL's interrupt checkpoint owns offsets 0-575 (regs[31] ends at 560,
 * saved_magic is at 560, 568 is reserved). Trampoline-owned slots follow.
 */
#define SSA_OFF_OCALL_MAGIC  576
#define SSA_OFF_OCALL_CRA    (576 + 16)
#define SSA_OFF_OCALL_CSP    (576 + 32)
#define SSA_OFF_OCALL_CS0    (576 + 48)
#define SSA_OFF_OCALL_CS1    (576 + 64)
#define SSA_OFF_OCALL_CS2    (576 + 80)
#define SSA_OFF_OCALL_CS3    (576 + 96)
#define SSA_OFF_OCALL_CS4    (576 + 112)
#define SSA_OFF_OCALL_CS5    (576 + 128)
#define SSA_OFF_OCALL_CS6    (576 + 144)
#define SSA_OFF_OCALL_CS7    (576 + 160)
#define SSA_OFF_OCALL_CS8    (576 + 176)
#define SSA_OFF_OCALL_CS9    (576 + 192)
#define SSA_OFF_OCALL_CS10   (576 + 208)
#define SSA_OFF_OCALL_CS11   (576 + 224)

/* Fixed slot for ocall_buf pointer (after OCALL save area) */
#define SSA_OFF_OCALL_BUF    (576 + 240)
/* Fixed slot for the SSA-pointing capability: the data cap (ct6) after
 * tee_entry re-pointed it at __ssa_base. Same bounds and permissions as the
 * data cap (enclave-wide, STORE), but address = SSA. The PCC-relative helpers
 * below load it to reach the SSA with a store-capable cap. It is NOT the
 * enclave-wide data cap as delivered by cinvoke; that is SSA_OFF_ENCLAVE_CAP. */
#define SSA_OFF_SSA_CAP      (576 + 256)
/* Fixed slot for ecall_args (saved on first entry so re-entry can recover) */
#define SSA_OFF_ECALL_ARGS   (576 + 272)
/* Fixed slot for the enclave-wide data cap (base=user_entry_va,
 * length=enclave_size, otype=TEE). Set on first entry; used by C code that
 * needs a data cap covering the entire enclave region (e.g. PVT bitmap). */
#define SSA_OFF_ENCLAVE_CAP  (576 + 288)

/* OCALL_MAGIC: returned in a0 to signal host "this is an OCALL exit" */
#define OCALL_MAGIC       0x4C41434F

    .weak tee_enclave_main
    .hidden tee_enclave_main
    .weak __ecall_dispatch
    .hidden __ecall_dispatch
    .hidden __ssa_base
    .hidden __stack_top

    .section .text.trampoline,"ax",@progbits
    .globl tee_entry
    .type  tee_entry, @function
    .p2align 2
tee_entry:
    /* cinvoke delivers the unsealed data cap in ct6 (c31): base = .text
     * start, length = enclave region, STORE permission. Keep the untouched
     * copy in cs0; ct6 is re-pointed at the SSA below. */
    cmove   cs0, ct6

    /* Load SSA offset via PCC-relative (symbol marked hidden) */
1:  auipcc  ct0, %pcrel_hi(__ssa_base)
    cincoffset ct0, ct0, %pcrel_lo(1b)
    cgetaddr t0, ct0
    cgetaddr t1, cs0
    sub     t0, t0, t1
    cincoffset ct6, ct6, t0                 /* ct6 = &SSA (data-cap derived, has STORE) */

    /* Save user_ret sentry (ca2) to SSA as early as possible.
     * Every cinvoke passes the same host return sentry, so overwriting
     * ssa->user_ret on every entry (fresh, resume, OCALL) is safe and
     * keeps the window in which the SSA copy is not yet valid to the first
     * few instructions after cinvoke; an interrupt there is still redirected
     * correctly because the monitor falls back to its per-enclave cache and
     * to ca2 in the trap frame. */
    csc     ca2, SSA_OFF_USER_RET(ct6)

    /* ---- Check 1: SSA interrupt resume magic ("TEE\0SSA\0") ---- */
    cld     t0, SSA_OFF_MAGIC(ct6)
    li      t1, 0x4100
    li      t2, 0x5353
    slli    t2, t2, 16
    or      t1, t1, t2
    li      t2, 0x4545
    slli    t2, t2, 32
    or      t1, t1, t2
    li      t2, 0x0054
    slli    t2, t2, 48
    or      t1, t1, t2

    bne     t0, t1, .Lcheck_ocall

.Lresume_ssa:
    /* ---- Interrupt resume path (secure, lossless, M-mode) ----
     *
     * We do NOT restore registers here. A U-mode restore cannot reinstate all
     * 32 GPRs *and* jump to the interrupted PC: cjr reads its target from a
     * GPR, so exactly one register (historically t6) is clobbered by the jump
     * — corrupting any live capability there and producing the random -O1/-O2
     * capability faults.
     *
     * Instead we execute the TEE_RESUME_GATE (a reserved custom-3 illegal
     * instruction, 0x0000007b). It is NOT delegated to the kernel, so it traps
     * straight to BBL, which recognizes it and (tee_interrupt_resume) rewrites
     * the M-mode trap frame from the private SSA and sets mepcc = saved_pcc.
     * BBL's mret then reinstates ALL 32 GPRs (t6 included) tag-preserving and
     * jumps via the mepcc CSR — no GPR consumed by the jump. The kernel never
     * sees or supplies any enclave register.
     *
     * If a timer fires before this instruction retires, the monitor sees a
     * pending checkpoint (magic == TEE_SSA_MAGIC) with the PC inside the
     * trampoline prefix (offset < 0xC00) and redirects to the host without
     * taking a new checkpoint; the next re-entry reaches the gate again.
     * The SSA magic stays TEE_SSA_MAGIC until BBL consumes it in
     * tee_interrupt_resume, which also restores the dispatch word the
     * checkpoint displaced (saved_magic). */
    .insn i 0x7b, 0, x0, x0, 0     /* TEE_RESUME_GATE = 0x0000007b */
    /* not reached: BBL mret's directly into the enclave at saved_pcc */

    /* ---- Check 2: OCALL resume magic (0x52_4C41_434F) ---- */
.Lcheck_ocall:
    /* Clear interrupt magic (may be stale from a prior resume).
     * Note: user_ret was already saved at tee_entry top — no need here. */
    csd     zero, SSA_OFF_MAGIC(ct6)
    /* Save the SSA-pointing cap (ct6, address = SSA) so the PCC-relative
     * helpers below (__tee_ocall_exit, .Lexit, ...) can reach the SSA. */
    csc     ct6, SSA_OFF_SSA_CAP(ct6)
    /* Save the enclave-wide data cap exactly as cinvoke delivered it (cs0:
     * base = .text start, length = enclave region, unsealed) so C code can
     * derive caps to HMM-provisioned regions (PVT bitmap) and recover the
     * enclave's address range (sgx_is_outside_enclave). */
    csc     cs0, SSA_OFF_ENCLAVE_CAP(ct6)

    cld     t0, SSA_OFF_OCALL_MAGIC(ct6)
    li      t1, 0x4F43            /* "OC" little-endian */
    li      t2, 0x414C
    slli    t2, t2, 16
    or      t1, t1, t2            /* 0x414C_4F43 = "OCAL" */
    li      t2, 0x52
    slli    t2, t2, 32
    or      t1, t1, t2            /* 0x52_414C_4F43 = "OCALR" */
    bne     t0, t1, .Lfirst_entry

    /* ---- OCALL resume path ---- */
    /* Clear OCALL magic */
    csd     zero, SSA_OFF_OCALL_MAGIC(ct6)

    /* Restore ALL callee-saved registers (cinvoke clears them) */
    clc     cra,  SSA_OFF_OCALL_CRA(ct6)
    clc     csp,  SSA_OFF_OCALL_CSP(ct6)
    clc     cs0,  SSA_OFF_OCALL_CS0(ct6)
    clc     cs1,  SSA_OFF_OCALL_CS1(ct6)
    clc     cs2,  SSA_OFF_OCALL_CS2(ct6)
    clc     cs3,  SSA_OFF_OCALL_CS3(ct6)
    clc     cs4,  SSA_OFF_OCALL_CS4(ct6)
    clc     cs5,  SSA_OFF_OCALL_CS5(ct6)
    clc     cs6,  SSA_OFF_OCALL_CS6(ct6)
    clc     cs7,  SSA_OFF_OCALL_CS7(ct6)
    clc     cs8,  SSA_OFF_OCALL_CS8(ct6)
    clc     cs9,  SSA_OFF_OCALL_CS9(ct6)
    clc     cs10, SSA_OFF_OCALL_CS10(ct6)
    clc     cs11, SSA_OFF_OCALL_CS11(ct6)

    /* Return to the OCALL caller inside the enclave */
    cret

    /* ---- First entry path ---- */
.Lfirst_entry:
    /* Set up stack: grows down from __stack_top */
1:  auipcc  ct0, %pcrel_hi(__stack_top)
    cincoffset ct0, ct0, %pcrel_lo(1b)
    cgetaddr t0, ct0
    cgetaddr t1, cs0
    sub     t0, t0, t1
    cincoffset csp, cs0, t0

    /*
     * With the EDL-generated __ecall_dispatch linked in, dispatch the ECALL;
     * otherwise (standalone enclave) call tee_enclave_main().
     * Note: cgetaddr into t1 (different register) to preserve ct0's tag.
     */
1:  auipcc  ct0, %pcrel_hi(__ecall_dispatch)
    cgetaddr t1, ct0
    beqz    t1, .Lstandalone

    /* ECALL dispatch — ca0 = ecall_args from ca3.
     * Host now keeps passing ecall_args on every cinvoke (including INTR
     * resume), so ca3 is always valid when we reach first-entry. */
    clc     ct1, 16(ca3)
    csc     ct1, SSA_OFF_OCALL_BUF(ct6)
    cmove   ca0, ca3
    cjalr   cra, ct0, %pcrel_lo(1b)
    /* a0 = ECALL status from __ecall_dispatch (0, or SGX_ERROR_INVALID_FUNCTION /
     * SGX_ERROR_INVALID_PARAMETER when the host passed a bad id or buffers
     * inside the enclave). It is handed to the host unchanged. */
    j       .Lexit

.Lstandalone:
    /* Standalone enclave: no args, call tee_enclave_main() */
1:  auipcc  ct6, %pcrel_hi(tee_enclave_main)
    cjalr   cra, ct6, %pcrel_lo(1b)
    li      a0, 0

.Lexit:
    /* Normal exit: a0 already holds the exit status. Load the return sentry
     * into ca2, then clear user_ret and the magic words. A timer anywhere in
     * here is checkpointed by the monitor like any other instruction (it
     * recovers the sentry from its per-enclave cache or from ca2 in the
     * frame) and resumed via the gate. */
1:  auipcc  ct0, %pcrel_hi(__ssa_base)
    cincoffset ct0, ct0, %pcrel_lo(1b)
    clc     ct0, SSA_OFF_SSA_CAP(ct0)
    /* Load user_ret into ca2 for the texit target */
    clc     ca2, SSA_OFF_USER_RET(ct0)
    csd     zero, SSA_OFF_USER_RET(ct0)
    csd     zero, (SSA_OFF_USER_RET + 8)(ct0)
    csd     zero, SSA_OFF_MAGIC(ct0)
    csd     zero, SSA_OFF_OCALL_MAGIC(ct0)
    /* Scrub enclave secrets from the register file before returning to the
     * untrusted host. Done last — after a0 (exit signal) and ca2 (return
     * sentry) are set and all SSA writes (via ct0) are complete. Only ca2
     * and a0 survive. */
    SCRUB_GPRS_FOR_EXIT
    .insn r 0x5b, 0, 0x7e, x2, x12, x0    /* texit ca2 */

    .size tee_entry, . - tee_entry

    /*
     * __tee_get_ocall_buf — Return the ocall_buf pointer from SSA fixed slot.
     * The trampoline stores it there on first entry (offset SSA_OFF_OCALL_BUF
     * from __ssa_base). PCC covers entire enclave (RWX) so we can load from it.
     * Returns: ca0 = capability to ocall_buf (host memory, unsealed)
     */
    .globl __tee_get_ocall_buf
    .type  __tee_get_ocall_buf, @function
    .p2align 2
__tee_get_ocall_buf:
    /* Load SSA cap (with R perm for clc), then load ocall_buf from it */
1:  auipcc  ct0, %pcrel_hi(__ssa_base)
    cincoffset ct0, ct0, %pcrel_lo(1b)
    clc     ct0, SSA_OFF_SSA_CAP(ct0)
    clc     ca0, SSA_OFF_OCALL_BUF(ct0)
    cret
    .size __tee_get_ocall_buf, . - __tee_get_ocall_buf

    /*
     * __tee_get_data_cap — Return this enclave's unsealed data capability
     * exactly as cinvoke delivered it in ct6 (saved by the trampoline at
     * SSA_OFF_ENCLAVE_CAP; address = base). Its base is the .text start and
     * its length is the power-of-two CAM region the HMM isolates;
     * sgx_is_outside_enclave uses it to recover the enclave's address range.
     * Returns: ca0 = data capability
     */
    .globl __tee_get_data_cap
    .type  __tee_get_data_cap, @function
    .p2align 2
__tee_get_data_cap:
1:  auipcc  ct0, %pcrel_hi(__ssa_base)
    cincoffset ct0, ct0, %pcrel_lo(1b)
    clc     ca0, SSA_OFF_ENCLAVE_CAP(ct0)
    cret
    .size __tee_get_data_cap, . - __tee_get_data_cap

    /*
     * __tee_ocall_exit — Save enclave continuation, texit with OCALL_MAGIC.
     *
     * Called from the OCALL stub in Enclave_t.c after writing the request
     * to the host-memory ocall_buf. Saves cra/csp so the OCALL resume
     * path can return to the caller.
     */
    .globl __tee_ocall_exit
    .type  __tee_ocall_exit, @function
    .p2align 2
__tee_ocall_exit:
    /* Load SSA cap from its own fixed slot (PCC can load caps, has 'r'/'R') */
1:  auipcc  ct6, %pcrel_hi(__ssa_base)
    cincoffset ct6, ct6, %pcrel_lo(1b)
    clc     ct6, SSA_OFF_SSA_CAP(ct6)       /* ct6 = SSA cap with W perm */

    /* Write OCALL_RESUME_MAGIC: 0x52_414C_4F43 */
    li      t0, 0x4F43
    li      t1, 0x414C
    slli    t1, t1, 16
    or      t0, t0, t1
    li      t1, 0x52
    slli    t1, t1, 32
    or      t0, t0, t1
    csd     t0, SSA_OFF_OCALL_MAGIC(ct6)

    /* Save ALL callee-saved registers (cinvoke will clear them) */
    csc     cra,  SSA_OFF_OCALL_CRA(ct6)
    csc     csp,  SSA_OFF_OCALL_CSP(ct6)
    csc     cs0,  SSA_OFF_OCALL_CS0(ct6)
    csc     cs1,  SSA_OFF_OCALL_CS1(ct6)
    csc     cs2,  SSA_OFF_OCALL_CS2(ct6)
    csc     cs3,  SSA_OFF_OCALL_CS3(ct6)
    csc     cs4,  SSA_OFF_OCALL_CS4(ct6)
    csc     cs5,  SSA_OFF_OCALL_CS5(ct6)
    csc     cs6,  SSA_OFF_OCALL_CS6(ct6)
    csc     cs7,  SSA_OFF_OCALL_CS7(ct6)
    csc     cs8,  SSA_OFF_OCALL_CS8(ct6)
    csc     cs9,  SSA_OFF_OCALL_CS9(ct6)
    csc     cs10, SSA_OFF_OCALL_CS10(ct6)
    csc     cs11, SSA_OFF_OCALL_CS11(ct6)

    /* texit with OCALL_MAGIC in a0 — load return sentry from SSA */
    li      a0, OCALL_MAGIC
    clc     ca2, SSA_OFF_USER_RET(ct6)

    /* Clear user_ret and the interrupt magic. The sentry is already in ca2;
     * a timer from here on is checkpointed and resumed by the monitor like
     * anywhere else (it recovers the sentry from its cache or from ca2). */
    csd     zero, SSA_OFF_USER_RET(ct6)
    csd     zero, (SSA_OFF_USER_RET + 8)(ct6)
    csd     zero, SSA_OFF_MAGIC(ct6)

    /* Scrub enclave secrets from the register file before the OCALL exits to
     * the untrusted host. The callee-saved registers were just saved to the
     * color-protected SSA (restored on resume), so zeroing their live copies
     * here hides them from the host without losing continuation state. The
     * OCALL request is already marshalled into the host ocall_buf; only a0
     * (OCALL_MAGIC) and ca2 (return sentry) reach the host. Done last —
     * all SSA writes (via ct6) are complete. */
    SCRUB_GPRS_FOR_EXIT
    .insn r 0x5b, 0, 0x7e, x2, x12, x0    /* texit ca2 */
    .size __tee_ocall_exit, . - __tee_ocall_exit

    /*
     * __tee_abort_exit_with_caller — Exit enclave with abort info in a0.
     * a0 (input) = caller address
     * a0 (output to host) = (0xDEAD << 48) | (caller & 0xFFFFFFFFFFFF)
     */
    .globl __tee_abort_exit_with_caller
    .type  __tee_abort_exit_with_caller, @function
    .p2align 2
__tee_abort_exit_with_caller:
    /* a0 already has the caller address from C */
1:  auipcc  ct6, %pcrel_hi(__ssa_base)
    cincoffset ct6, ct6, %pcrel_lo(1b)
    clc     ct6, SSA_OFF_SSA_CAP(ct6)
    csd     zero, SSA_OFF_MAGIC(ct6)
    clc     ca2, SSA_OFF_USER_RET(ct6)
    /* Encode: a0 = (0xDEAD << 48) | (a0 & 0xFFFFFFFFFFFF) */
    slli    a0, a0, 16
    srli    a0, a0, 16              /* a0 = caller & 0xFFFFFFFFFFFF */
    li      t0, 0xDEAD
    slli    t0, t0, 48              /* t0 = 0xDEAD000000000000 */
    or      a0, a0, t0              /* a0 = 0xDEAD | caller */
    /* abort() is reached from arbitrary C code with the whole register file
     * live (secrets, capabilities into the enclave). Scrub exactly like the
     * other synchronous exits: only a0 and ca2 reach the host. Found by
     * examples/regleak_test, which dumps the register file at the sentry. */
    SCRUB_GPRS_FOR_EXIT
    .insn r 0x5b, 0, 0x7e, x2, x12, x0    /* texit ca2 */
    .size __tee_abort_exit_with_caller, . - __tee_abort_exit_with_caller

    /* End-of-enclave marker (must be LAST in .text) */
    .globl tee_enclave_end
    .type  tee_enclave_end, @function
    .p2align 2
tee_enclave_end:
    nop
    .size tee_enclave_end, . - tee_enclave_end
