# In-enclave Juliet (CWE-416 use-after-free)

The NIST Juliet CWE-416 test cases, compiled unmodified into a single enclave
and driven through the SGX ECALL interface. Backs claim C3 of the paper
(Sec. VI.C); the runner is `utils_script/run_juliet.sh` and the reference
output is in `dataset/juliet/`.

## How a case is scored

Every `good` and `bad` function becomes one ECALL. The host compares the
status the ECALL returns:

| case | expected status | verdict |
|---|---|---|
| `bad` (vulnerable) | `SGX_ERROR_ENCLAVE_LOST` | detected |
| `good` (benign)    | `SGX_SUCCESS`            | clean |

`SGX_ERROR_ENCLAVE_LOST` is what the untrusted runtime reports when the HMM's
synchronous-fault path (`tee_enclave_fault`) catches a CHERI or temporal
violation inside the enclave, deactivates the hue and returns to the host with
`TEE_FAULT_MAGIC`. Because the HMM scrubs the frame and the return sentry stays
valid, the *same* enclave is reused for the next case: the whole suite runs in
one enclave and consumes one hue. `SGX_ERROR_ENCLAVE_CRASHED` is reserved for
`abort()` and is not used here.

Pass criterion: `392 / 392` for both `bad detected` and `good clean`, and the
final line `[OK] all bad cases detected, no false positives`.

## Build

`build_juliet.sh` needs the test-case sources; the Dockerfiles set both paths:

```sh
JULIET_TC=<juliet>/testcases JULIET_SUP=<juliet>/testcasesupport ./build_juliet.sh
```

`gen_case_table.py` generates the ECALL table. The default build contains the
392 CWE-416 cases only. Setting
`JULIET_CWES="CWE415_Double_Free CWE416_Use_After_Free"` restores the larger
1157-case build.

## Why only CWE-416 is claimed

The CWE-415 double-free cases are built by the larger configuration but are
not part of any claim:

- The C `malloc`/`free` double frees are a safe no-op in this allocator — a
  second free of an already-revoked slot returns without faulting — so they
  score as "MISS" by design rather than as a missed detection.
- The 68 C++ CWE-415 cases (48 `new`/`delete` and the 20 class-based
  `malloc_free_*_81a..84a` variants) fault in the `good` variant as well as
  the `bad` one, because the freestanding enclave runtime does not support
  that C++ path. A fault in both variants is not a detection.
