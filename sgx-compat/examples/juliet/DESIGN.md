# In-Enclave Juliet (CWE-415 / CWE-416) — Design

> **Status (2026-12-15): implemented; this file is the original design note and
> is kept for the rationale.** Where the implementation differs:
> * The host does not use a SIGPROT handler. The HMM's synchronous-fault path
>   (`tee_enclave_fault`, see HMM_FAULT_HANDLER.md) returns to the host with
>   `TEE_FAULT_MAGIC`, which the urts reports as `SGX_ERROR_ENCLAVE_LOST`;
>   `App/App.c` scores `bad` = ENCLAVE_LOST as detected and `good` = SGX_SUCCESS
>   as clean and prints the detection matrix directly (no `good.run`/`bad.run`
>   files, `collect_juliet_results.sh` is not used).
> * Since 2026-12-16 the default build contains the 392 CWE-416 cases only
>   (`gen_case_table.py`; `JULIET_CWES="CWE415_Double_Free CWE416_Use_After_Free"`
>   restores the 1157-case build), one enclave, one colour. The CWE-415
>   observations below refer to that larger build.
> * There is no per-case allocator reset (`ecall_reset` exists but `App.c`
>   does not call it; it proved unnecessary).
> * Only CWE-416 is claimed: 392/392 detected, 392/392 clean. The C
>   `malloc/free` CWE-415 double frees are a safe no-op in this allocator
>   (second free of a revoked slot returns without faulting), so they score as
>   "MISS" by design; the 68 C++ CWE-415 cases (48 `new/delete` and the 20
>   class-based `malloc_free_*_81a..84a` variants) fault in both the bad and
>   the good variant (unsupported C++ path in the freestanding runtime, not a
>   detection).


Goal: run NIST Juliet heap-temporal test cases (double-free CWE-415,
use-after-free CWE-416) **inside a PRISM enclave**, and show that

  * every `bad()` (vulnerable) case is caught by the enclave's temporal
    allocator (fault), and
  * every `good()` (benign) case runs clean (no false positive),

reproducing PICASSO's Juliet result but under PRISM's stronger setting:
the check runs *inside* the enclave, the allocator lives in the TRTS, and
the OS is untrusted.

## How PICASSO does it (baseline we adapt)

Each Juliet test case is a standalone CheriBSD executable whose `main`
(via `-DINCLUDEMAIN`) calls one `..._bad()` or `..._good()` function.
`juliet-run.sh` runs every binary under a timeout and records the exit
code. `collect_juliet_results.sh` scores by exit code:

| case                 | exit code            | meaning   |
|----------------------|----------------------|-----------|
| CWE416 bad (UAF)     | 162 = 128 + SIGPROT(34) | detected |
| CWE415 bad (DF)      | 255 (allocator abort)   | detected |
| good (both)          | 0, or 124 (timeout)     | clean    |

The whole model rests on **one process per test case**: a fault kills that
process and the exit code is the verdict.

## Why we cannot run it unchanged in an enclave

Inside an enclave there is no per-test-case process. A `bad()` UAF traps
with a CHERI capability fault; BBL/HMM scrubs the frame, deactivates the
CAM entry, and redirects to the kernel, which delivers **SIGPROT (34)** to
the *host* process (`cheribsd .../trap.c:719`). If the host does nothing,
the first `bad()` case kills the entire run. We therefore need the host to
**catch** the fault, score it, and continue with the next case.

## Design

### 1. One ECALL, dispatched by test-case index

A single enclave (`juliet_enclave.so`) links the CWE-415/416 test-case
object files (their `_bad`/`_good` functions, `INCLUDEMAIN` *off* so no
`main`). The EDL declares one ECALL:

    public int ecall_run_case(int case_id, int is_bad);

The enclave's `ecall_run_case` looks `case_id` up in a generated table of
function pointers and calls the good or bad variant. It returns 0 if the
function returned normally (no fault).

### 2. Host catches the in-enclave fault (SIGPROT) and scores it

The host installs a `SIGPROT`/`SIGSEGV` handler guarded by `sigsetjmp`:

```c
static sigjmp_buf jb;
static volatile int faulted;
static void on_fault(int sig){ faulted = 1; siglongjmp(jb, 1); }
...
faulted = 0;
if (sigsetjmp(jb, 1) == 0) {
    ecall_run_case(eid, id, is_bad);   // cinvoke into enclave
    verdict = faulted ? DETECTED : CLEAN;
} else {
    verdict = DETECTED;                // fault longjmp'd back here
}
```

