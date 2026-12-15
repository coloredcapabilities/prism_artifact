# stress_test — PRISM multi-enclave stress test

## Purpose

Validates runtime correctness under load:

- **Asynchronous exits and resumes**: Timer and IPI interrupts checkpoint enclave state mid-execution. The trampoline must correctly save and restore all registers, including CHERI capabilities, across these asynchronous exits. Test passes only if `__cheritee_intr_resumes > 0` (proves the asynchronous path was exercised).

- **OCALL round trips**: Rapid enclave → host → enclave transitions via `ocall_ping`. Verifies that the OCALL dispatch loop, marshalling buffers, and capability handling are correct.

- **Heap churn**: Allocates and frees buffers of varying sizes, writes deterministic patterns, and verifies them before freeing. Detects memory corruption, double-free bugs, or allocator metadata damage.

- **Multi-enclave operation**: Creates two enclaves (A and B) simultaneously and alternates ECALLs between them, then destroys A and creates C. Verifies that:
  - Multiple enclaves coexist correctly (no colour/otype conflicts)
  - Destroyed enclave colours are properly retired
  - The runtime keeps working after an enclave is destroyed

## Build

```bash
make
```

Produces `stress_app` (host) and `stress_enclave.so` (enclave).

## Usage

```bash
stress_app <enclave.so> [--seconds N] [--iters N]
```

- `--seconds N` (default 20): Run for N seconds
- `--iters N`: Run N rounds and ignore time

## Test Flow

1. Create enclaves A and B from the same `.so` file
2. **Phase 1**: Stress loop alternating between A and B:
   - `ecall_noop`: overhead baseline
   - `ecall_compute(200000, seed)`: deterministic CPU-bound loop; host verifies result
   - `ecall_ocall_storm(16)`: 16 rapid OCALLs with correctness checks
   - `ecall_malloc_churn(64)`: 64 alloc/free cycles with pattern verification
3. **Phase 2**: Destroy A, create C, run ~25% more rounds alternating B and C
4. Destroy B and C

## Pass Criterion

```
failures == 0  AND  intr_resumes > 0
```

- `failures`: any ECALL error, compute mismatch, OCALL mismatch, or heap corruption
- `intr_resumes`: number of times an interrupt checkpointed the enclave and the ECALL loop re-entered it (from `__cheritee_intr_resumes`)

If `intr_resumes == 0`, the test did not exercise the asynchronous exit path and fails even if no errors occurred.

## Output

Progress lines every ~5 seconds:
```
rounds=N ecalls=N ocalls=N intr_resumes=N
```

Final summary:
```
rounds=N
ecalls=N
ocalls=N
intr_resumes=N
failures=N
=== ALL PASS ===
```
or
```
=== FAILURE (no interrupt resumes observed) ===
```

Exit code 0 on pass, 1 on failure.
