# PRISM SGX-Compat SDK

An Intel SGX-compatible programming model for CHERI RISC-V Trusted Execution Environments. Write enclaves using the familiar SGX API (ECALLs, OCALLs, EDL interface definitions), running on CHERI hardware with capability-based isolation instead of Intel microcode.

## How It Works

```
 Host App                          Enclave (.so)
┌────────────────┐                ┌─────────────────┐
│ sgx_create_enclave()            │                 │
│       │                         │  tee_entry      │
│ sgx_ecall(eid, ...)  ──cinvoke──▶  dispatch ECALL │
│       │              ◀──texit───│  OCALL → host   │
│ __ocall_dispatch()              │  return         │
│       │              ──cinvoke──▶  resume          │
│       ◀──────────────◀──texit───│                 │
│ sgx_destroy_enclave()           │                 │
└────────────────────────────────────────────────────┘
          /dev/tee + BBL (M-mode security monitor)
```

- **Enclave entry**: hardware `cinvoke` (no trap to monitor). 
- **Isolation**: Hue-Addressed Memory (HAM) checks each access's capability colour (hue) against the colour of the physical region it targets *after* address translation (the per-core region table is the CAM); colors are M-mode-minted and unforgeable, so neither the OS nor other enclaves can reach enclave memory. Destroyed colors are retired, never reused.
- **Attestation**: SHA-256 measurement + Ed25519 signature at creation time (via BBL).
- **Interrupts**: Timer interrupts save/restore enclave state transparently. Host re-enters automatically.

## Project Structure

```
sgx-compat/
├── include/          SGX API headers (sgx_urts.h, sgx_error.h, etc.)
├── trts/             Trusted runtime (linked INTO the enclave as lib/libenclave_rt*.a)
│   ├── tee_ecall_trampoline.S   Entry/exit/OCALL/interrupt handling (purecap asm)
│   ├── enclave.ld               Linker script (single-segment layout, SSA at +0x800)
│   ├── enclave_dlmalloc.c       Heap: CTSRD dlmalloc_nonreuse with per-allocation
│   │                            bounds + temporal (PVT) otype stamping
│   ├── enclave_pvt.c            Private Validity Table: slot alloc/revoke, sweep
│   ├── sgx_trts.c               sgx_is_within/outside_enclave (range from data cap)
│   ├── enclave_*stubs*.c/.cpp   Freestanding libc/libc++ glue; libm objects are
│   │                            pulled from the sysroot's libm.a
│   └── Makefile                 Builds libenclave_rt.a (32 MB heap, SGX apps) and
│                                libenclave_rt_small.a (1 MB heap, tests)
├── urts/             Untrusted runtime (linked into the host app)
│   ├── sgx_urts.c              Enclave lifecycle + ECALL/OCALL loop
│   └── tee_cinvoke_ecall.S     cinvoke wrapper
├── edl/              Interface definition language tooling
│   └── edl_codegen.py          Generates marshalling stubs from .edl
└── examples/
    ├── template/        Starter project — copy this for new enclaves
    ├── faulttest/       Basic test: contained in-enclave fault, OS page-fault interposition
    ├── isolation_test/  Negative isolation tests (host / cross-enclave / leaked capability)
    ├── stress_test/     Interrupt-resume, OCALL and heap stress on two enclaves
    ├── hmm_abuse_test/  Malformed /dev/tee ioctl inputs must be rejected cleanly
    ├── pvt_test/        Temporal-safety stress (identifier exhaustion, sweeps)
    ├── attest_test/     Attestation report generation + offline Ed25519 verification
    ├── lifecycle_test/  Kernel cleanup when processes die or misuse the fd
    ├── churn_test/      Create/destroy churn, attestation under load, stale caps
    ├── host_abuse_test/ Hostile host: garbage ECALL args, re-entry, stale caps, ioctl fuzz
    ├── pvt_fuzz_test/   Allocator fuzz, UAF probes, double free, heap exhaustion
    ├── CryptoEnclave/, sgx-kmeans/, SGX_SQLite/, TrustFL/   SGX applications
    └── juliet/          In-enclave Juliet CWE-415/CWE-416 (CWE-416 is the claimed result)
```

