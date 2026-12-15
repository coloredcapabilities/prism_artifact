# Changes since submission

The patches contain sixteen changes made after the NDSS submission. Items 1-6
respond to the reviews and are described in the rebuttal; items 7-16 come from
a code review of the HMM and the driver and from the new tests in E4 while
preparing this artifact. None changes the paper's measurements; all will be in
the camera-ready.

1. **Mapping rigidity** (Toooba, QEMU, HMM): a HAM entry now also requires
   `PA - region_base == VA - enclave_base` (masked compare of the low
   log2(pages) bits), so the OS cannot permute or alias pages inside an
   enclave region. CSR 0x39B arms it per entry at creation.
2. **Page-fault interposition** (HMM): page faults are no longer delegated to
   the kernel; an enclave-origin page fault terminates the invocation through
   the HMM fault handler (basic test step [5]).
3. **CCP bitmap walk colour** (QEMU model only): the sealing-bitmap read made
   on behalf of a coloured host pointer no longer inherits the enclave hue.
   This fixed a QEMU-only crash of SGX_SQLite after timer interrupts.
4. **HAM area** (Toooba): stored NAPOT mask and single-adder EPVT address
   derivation; see `FPGA.md` for the effect on area and critical path.
5. **QEMU model strictness** (QEMU only): accesses with a non-hue capability
   (host, OS) to a valid HAM region are now denied as in the RTL; the model
   previously let them through. Needed for E4 (isolation negative tests) to be meaningful.
6. **HAM entry size clamp** (Toooba): programming a region smaller than one
   page is clamped to one page instead of producing an all-zero NAPOT mask
   (which would have matched every address). Defensive only; the HMM never
   programs sub-page regions. Found while reviving the bare-metal tests (E6, RTL tests).
7. **HMM hardening** (HMM): (a) an interrupt taken inside the entry trampoline
   is now checkpointed like any other (the trampoline's dispatch word is saved
   alongside the registers and restored on resume) instead of being returned
   to; the HMM never `mret`s into an enclave with a supervisor interrupt
   pending, which previously let the kernel save a live enclave register
   file. (b) The `__cap_relocs` table and its parameters are validated (inside
   the measured pages, whole entries, destinations and targets inside the
   region) before any sealed capability is written from it, and they are bound
   by the measurement. (c) The measurement is a standard SHA-256 over a
   self-describing header block and per-page blocks (`sha256sum`-reproducible,
   see `SGX_URTS_DUMP_MEASURED` in `sgx-compat/urts/sgx_urts.c`); the old
   format misused the hash's finalisation call per page. (d) Attestation
   requests are checked (buffer in plain DRAM, otype of a live enclave), the
   HMM measurement covers text and rodata only, debug self-verification is
   gone. (e) Destroy requires a live enclave and cannot target the HMM's own
   self-lock entry; enclave regions must be disjoint, inside DRAM and away
   from the HMM. (f) Dead code removed: the unused TweetNaCl Ed25519 and
   SHA-256/512 files (HACL* is the only crypto), a never-set segment table,
   an unreachable resume path. Exercised by E4 (malformed HMM inputs and interrupt-resume stress).
8. **Driver fixes** (CheriBSD `/dev/tee`): an attestation report can only be
   requested for the enclave created on the calling fd (`EINVAL` otherwise;
   `EIO` if the HMM refuses), and a create rejected by the HMM leaves the
   caller's mapping intact instead of removing its `vm_map` entry, which made
   the process's next `munmap` panic the kernel (found by E4, malformed HMM inputs part).
9. **Runtime** (`sgx-compat`): freestanding `memset`/`memcpy`/`memmove`/
   `memcmp`/`strlen` for enclaves built without libc and `-Wl,-z,defs` in the
   template Makefiles (an undefined symbol used to link silently and fault at
   its first call), interrupt-resume / OCALL / fault counters and the fault
   cause exported to applications (`urts/ecall_table.h`), and the measurement
   dump above.
