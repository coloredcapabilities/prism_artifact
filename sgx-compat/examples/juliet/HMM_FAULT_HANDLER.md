# HMM synchronous-fault handler — design spec

> **Status (2026-12-15): implemented in the HMM (`bbl/machine/tee_color.c`
> `tee_enclave_fault`, `mentry.S` dispatch) and in the urts
> (`TEE_FAULT_MAGIC` -> `SGX_ERROR_ENCLAVE_LOST`, not ENCLAVE_CRASHED, which is
> reserved for abort()).** The "flaw" section below describes the state
> BEFORE the fix and is kept as the rationale. Differences from the sketch:
> the sentry is picked from the SSA copy, the HMM's per-enclave cache or ca2
> in the frame (`tee_pick_sentry`); if none is valid the HMM returns to
> address 1 and the host process takes a tag fault (nothing enclave-private is
> exposed, the host just cannot continue); a1 carries mcause to the host
> (`__prism_last_fault_cause`); enclave page faults are also interposed by
> the HMM (controlled-channel defence) rather than delegated.


## The flaw (confirmed, RTL → firmware)

A CHERI/CAM violation *inside an enclave* is handled today only for the
**timer-interrupt** path, not for **synchronous faults the enclave itself
raises**. Trace:

1. **RTL:** a CAM data-access denial raises `excLoadAccessFault` (cause 5)
   or `excStoreAccessFault` (cause 7) — `MemExePipeline.bsv:1025-1028`.
   A spatial CHERI violation raises cause `0x1c`.
2. **Delegation:** `minit.c:88-99` delegates page faults, cap-page faults,
   and `0x1c` to S-mode, but **not** causes 5/7.
3. **M-mode dispatch:** causes 5/7 hit `trap_table[5]`/`[7]` = `pmp_trap`
   (`mentry.S:22,24`), which calls `redirect_trap` (`mtrap.c:258`) — it
   bounces the fault to the kernel **with the enclave's register frame
   intact and the CAM entry still `active=1`**.

Consequences:
  * **Confidentiality leak:** the enclave's GPRs/caps are handed to the
    untrusted kernel in the trap frame — unscrubbed. The paper's claim
    ("no enclave secret reaches untrusted code") holds only for the
    interrupt path, not the fault path.
  * **CAM left active:** after the fault the entry is still active; the
    enclave was never cleanly exited.
  * **Blocks in-enclave Juliet:** a UAF/DF `bad()` case cannot be scored
    and resumed safely.

The interrupt path already does the right thing (`tee_interrupt_save`,
`tee_color.c:793`): derive color from `mepcc.otype`, deactivate the CAM,
scrub the frame, redirect to the host with a magic. We add the symmetric
**fault** path.

## Fix — `tee_enclave_fault` (mirror of `tee_interrupt_save`)

### New firmware function (`tee_color.c`)

```c
/*
 * Handle a synchronous fault raised BY an active enclave (CAM denial,
 * CHERI violation, or any non-timer sync trap taken with an enclave PCC).
 * Mirror of tee_interrupt_save, but this is a terminal AEX, not a resume:
 * the enclave is NOT resumed at the faulting PC — control returns to the
 * host at the enclave's return sentry with a FAULT magic in a0.
 *
 * Returns the user return sentry (to redirect to), or 0 if the fault did
 * not originate in an enclave (caller then takes the normal trap path).
 */
uintptr_t
tee_enclave_fault(uintptr_t *regs, uintptr_t mepc, uintptr_t mcause)
{
    /* 1. Same enclave-detection as tee_interrupt_save: color from mepcc. */
    long ot = __builtin_cheri_type_get((void *)mepc);
    if (ot <= 0) return 0;                 /* not an enclave PCC */
    uint64_t color = (uint64_t)ot;
    uint64_t tee_id = color >> TEE_ID_SHIFT;
    if (tee_id < 1 || tee_id > MAX_TEE_OTYPES) return 0;
    uint64_t bit = tee_id - 1;

    /* 2. Recover the return sentry. Unlike the interrupt path there is no
     *    "trampoline window" subtlety to preserve: a fault is terminal, we
     *    always exit. Prefer the cached user_ret (set on every entry); fall
     *    back to the SSA copy. If neither is a valid sentry, we cannot
     *    return to the host — fail closed (see step 5). */
    uintptr_t user_ret = tee_cached_user_ret[bit];
    if (!__builtin_cheri_tag_get((void *)user_ret)) {
        /* try SSA copy */
        asm volatile ("csrw 0x393, %0" :: "r"(bit));
        uint64_t data_pa; asm volatile ("csrr %0, 0x394" : "=r"(data_pa));
        if (data_pa) {
            tee_ssa_t *ssa = (tee_ssa_t *)__builtin_cheri_address_set(
                __bbl_ddc_get(), (long)(data_pa + TEE_SSA_OFFSET));
            user_ret = ssa->user_ret;
        }
    }

    /* 3. Deactivate the CAM entry (valid=1, active=0) — same as intr path. */
    asm volatile ("csrw 0x393, %0" :: "r"(bit));
    uint64_t color_valid = (uint64_t)(tee_id & 0xFFFF) | ((uint64_t)1 << 16);
    asm volatile ("csrw 0x396, %0" :: "r"(color_valid));

    /* 4. Scrub the ENTIRE trap frame — no enclave register reaches the host.
     *    Signal the fault type to the host in a0 so the URTS can score it. */
    for (int i = 0; i < 33; i++) regs[i] = 0;
    regs[10] = TEE_FAULT_MAGIC;            /* "FALT" — enclave faulted */
    regs[11] = mcause;                     /* a1 = cause, for diagnostics */

    /* 5. If no sentry, we cannot safely hand control to the host at a known
     *    point. Fail closed: leave a0=FAULT and return the (invalid) sentry;
     *    caller detects 0 and shuts the enclave down via the normal
     *    kill path rather than resuming. */
    return user_ret;
}
```

