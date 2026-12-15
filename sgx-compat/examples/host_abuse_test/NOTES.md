# Host Abuse Test — Implementation Notes

## Overview
This test models a HOSTILE HOST PROCESS that owns enclaves and deliberately misuses the TEE driver (`/dev/tee`) and the raw enclave entry mechanism (`cinvoke`). The goal is to verify that the enclave, HMM, and kernel remain safe and the guest OS survives all abuse attempts.

## Test Cases

### [1] Garbage ECALL Arguments (1 colour)
**What it proves:** The enclave entry trampoline and HMM safely handle malformed or malicious entry arguments from the host.

**Sub-cases:**
- [1a] Out-of-range ECALL index (999): Tests that the enclave dispatcher rejects invalid function IDs
- [1b] NULL args pointer: Tests NULL-pointer handling in the entry path
- [1c] Args pointer into unmapped memory: Tests that dereferencing invalid host memory is caught
- [1d] Args pointer into enclave memory: Tests that the host cannot trick the enclave into accessing its own memory via args
- [1e] Normal ECALL after abuse: Verifies the enclave remains usable after all garbage attempts

**Acceptable outcomes:** Each abuse case should return an error status, trigger a contained CHERI fault (SIGPROT/SIGBUS/SIGSEGV caught by sigsetjmp), or return a non-zero status. The final normal ECALL must succeed.

**Observed:** Out-of-range ECALL indices are caught by the generated dispatcher (returns SGX_ERROR_INVALID_FUNCTION 0x1001).

### [2] Cross-Stream and Re-entrant Entry (2 colours)
**What it proves:** Multiple enclaves can coexist safely, and the HMM/kernel prevent or safely handle nested/re-entrant enclave entries.

**Sub-cases:**
- [2a] Enclave A makes OCALL, host runs ECALL in B during the handler: Tests that the HMM can track two independent enclave contexts
- [2b] Attempt re-entrant entry into A while A's OCALL is pending: Tests that nested entry is either rejected or handled safely
- [2c] Both enclaves work normally afterwards

**Acceptable outcomes:** Cross-stream entry (A → host → B) should work correctly. Re-entrant entry (A → host → A while A is active) should either fail cleanly or be handled by the HMM's SSA mechanism. Both enclaves must remain usable.

**Observed:** Cross-stream entry works correctly. Re-entrant entry is treated as the resume of the pending OCALL (the nested cinvoke returns 0, the outer ECALL completes with the right result).

### [3] Destroy Mid-OCALL with Stale Caps (2 colours)
**What it proves:** Sealed capabilities become unusable after `sgx_destroy_enclave` (colour retired, HMM scrubs the region), and the system prevents use-after-free attacks.

**Sub-cases:**
- [3a] Create C, run ECALL with OCALL, then destroy C
- [3b] Try to use the saved code_cap/data_cap after destroy: Should trigger a CHERI fault (tag cleared or capability invalid) or a hardware denial (colour retired)
- [3c] Create D and verify it works fine

**Acceptable outcomes:** Using stale caps must trigger a signal (SIGPROT, SIGBUS, or SIGSEGV). The new enclave D must work correctly.

**Observed:** The destroy succeeds (returns SGX_SUCCESS 0x0). The ECALL loop then re-enters with the now-dead sealed pair and gets SIGPROT (signal 34, caught). The stale cinvoke returns 0x544c4146 (TEE_FAULT_MAGIC).

### [4] Seeded Ioctl Fuzz (≤1 colour)
**What it proves:** The kernel's `/dev/tee` driver robustly handles arbitrary ioctl calls with random data, preventing crashes, panics, or unexpected behaviour.

**Sub-cases:**
- 2000 iterations (configurable via `FUZZ_SEED` and `FUZZ_ITERS` env vars) of random ioctl calls
- 70% known ioctls (CREATE, GEN_ATT), 30% random ioctl numbers
- Arguments filled with 30% zeros, 30% 0xff, 40% random bytes
- Unexpected CREATE successes are closed immediately to avoid colour exhaustion
- Faults are caught via sigsetjmp and counted
- Errno histogram is printed
- Survivor enclave is created and run after fuzz

**Acceptable outcomes:** Process must survive all iterations (no crash). At most 3 unexpected successful CREATE calls (the random data is unlikely to form a valid enclave). Survivor enclave must work correctly.

**Observed:** Process survived all 2000 iterations. 0 faults, 0 unexpected successes. Errno histogram: EINVAL (22) x1400, ENOTTY (25) x600 (random ioctl numbers).

## Colour Usage
- Test [1]: 1 enclave
- Test [2]: 2 enclaves
- Test [3]: 2 enclaves (C then D)
- Test [4]: 1 enclave (survivor)
- **Total: 6 colours** (within the per-run limit)

## Bugs Found

Writing this test found that the generated ECALL dispatcher (edl/edl_codegen.py) accepted marshalling blocks and OCALL buffers inside the enclave and silently ignored unknown ECALL ids, and the host loop (urts/sgx_urts.c) reported an enclave abort exit as SGX_SUCCESS. Fixed in the runtime: the dispatcher now performs Intel-edger8r-style `sgx_is_outside_enclave` checks on the argument block, the OCALL buffer and every [in]/[out] pointer parameter (range = the enclave's CAM region recovered from the data capability, via the new purecap-asm accessor `__tee_get_data_cap` in trts/tee_ecall_trampoline.S), returns SGX_ERROR_INVALID_FUNCTION / SGX_ERROR_INVALID_PARAMETER, the trampoline hands that status back in a0, and the host maps a0 to sgx_status_t (0 → SUCCESS, 0xDEAD<<48 abort → new SGX_ERROR_ENCLAVE_CRASHED 0x1006, dispatcher statuses pass through, anything else → SGX_ERROR_UNEXPECTED). `sgx_is_within_enclave`/`sgx_is_outside_enclave` were hue-based before and could not see a host (hue-0) capability pointing into the enclave.

## Output Format
- Each test case prints `[N] description` followed by sub-case results
- Sub-cases print `    description : PASS|FAIL`
- Final output: `Summary: N passed, M failed`, `colours used: 6`, `=== ALL PASS ===` or `=== FAIL ===`
- Exit code 0 if all pass, 1 otherwise