A `bad()` case → enclave faults → SIGPROT → `siglongjmp` → `DETECTED`.
A `good()` case → returns normally → `CLEAN`. This mirrors PICASSO's
exit-code table without needing a process per case:

| verdict written | PICASSO-equivalent exit | scored as |
|-----------------|-------------------------|-----------|
| DETECTED (bad)  | 162 / 255               | detected  |
| CLEAN (good)    | 0                       | clean     |

The host writes the same `good.run` / `bad.run` line format
(`<case> <code>`), so **`collect_juliet_results.sh` is reused verbatim**.

### 3. One enclave for the whole suite (no destroy/recreate)

A CHERI fault inside the enclave **deactivates** its CAM entry
(`valid=1, active=0`) but does **not** destroy it: destruction — and the
permanent color retirement that comes with it — happens only in
`tee_destroy`, i.e. on `close(/dev/tee)` (`bbl/machine/tee_color.c:209`,
`:1017`). The sealed code/data caps keep their tags, and the color and
measurement stay in the CAM entry and hue table.

Therefore the host does **not** destroy and recreate between cases: after a
`bad()` case faults and the host catches SIGPROT, it simply
**re-`cinvoke`s the same enclave**. Re-entry re-activates the same CAM
entry and dispatches the next `case_id`. On re-entry after a fault (not an
interrupt) `SSA.magic` is unset, so the trampoline takes the first-entry
path into `ecall_run_case` — a clean fresh dispatch.

Consequences:
  * **One color for all 486 cases** (336 CWE-415 + 150 CWE-416). The
    "colors are never reused / 63 per boot" limit is irrelevant here
    because we never destroy the enclave, so no color is ever retired.
  * The enclave's heap can accumulate state across cases. Reset the TRTS
    allocator arena at the top of each `ecall_run_case` (re-init
    `__heap_brk` and clear the PVT bitmap) so each case starts from a clean
    heap and one case's residue cannot mask or trigger another's fault.

**Must confirm on device (open risk #4):** a *data-access* CAM denial
(the UAF/DF path) raises `excLoadAccessFault`/`excStoreAccessFault` to the
kernel → SIGPROT, and it is not established that the HMM runs on that path
to clear the `active` bit (unlike the timer path at `:1017`). If the entry
is left `active=1`, a re-`cinvoke` re-activating an already-active entry
must be verified to succeed (or the harness must issue a lightweight
"reactivate" SBI/`cinvoke` that tolerates an already-active entry). This is
the one mechanism to validate before trusting a full-suite run.

### 4. Spatial CWEs are out of scope (same as PICASSO)

We run only CWE-415/416 (heap temporal), matching PICASSO. Spatial cases
(CWE-121/122/126…) need `-cheri-bounds=subobject-safe` and are not claimed
here. State this explicitly in the paper.

## Deliverables

  * `Enclave/juliet.edl`         — the single `ecall_run_case` ECALL
  * `Enclave/juliet_cases.c`     — generated dispatch table (built by
                                   `gen_case_table.py` from the Juliet tree)
  * `App/juliet_app.c`           — host: SIGPROT/sigsetjmp harness + loop +
                                   `good.run`/`bad.run` writer
  * `gen_case_table.py`          — scans CWE415/416 sources, extracts
                                   `_bad`/`_good` symbols, emits the table
  * reuse `collect_juliet_results.sh` unchanged for scoring

## Open engineering risks

  1. Some Juliet cases pull input from stdin/socket/getenv; those need
     OCALL plumbing. Prefer the console/hardcoded flow variants (Juliet's
     `_01`, `_11` etc. select the flow), exclude socket/file variants.
  2. `sigsetjmp` across a `cinvoke` boundary: the host longjmps from its own
     signal frame after the enclave is torn down by the HMM — the enclave
     is not resumed, so no enclave state needs unwinding. Verify the URTS
     save-slot (`tee_ecall_saved_csp`) is restored before the next ECALL
     (re-create resets it).
  3. Double-free (CWE-415) may abort inside dlmalloc (exit 255-style) rather
     than SIGPROT. The handler must treat both a fault *and* an allocator
     abort as DETECTED; add an enclave-side abort hook that texits with a
     distinguished code.