`TEE_FAULT_MAGIC` — a new ASCII tag distinct from INTR/OCAL/OCALR, e.g.
`0x544C4146` ("FALT").

### Dispatch wiring (`mentry.S`)

Before causes 5/7 reach `pmp_trap`, and before `0x1c` is delegated, check
whether we trapped from an enclave PCC and divert to a
`.Ltee_enclave_fault` block that mirrors `.Ltee_enclave_interrupt`:

```
.Lhandle_trap_in_machine_mode:
    # NEW: if mcause in {5,7,0x1c} AND mepcc.otype > 0 → enclave fault
    #   li tmp, 5; beq a1, tmp, .Lmaybe_enclave_fault
    #   li tmp, 7; beq a1, tmp, .Lmaybe_enclave_fault
    #   li tmp, 0x1c; beq a1, tmp, .Lmaybe_enclave_fault
    # .Lmaybe_enclave_fault:
    #   cspecialr ca0, mepcc; cgettype a0, ca0; blez a0, <normal trap>
    #   else fall into .Ltee_enclave_fault
    ... existing trap_table dispatch ...

.Ltee_enclave_fault:
    # Full context save into csp frame (identical prologue to
    # .Ltee_enclave_interrupt, lines 202-241).
    # Call tee_enclave_fault(regs, mepcc, mcause):
    cmove ca0, csp
    cspecialr ca1, mepcc
    csrr a2, mcause
    call tee_enclave_fault
    # a0 = user return sentry (0 = could not recover → kill).
    cgetaddr t0, ca0
    beqz t0, .Ltee_fault_kill
    cmove ct3, ca0
    # Redirect to host at the sentry, as an ordinary return (NOT a fault the
    # kernel must handle): set scause to something benign or reuse the
    # user-ecall convention so the kernel returns straight to userspace.
    cmove ca0, ct3
    csrr a1, mstatus
    li a2, 0
    call redirect_trap
    j restore_mscratch

.Ltee_fault_kill:
    # No sentry: cannot return to a known host point. Deactivate already
    # done; force the enclave dead (mark its fd for teardown) and redirect
    # to the kernel as a fatal SIGPROT at a scrubbed frame. This is the
    # fail-closed path; it must not leak enclave state.
    ... redirect with scrubbed frame ...
```

### Delegation change (`minit.c`)

`0x1c` (CHERI exception) is currently delegated to S-mode (line 98). To let
the HMM scrub on a spatial CHERI fault too, **un-delegate `0x1c`** so it
traps to M-mode where `.Ltee_enclave_fault` can catch enclave-origin ones
and forward non-enclave ones via `redirect_trap` (preserving today's
behavior for ordinary user CHERI faults). Causes 5/7 are already
un-delegated, so only the `mentry.S` diversion is needed for those.

Note: un-delegating `0x1c` means *every* CHERI fault (not just enclave
ones) now takes an M-mode round-trip. `tee_enclave_fault` returns 0 for
non-enclave PCCs, so the cost is one extra branch + `redirect_trap` for
ordinary user faults — acceptable, but measure it.

## Host side (URTS) — score the fault

`tee_cinvoke_ecall` already returns a0. Add `TEE_FAULT_MAGIC` handling to
the dispatch loop (`sgx_urts.c`):

```c
uint64_t ret = tee_cinvoke_ecall(...);
if (ret == OCALL_MAGIC)      { ...dispatch, re-enter... }
else if (ret == TEE_INTR_MAGIC) { ...re-enter... }
else if (ret == TEE_FAULT_MAGIC) {
    /* enclave took a CHERI/CAM fault — a caught memory-safety violation.
     * For Juliet this is "DETECTED"; for a real app it is a fatal enclave
     * error. Surface it as SGX_ERROR_ENCLAVE_CRASHED (or a Juliet verdict). */
    return SGX_ERROR_ENCLAVE_CRASHED;
}
else break;
```

This gives the Juliet harness a clean, in-process verdict: a `bad()` case
returns `TEE_FAULT_MAGIC` → **DETECTED**; a `good()` case returns normally
→ **CLEAN** — and because the HMM deactivated+scrubbed and the sentry is
valid, the **same enclave is reused** for the next case with no destroy,
no color consumed (resolving the earlier color-exhaustion concern).

## Why this is correct and minimal

  * It reuses the exact enclave-detection and CAM-deactivation the
    interrupt path already trusts (`mepcc.otype` → `tee_id` → CSR 0x393/0x396).
  * It is *terminal* (no SSA save, no resume gate) — strictly simpler than
    `tee_interrupt_save`; a fault does not resume at the faulting PC.
  * It closes the confidentiality leak for the fault path, making the
    paper's scrub claim true for both interrupts and faults.
  * It converts "enclave fault" into a defined host-visible outcome instead
    of an unscrubbed kernel SIGPROT.

## Validation plan

  1. Unit: an enclave that deliberately dereferences a freed (revoked-pvt)
     pointer → expect URTS sees `TEE_FAULT_MAGIC`, kernel sees no enclave
     registers (add a debug dump of the redirected frame = all zero).
  2. Confirm the same enclave can be re-entered for a following ECALL.
  3. Then wire the Juliet harness (DESIGN.md) on top.