## Quick Start

### 1. Copy the template

```bash
cp -r examples/template examples/my-enclave
cd examples/my-enclave
```

### 2. Define your interface (Enclave/Enclave.edl)

```c
enclave {
    trusted {
        public void my_ecall([in, size=len] uint8_t *data, size_t len);
    };
    untrusted {
        void print_message([string, in] const char *str);
    };
};
```

### 3. Implement enclave logic (Enclave/Enclave.c)

```c
#include "Enclave_t.h"
#include "enclave_malloc.h"

void my_ecall(uint8_t *data, size_t len)
{
    uint8_t *buf = malloc(len);
    // ... process data securely ...
    print_message("done");  // OCALL to host
    free(buf);
}
```

### 4. Implement host app (App/App.c)

```c
#include "sgx_urts.h"
#include "Enclave_u.h"

// OCALL implementation (called by enclave)
void print_message(const char *str) {
    printf("[enclave] %s\n", str);
}

int main() {
    sgx_enclave_id_t eid;
    sgx_launch_token_t token = {0};
    int updated = 0;

    sgx_create_enclave("./enclave.so", 0, &token, &updated, &eid, NULL);
    my_ecall(eid, data, sizeof(data));
    sgx_destroy_enclave(eid);
}
```

### 5. Build and run

```bash
make            # builds enclave.so + app
make install    # copies to QEMU rootfs

# In QEMU:
cd /root/enclave
./app ./enclave.so
```

## EDL Syntax

The EDL (Enclave Definition Language) declares the enclave boundary:

```c
enclave {
    trusted {
        // ECALLs: host → enclave
        public void compute([in, size=n] float *data, size_t n,
                           [out, size=n] float *result);
    };
    untrusted {
        // OCALLs: enclave → host
        void log_event([string, in] const char *msg);
    };
};
```

**Parameter attributes:**
- `[in]` — copied from caller to callee
- `[out]` — copied from callee back to caller
- `[in, out]` — both directions
- `[string, in]` — null-terminated string (auto-sized)
- `size=expr` — byte count for buffer parameters

## API Reference

### Host Side (urts)

| Function | Description |
|----------|-------------|
| `sgx_create_enclave(path, ...)` | Load enclave .so, register with /dev/tee, get sealed capabilities |
| `sgx_ecall(eid, args)` | Enter enclave (handles OCALL/interrupt loop internally) |
| `sgx_destroy_enclave(eid)` | Release enclave resources |

### Enclave Side (trts)

| Function | Description |
|----------|-------------|
| `malloc/free/calloc/realloc` | Heap allocation from a static arena (32 MB in `libenclave_rt.a`, 1 MB in `libenclave_rt_small.a`); every pointer is bounded to its allocation and carries a temporal otype, so a use-after-free faults in hardware |
| `sqrt/pow/sin/...` | Math functions (objects extracted from the sysroot's `libm.a`) |
| `sgx_is_within_enclave` / `sgx_is_outside_enclave` | Address-range checks against the enclave's mapping (used by the generated dispatcher) |
| Any OCALL declared in EDL | Calls out to host, resumes on return |

## Configuration

| Option | Default | Description |
|--------|---------|-------------|
| Heap | 32 MB (`libenclave_rt.a`) or 1 MB (`libenclave_rt_small.a`) | Compiled into the runtime archive (`HEAP_SIZE` / `HEAP_SIZE_SMALL` in `trts/Makefile`); pick the archive in your Makefile's `ENCLAVE_LIBS` |
| Stack | 2 MB | Fixed in `enclave.ld` (`.stack` section size) |
| `TEE_PVT_SLOTS` (env, host side) | 32767 | Temporal slots requested at creation (`sgx_create_enclave` reads the variable) |

