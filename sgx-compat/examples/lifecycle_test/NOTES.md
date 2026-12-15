# Lifecycle Test

Tests kernel driver cleanup paths when processes die or misuse `/dev/tee` fd.

## Test Cases

**[1] Child killed mid-ECALL (SIGKILL)**  
Proves: kernel frees enclave resources (HMM colour, CAM entry, contiguous pages) when process dies during an active ECALL. Parent can create and run enclaves afterwards.  
Colours: 2 (child + parent)

**[2] Child killed during OCALL handler**  
Proves: kernel cleanup works even when the process is killed while executing host-side OCALL code (not inside the enclave). Parent can still create enclaves.  
Colours: 2 (child + parent)

**[3] Fork with live enclave**  
Proves: child process does not interfere with parent's enclave after fork. The HMM state belongs to the creating process/fd. Parent's enclave remains usable after child exits.  
Colours: 1 (parent only; child does not create)

**[4] FD misuse within one process**  
Proves: runtime correctly rejects invalid operations: ECALL with non-existent eid, double destroy, ECALL after destroy. A second `TEE_IOCTL_CREATE` on the fd that already holds an enclave is rejected with EBUSY.  
Colours: 1 (one enclave used for all checks)

**[5] Destroy from inside OCALL**  
Proves: calling `sgx_destroy_enclave` from within an OCALL for the calling enclave is contained. Observed on QEMU: the destroy returns SGX_SUCCESS, the ECALL loop then re-enters with the now-dead sealed pair and gets SIGPROT (caught with sigsetjmp in the app), the process survives and a fresh enclave works. This exercises the edge case where the enclave's mmap and state are torn down while the ECALL loop still wants to resume.  
Colours: 1 (destroyed) + 1 (fresh) = 2 (but we count the destroyed one here, fresh is for verification)

## Total Colour Usage

**7 colours** across all test cases (the boot budget is 62 colours; colours are never reused within a boot).

## Commands

Build:
```bash
cd examples/lifecycle_test
make
```

Run on guest (manual):
```bash
./lifecycle_app ./lifecycle_enclave.so
```

Run via artifact script:
```bash
cd ~/cheri/prism-artifact
./utils_script/run_lifecycle_test.sh
```