10. **Attestation signing** (HMM): the HACL* Ed25519 wrapper imported into the
    firmware still carried the library's `TESTING` stub, which replaced the
    signature with `secret XOR digest` (32 bytes, the other 32 uninitialised).
    The reports of the submission-era firmware were therefore not signatures,
    and disclosed the signing key. The stub is removed (signing is the verified
    HACL* code, checked against the RFC 8032 vectors on the host and by E5, remote attestation end-to-end part),
    the port's inverted `true`/`false` shim is corrected, and the HMM
    measurement is narrowed from `[_ftext, _etext)`, which included the
    capability table the firmware fills in at boot, to the immutable
    `[_ftext, __stop___cap_relocs)`, so a verifier can recompute it from the
    firmware ELF. Found by E5, which did not exist before. The signing code
    (about 11 KB of text) was dead before and dropped by the linker, so the
    firmware text grows by that much, and the per-hart M-mode stack grows from
    one page to four: the signing path needs about 6 KB of stack, and with
    upstream riscv-pk's 4 KB page the first real signature overflowed it and
    hung the machine. The firmware is now also linked with
    `-ffunction-sections -fdata-sections -Wl,--gc-sections` (text 63,104 to
    56,376 bytes; the unreferenced verification code and two unused HACL
    headers are gone), so the net loaded footprint is 193.7 KB.
11. **Libc otype pool bounds** (CheriBSD `lib/libc`): the shared otype pool is
    now bounded to `[CHERI_OTYPE_USER_MIN, 2^(21-id_width)-1]` using CSR 0xCC1,
    the user-mode read-only alias of the HMM's TEE_ID_WIDTH, gated by
    `-DMRS_READ_TEE_ID_WIDTH` in `lib/libc/stdlib/Makefile.inc`, and `mrs.c`
    derives its sweep threshold from the pool size instead of a constant. This
    prevents long-lived processes (such as `sshd`) from allocating otypes with
    hue 1+ and being killed by the HAM. Found while measuring colour consumption
    for `run_all.sh` (E0-E5).
12. **Runtime hardening** (`sgx-compat`): the generated ECALL dispatcher (EDL
    codegen) now performs Intel-edger8r-style `sgx_is_outside_enclave` checks on
    the marshalling block, the OCALL buffer and every [in]/[out] pointer
    parameter (range = the enclave's CAM region recovered from the data
    capability, via the new purecap-asm accessor `__tee_get_data_cap` in
    `trts/tee_ecall_trampoline.S`), returns SGX_ERROR_INVALID_FUNCTION /
    SGX_ERROR_INVALID_PARAMETER, the trampoline hands that status back in a0, and
    the host maps a0 to sgx_status_t (0 → SUCCESS, 0xDEAD<<48 abort →
    SGX_ERROR_ENCLAVE_CRASHED 0x1006, dispatcher statuses pass through, anything
    else → SGX_ERROR_UNEXPECTED). `sgx_is_within_enclave`/
    `sgx_is_outside_enclave` were hue-based before and could not see a host
    (hue-0) capability pointing into the enclave; `include/sgx_trts.h` declares
    them with C linkage so the C++ enclaves (CryptoEnclave, sgx-kmeans,
    SGX_SQLite, TrustFL) resolve them. Found by E4 (hostile host part).
13. **Allocator OOM fix** (trts `dlmalloc_nonreuse`): an out-of-memory malloc
    inside an enclave now returns NULL instead of faulting. Three NULL
    dereferences on `dlmalloc_nonreuse`'s failure path were fixed (bound_ptr did
    CSetBounds on NULL and wrote `mem2chunk(NULL)->pad`; the post-allocation
    dirty-bit/accounting block in `dlmalloc_internal` and the accounting in
    `internal_memalign` dereferenced `mem2chunk(NULL)`); `enclave_dlmalloc.c` now
    also reports arena exhaustion through the `__pvt_debug` hook. Found by E3 (allocator fuzz part).
