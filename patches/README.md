# Patches

PRISM is built on PICASSO (USENIX Security '26, github.com/coloredcapabilities),
whose coloured-capability hardware, compiler and OS support PRISM reuses. The
software-side patches therefore apply to PICASSO's published forks, pinned to
a commit, and contain only what PRISM adds; the firmware (BBL) and cheribuild
patches apply to upstream CHERI repositories, which PICASSO did not modify. The
Dockerfiles apply them in order; `FPGA.md` applies the hardware one. Each patch
was generated with `git diff <base-sha> <prism-tree>`.

| patch | base repo @ commit | what it adds |
|---|---|---|
| `qemu_prism.patch` | github.com/coloredcapabilities/colored-qemu @ `9bfc11d570ee1d163c1645e4f5c1ce8b79710dc4` (PICASSO QEMU on CTSRD-CHERI/qemu `967e7a86`) | Hue-Addressed Memory (HAM) model checked at TLB fill (`target/riscv/tee_cam.c`), hue-sealed `cinvoke`/`texit`, EPVT temporal check, mapping-rigidity check (CSR 0x39B), HMM CSRs; 16 files |
| `llvm_prism.patch` | github.com/coloredcapabilities/colored-llvm @ `bc75f185e0fb3b33e9052d58ea2f3cebca149ecc` (PICASSO LLVM on CTSRD-CHERI/llvm-project `578ea4f7`) | the prismatic-capability builtins (hue/otype helpers) and `cinvoke`/`texit` support used by the trusted and untrusted runtimes |
| `cheribsd_prism.patch` | github.com/coloredcapabilities/colored-cheribsd @ `7293ce9763c41e179c70d749c73e0ca105224319` (PICASSO CheriBSD with its bitmap otype allocator, on CTSRD-CHERI/cheribsd `485c1c81`) | `/dev/tee` driver and `TEE_IOCTL_*` (`sys/riscv/riscv/tee.c`, `sys/riscv/include/tee_ioctl.h`), kernel-side enclave page handling, the TEE otype encoding in `cherireg.h`, and the libc fix that bounds the shared MRS otype pool to the application range below the hue bits (`lib/libc/stdlib/u_subr_unit.c` reads the TEE id width from CSR 0xCC1; the sweep threshold in `mrs.c` follows the pool size); 13 files (the `ccc` cross-compiler wrapper the example Makefiles use is upstream) |
| `bbl_prism.patch` | github.com/CTSRD-CHERI/riscv-pk @ `0cb596cf6e49c0014256300b614c5cd30cb90d57` (branch `cheri_purecap`) | the Hue Management Monitor: `machine/tee_color.{c,h}` (create / measure / seal / destroy, HAM programming, interrupt save-resume, fault interposition), HACL* SHA-256 and Ed25519 sources (`machine/Hacl_*.c`, with the library's `TESTING` signing stub removed and the unused SHA-384/512 headers dropped), trap-table changes and 16 KB per-hart M-mode stacks in `machine/mentry.S` / `machine/mtrap.h` / `machine/minit.c`, and `-ffunction-sections -fdata-sections -Wl,--gc-sections` in `Makefile.in` so unreferenced code is not linked |
| `cheribuild_prism.patch` | github.com/CTSRD-CHERI/cheribuild @ `d81c47ad751519c0b9ef27c092bc04002aeabd5f` | sqlite/nginx target tweaks used for the SGX_SQLite build |
| `toooba_prism.patch` | github.com/coloredcapabilities/colored-toooba @ `912bd0a98eb09150b1cee72fbff15732102c09dd` with `libs/cheri-cap-lib` = github.com/coloredcapabilities/colored-cheri-cap-lib @ `4efb9c8879838d630acab646b20996e20dcaf8e0` (PICASSO Toooba on CTSRD-CHERI/Toooba `a8299cfc01896`) | PRISM RTL: `src_Core/RISCY_OOO/procs/lib/TeeCam.bsv` (the HAM), fetch- and data-side HAM checks (`FetchStage.bsv`, `MemExePipeline.bsv`), `cinvoke`/`texit` (`Exec.bsv`, `Decode.bsv`, `CommitStage.bsv`), HMM CSRs (`CsrFile.bsv`, `CSRs.bsvi`), two-core SSITH P3 config; 18 files |
| `juliet_colored.diff` | github.com/coloredcapabilities/juliet-test-suite | PICASSO's Juliet build tweaks, kept for reference; the pinned fork commit `bfcb081d846ddc6ccf0e1486e1f09cc00a9834a5` already contains them |

The baseline CHERI-Toooba core of Table II is built from the upstream commit
`a8299cfc01896`, which is part of the colored-toooba history, so all three
cores come from one clone. The colored-toooba `.gitmodules` points
`libs/cheri-cap-lib` at a private URL; the Dockerfiles fetch the public
colored-cheri-cap-lib commit explicitly instead.

Post-submission changes contained in these patches, all motivated by the
NDSS '27 reviews and listed in `README.md` under "Changes since submission":
the mapping-rigidity check (QEMU, Toooba, BBL), HMM interposition of enclave
page faults (BBL), the colour-neutral CCP bitmap walk in QEMU, the HAM
area optimisations and the HAM entry size clamp (Toooba), the HMM hardening
and real Ed25519 signing (BBL), the `/dev/tee` driver fixes and the libc
otype-pool bound (CheriBSD).

## Application patches (`patches/apps/`)

The three SGX applications of E1 are vendored under `sgx-compat/examples/` so
the artifact is self-contained. Each tree is its pinned upstream commit plus
one patch; `utils_script/check_app_provenance.sh` verifies this by re-cloning
the upstreams, and `--regen` rewrites the patches from the vendored trees.

| patch | upstream @ commit | changed lines (enclave code / OS-interface shim / host / build) |
|---|---|---|
| `apps/CryptoEnclave.patch` | github.com/hmofrad/CryptoEnclave @ `5c606157464bba7a5b408edb5b772161db6dd0ad` | 14 / 0 / 124 / 340 |
| `apps/sgx-kmeans.patch` | github.com/dsc-sgx/sgx-kmeans @ `8ab60358be126c0e8ae9ef2bc73bb30d7f13acc6` | 16 / 0 / 102 / 363 |
| `apps/SGX_SQLite.patch` | github.com/yerzhan7/SGX_SQLite @ `c470f0a6afcbb2461a94faa6045df47450c3354b` | 14 / 77 / 30 / 465 |

`SGX_SQLite/Enclave/sqlite3.{c,h}` are not upstream's SQLite 3.19.3 but the
amalgamation of github.com/CTSRD-CHERI/sqlite @
`db0b6b9bfc684dac2b5f1e9208e8c777b5979814` (SQLite 3.22.0 with the CHERI
alignment and bounds fixes), exactly as `cheribuild.py sqlite-riscv64-purecap`
produces it; the script checks their hashes. Excluded from the patches and the
comparison: generated EDL proxies, binaries, test data, upstream README and
LICENSE files and the sample signing keys.

"Enclave code" is the application's own enclave sources and EDL. "OS-interface
shim" is SGX_SQLite's `ocall_types.h` and `Enclave/ocall_interface.c`, the two
files upstream wrote to describe the Linux/glibc interface to the enclave
(hand-copied `struct stat` and typedefs, libc-call forwarding stubs); they
change for any non-glibc target. The paper's discussion section counts 16, 25
and 16 changed lines: the enclave-code column of this table after the
reductions described in `CHANGES.md` (item 16), with the paper's 16 SQLite
lines being a bound check in the B-tree integrity checker (`btreeHeapInsert`)
that the artifact's amalgamation does not carry (see the platform-porting note).

What the enclave-code and shim lines are:

- *Measurement*: none in the application sources. The `[pvt] REPORT` line is
  emitted by the generated ECALL dispatcher: our Makefiles pass `--pvt-report`
  to `edl_codegen.py`, which adds a `tee_pvt_report()` call after each ECALL
  and routes the runtime's report through the enclave's own print OCALL. On the
  host side, `clock()` timing and the CSV line (15-16 lines per app).
- *Platform porting*, needed on any CHERI/CheriBSD target and not specific to
  PRISM: the SGX_SQLite shim (`ocall_types.h`: glibc struct layouts replaced
  by the CheriBSD headers, 63 lines; `ocall_interface.c`: the Linux-only
  `O_TMPFILE` dropped and an `fcntl64` stub, 14 lines), an in-memory database
  instead of a file, and its result callback written with `snprintf` instead
  of `std::string` (no libc++ inside the enclave; 12 lines). The SQLite
  amalgamation itself (`sqlite3.c`, `sqlite3.h`) is the CHERI port,
  CTSRD-CHERI's 3.22.0 (github.com/CTSRD-CHERI/sqlite @ `db0b6b9`, as
  `cheribuild.py sqlite-riscv64-purecap` generates it; hash-checked by the
  script), not upstream's 3.19.3. The CHERI port is 150 lines on the official
  3.22.0 amalgamation: 16-byte instead of 8-byte rounding in `ROUND8` and
  friends, front padding in the memory layer and `_Alignas` on two structs,
  so that 16-byte capabilities stored in SQLite's packed allocations stay
  aligned. Without it (official 3.22.0 or upstream's 3.19.3, otherwise the
  same build) select1 dies in the B-tree code with a CHERI exception on a
  misaligned capability (console `CHERI EXCEPTION ... cause=3`, process
  SIGBUS). The paper's version of the port applied the same alignment fix to
  3.19.3 by hand, plus a 16-line bound on the coverage heap of the B-tree
  integrity checker (`btreeHeapInsert`/`btreeHeapPull`, the "16 lines" of the
  paper's discussion section); that bound is not in the artifact's
  amalgamation, and none of the workloads runs `PRAGMA integrity_check`.
- *SGX-API gaps of the runtime*: sealing (`sgx_seal_data`) is not provided, so
  sgx-kmeans' `Sealing/` unit is not compiled. The SDK headers the samples
  include (`sgx_tseal.h`, `sgx_key.h`, `sgx_utils.h`) exist as declaration-only
  stubs whose functions are marked `unavailable`, so upstream includes compile
  and a call to a missing API is a compile-time error. CryptoEnclave's
  `void printf` wrapper on top of its print OCALL compiles as on SGX because its
  Makefile puts `sgx-compat/include/tlibc/` first (a `stdio.h` without a
  `printf` prototype, like Intel's tlibc); an enclave that defines the standard
  `int printf`, as Intel's sample enclaves do, builds unchanged because the
  runtime's own `printf`/`puts` are weak.
- *Upstream fixes*: sgx-kmeans passed an array of host pointers through
  `[in, count=ndata] float**`, which marshals the pointers rather than the
  points; flattened to `float*` (2 EDL + 10 enclave lines). CryptoEnclave hashed
  `len+1` bytes of its input; now `len` (12 lines, plus 2 debug prints
  removed). sgx-kmeans' convergence tolerance is 1e-8 instead of 1e-4 and it
  prints the last 20 labels instead of the first 20 (workload tuning for the
  paper's runs).
- *Build/harness*: our Makefiles (`edl_codegen.py --pvt-report` instead of
  `sgx_edger8r`, no `sgx_sign`), the `run_all.sh` wrappers, sgx-kmeans'
  `gen_points.py` and SGX_SQLite's sqllogictest helpers.
