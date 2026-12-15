# Register-Leak Test (E4, register-file confidentiality part) — Notes

## Question
When an enclave leaves (normal return, OCALL, abort, timer interrupt, fault),
does anything other than the exit status reach the untrusted host through the
register file? The paper claims the HMM scrubs the frame on asynchronous exits
and the trampoline scrubs on synchronous ones; before this test neither claim
had been observed from software, because the host stub reloads every register
from its save slot within a few instructions of the sentry.

## Method
- `Enclave/canary.S` (purecap asm) implements the five ECALLs. Each loads a
  distinct canary `(0x5CA7 << 48) | (n << 4) | 0x5` into every integer register
  it may legally clobber (ra and sp keep their real, non-zero values; callee-
  saved registers are only overwritten on paths that do not return into the C
  dispatcher or that save/restore them), puts a TAGGED capability (the enclave
  data cap) in cs1, then exits:
  1. `cret` into the dispatcher → normal `texit` (trampoline `.Lexit`)
  2. `__tee_ocall_exit` → host dispatches the OCALL → resume → return
  3. `abort()` → `__tee_abort_exit_with_caller` → `0xDEAD<<48 | caller`
  4. spin with canaries live until a timer interrupt (HMM `tee_interrupt_save`),
     resume, then return a checksum of all canary registers + tag(cs1)
  5. load through a null capability → CHERI fault (HMM `tee_enclave_fault`)
- `App/regleak_cinvoke.S` is a copy of the urts entry stub whose sentry stores
  all 31 registers x1..x31 as capabilities (tags included) into a buffer
  BEFORE restoring anything; ca2 is consumed to address the buffer.
- `App/App.c` checks every dump: all registers except a0 (status), a1 (0, or
  mcause on the fault path) and ca2 must be zero and untagged. [2] and [4]
  also check that the resume path restored every register and the tag.

## Observed (QEMU)
With the fixed trampoline: 6/6 PASS, 0 leaks on all exits, 2 timer interrupts
during the 4M-iteration spin, checksum match, mcause 0x1c on the fault path.

Negative control (trampoline with the fixes removed, built from a copy): the
test reports `sp` = tagged enclave stack capability and `a1` = canary on the
normal, OCALL and interrupt-path final exits, and on `abort()` 29 registers
including three tagged capabilities (cs1 = data cap, ct6 = SSA cap, cra).

## Bugs Found
`__tee_abort_exit_with_caller` did not scrub at all (every register reached
the host on `abort()`), `a1` was never cleared on synchronous exits, and `csp`
was kept because of a wrong belief that `texit` needs a stack pointer (it is
a plain unsealing jump in both QEMU and Toooba). Fixed in
`trts/tee_ecall_trampoline.S`: `SCRUB_GPRS_FOR_EXIT` now zeroes sp and a1 and
is also run on the abort path. Floating-point registers are out of scope.

## Run
```bash
./regleak_app ./regleak_enclave.so          # on the guest
~/cheri/prism-artifact/utils_script/run_regleak_test.sh   # from the host
```
Pass: `Summary: 6 passed, 0 failed`, `=== ALL PASS ===`, exit 0. Colours: 1.