14. **Capability-derivation review** (`sgx-compat`): a pass over every place
    the runtime creates or hands over a capability. Code: the SSA slot that
    held the data capability re-pointed at the SSA was named "data cap" and
    `__tee_get_data_cap` returned it; it is now `SSA_OFF_SSA_CAP` and the
    accessor returns the enclave-wide data capability exactly as `cinvoke`
    delivered it (`SSA_OFF_ENCLAVE_CAP`; same base/length, address = base).
    `sgx_is_outside_enclave` derives the enclave range directly as
    [base, base+length) of that capability (the loader places `.text` at
    offset 0 of the mapping and the HMM sets base = that address, so no
    rounding is needed). The EDL generator now rejects OCALL pointer
    parameters without [in]/[out]/[inout]/[string] instead of storing a
    16-byte capability into an 8-byte slot (no shipped EDL used that path).
    Comments: "otype 0 bypasses confinement" wording replaced by the actual
    rule (the HAM hue check applies only to addresses inside a CAM region;
    host memory is outside every region), and `enclave_dlmalloc.c` no longer
    claims `CHERI_SET_BOUNDS`/`SAFE_FREEBUF` are disabled — both are enabled
    by the trts Makefile, so every pointer `malloc` returns carries
    per-allocation bounds plus the temporal otype. A second pass over the
    long-form documentation fixed stale statements: `sgx-compat/README.md`
    (allocator, heap/stack sizes, file list), `enclave_pvt.h` (alloc/free bit
    semantics, slot count source), the abort stub comment, the urts exit-code
    table, `sgx_error.h` (two codes shared value 0x7; unused codes now carry
    Intel's values, `SGX_DEBUG_FLAG` is a flag not a status), test notes, and
    the Juliet design documents now carry a status header describing the
    implemented behaviour. No behaviour change for the shipped experiments;
    all 13 re-run MATCH on a fresh boot.
15. **Register scrub on synchronous exits** (`sgx-compat` trampoline): the
    `abort()` exit (`__tee_abort_exit_with_caller`) did not scrub the register
    file at all, `a1` was never cleared on normal and OCALL exits, and `csp`
    was deliberately kept because of a wrong belief that `texit` needs a stack
    pointer (it is a plain unsealing jump in both the QEMU model and Toooba;
    the host stub reloads its own csp from a PCC-relative slot). The scrub
    macro now zeroes sp and a1 and also runs on the abort path, so only a0 and
    the sentry in ca2 reach the host. The HMM's asynchronous scrub was already
    complete for the integer registers. Floating-point registers are not
    scrubbed on any path (out of scope). Found by the new E4 (register-file confidentiality part), which built
    against the old trampoline reports 2/4/29 leaked registers on the normal,
    OCALL and abort exits, three of them tagged capabilities into the enclave.
16. **Application provenance** (`sgx-compat`, `patches/apps/`): the vendored
    CryptoEnclave, sgx-kmeans and SGX_SQLite trees are now verifiably their
    pinned upstream commit plus one patch each
    (`utils_script/check_app_provenance.sh`), and claim C1 states the
    changed-line counts instead of "unmodified". Along the way: 28 leftover
    debug lines were removed from `sqlite3.c`, which is now byte-identical to
    the CTSRD-CHERI amalgamation; an obsolete register-clobber workaround in
    CryptoEnclave's hash loops was removed (SHA-256 and HMAC of a 1.5 MB file
    verified against the host with and without it); the runtime's `printf`
    and `puts` are weak so an enclave may define its own; and `select1.sql`,
    the SQLite workload of E1, was gitignored and therefore missing from a
    fresh clone of the artifact. The application changes were then cut to
    what the table in E1 shows: the measurement hooks moved out of the
    sources into the generated ECALL dispatcher (`edl_codegen.py
    --pvt-report`), the runtime gained an SDK-style `include/tlibc/stdio.h`,
    declaration-only `sgx_tseal.h`/`sgx_key.h`/`sgx_utils.h` and the
    `sgx_read_rand` prototype so the upstream sources compile as written, and
    SGX_SQLite's `ocalls.c` is compiled as C again.
