# HMM Abuse Test

Robustness test for the CHERI RISC-V TEE `/dev/tee` ioctl interface (kernel + firmware).

## Purpose

Validates that malformed parameters to `TEE_IOCTL_CREATE` and `TEE_IOCTL_GEN_ATT` are rejected cleanly without crashing the kernel. After all the abuse cases, verifies that a valid enclave still works.

## Test Cases

1. **Bad size**: `tic_size` not a page multiple (3 pages + 1 byte) → expect EINVAL (a page multiple that is not a power of two is legal: the kernel rounds it up)
2. **Too small**: 2-page enclave (too small for firmware save area + PVT bitmap) → expect EPERM (firmware rejects, otype=0)
3. **Bad relocs size**: `tic_cap_relocs_size` not a multiple of 40 → expect EPERM
4. **Relocs outside measured**: relocs table offset outside `tic_static_size` → expect EPERM
5. **Relocs dest outside**: reloc entry's `cap_location` outside the measured region → expect EPERM
6. **Relocs target OOB**: reloc entry's `cap_base + cap_length` outside the enclave → expect EPERM
7. **Relocs misaligned**: reloc entry's `cap_location` not 16-byte aligned → expect EPERM
8. **Huge static_size**: `tic_static_size = ~0ULL` → expect graceful handling (either EPERM or capped by firmware; kernel must survive and fd must close cleanly)
9. **GEN_ATT abuse**:
   - 9a: `GEN_ATT` on fresh fd (no enclave) with `tar_otype` 0 → expect EINVAL
   - 9b: Create valid enclave
   - 9c: `GEN_ATT` with wrong otype (`otype ^ (1<<15)`) → expect EINVAL
   - 9d: `GEN_ATT` with wrong otype (`otype + 1`) → expect EINVAL
   - 9e: `GEN_ATT` with correct otype → expect success, signature non-zero
10. **Double create**: Second `CREATE` on an fd that already holds an enclave → expect EBUSY
11. **Valid enclave**: Create a fresh enclave with `sgx_create_enclave`, call `ecall_benign`, destroy → expect SGX_SUCCESS

## Pass Criterion

- Cases 1–8, 9a, 9c, 9d, 10: ioctl must **fail** (any errno).
- Cases 9e, 11: ioctl/ecall must **succeed**.
- The kernel must not crash or panic on any input.
- After all test cases, a valid enclave must still be creatable and functional.

## Expected errno Values

Based on `tee.c` and firmware behavior:

- **EINVAL** (22): Size/VA validation failures (cases 1)
- **EPERM** (1): Firmware rejects the enclave (otype=0 returned) due to bad parameters (cases 2–7) or huge static_size (8)
- **EBUSY** (16): Second CREATE on an fd that already has an enclave (case 10)
- **EINVAL** (22) or **EIO** (5): GEN_ATT with wrong otype (cases 9a, 9c, 9d) — the kernel is being updated to return EINVAL when the otype doesn't match the fd's enclave, and EIO when the firmware refuses

Note: The test treats "ioctl failed with any errno" as passing for the negative cases, since the precise errno may depend on firmware implementation details. The key is that the kernel survives and the error is returned cleanly.

## Build & Run

```bash
make
make install
# In QEMU:
cd /root/abuse_enclave
./abuse_app ./abuse_enclave.so
```

## Output Format

```
[1] <description> -> <result> : PASS|FAIL
[2] ...
...
=== ALL PASS ===
```

or

```
=== FAILURE === (n passed, m failed)
```

Exit code: 0 on all pass, 1 on any failure.
