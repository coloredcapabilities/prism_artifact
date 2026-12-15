# Churn Test (E5, lifecycle churn part)

Tests enclave lifecycle churn, attestation under load, and temporal safety of destroyed enclaves.

## What it checks

**Phase 1: Lifecycle churn** (6 colours)  
Creates 3 enclaves, destroys them in LIFO order (last-in-first-out); creates 3 more, destroys in FIFO order (first-in-first-out). Verifies:
- Every create succeeds and returns a unique otype (hardware colour)
- Otypes are strictly increasing within a boot (colours never reused)
- Each enclave is callable (ECALL returns correct checksum)
- After each destroy, remaining enclaves still work

**Phase 2: Attestation under load** (1 colour)  
One enclave, 500 `TEE_IOCTL_GEN_ATT` reports (`--reports N`) with fresh random challenges; ~21 reports/s on QEMU, so 500 take ~25 s. Verifies:
- All succeed
- Measurement and HMM measurement identical across all reports
- No two signatures equal (Ed25519 determinism check: each unique challenge → unique signature)
- Prints throughput (reports/s) for performance monitoring
- First 3 reports printed in full for offline verification via `verify_attestation.py`

**Phase 3: Stale state** (1 colour)  
Destroys an enclave, saves its sealed capabilities and otype, creates a new enclave. Verifies:
- `TEE_IOCTL_GEN_ATT` with the old otype on the new enclave's fd → `EINVAL` (driver checks otype matches fd)
- Direct `cinvoke` with the stale sealed caps is denied: observed on QEMU the entry reaches enclave mode, faults at once (the colour has no live enclave) and the HMM's terminal-fault path hands control back to the host with a0 = TEE_FAULT_MAGIC; a host-side CHERI signal is also accepted
- The new enclave still works after the stale-cap tests

## Colour usage

**Default mode** (`./churn_app ./churn_enclave.so`): **8 colours total** (6+1+1)  
Safe to run when other tests in the same boot need ~25 colours (boot budget is 62).

**`--exhaust` mode**: creates enclaves until the firmware rejects creation (colours exhausted), then checks:
- The failure is a clean error (not a crash)
- After destroying all enclaves, a create still fails (colours never return within a boot)
This mode **ends the boot's colour budget** — the run script does NOT use it by default.

## Expected output

Default mode prints:
- Phase 1: `[1.1]` through `[1.4]` checks (all PASS)
- Phase 2: First 3 attestation reports in `ATTEST otype=.../chal=.../measurement=...` format, throughput
- Phase 3: `[3.1]` through `[3.3]` checks (all PASS)
- Final: `Summary: N passed, 0 failed`, `=== ALL PASS ===`, exit 0

The runner script (`run_churn_test.sh`) copies the app and enclave to the guest, runs with `SGX_URTS_DUMP_MEASURED=...` (for offline measurement verification), copies back the measured bytes, and runs `verify_attestation.py` on the host to check the first 3 reports' Ed25519 signatures and measurements.

Pass: `=== ALL PASS ===` (guest) + `VERIFY: ALL PASS` (host) + `CHURN TEST: PASS` (runner), exit 0.
