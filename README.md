# PRISM Artifact

Trusted Execution Environments (TEEs) protect sensitive code and data from external interference, but lack inherent memory safety. CHERI can enforce spatial memory safety at the object level. Attempts to establish a TEE using CHERI primitives suffer from (1) expensive capability revocation operations, (2) need to rely on the host OS to support provenance tracking and physical memory protection, (3) expensive domain transitions, and (4) lack of support for remote attestation.

We introduce prismatic capabilities and present PRISM, a TEE architecture for CHERI leveraging prismatic capabilities to create userspace enclaves while addressing these challenges. PRISM binds enclave `hues' (identifiers) in prismatic capabilities to physical memory access controls, enables O(1) ownership establishment without memory sweeps, and supports efficient domain transitions that atomically activate and deactivate prismatic capabilities. Additionally, PRISM enables remote attestation of its enclaves. We demonstrate that execution of userspace enclaves in PRISM incurs only moderate overhead (<=15%), a significant improvement over the same workloads under Intel SGX.

```bibtex
@inproceedings{Gulmez27,
  author    = {G{\"u}lmez, Merve and Caulfield, Adam and Englund, H{\aa}kan and Asokan, N. and Nyman, Thomas},
  title     = {{PRISM}: Lightweight Enclave Isolation with Prismatic Capabilities},
  booktitle = {Network and Distributed System Security Symposium (NDSS)},
  year      = {2027}
}
```

> [!IMPORTANT]
> **Scope.** The paper's SPEC CPU 2006 and FPGA numbers (application timings,
> Table II area, critical path) cannot be reproduced on a commodity desktop:
> SPEC is licensed and the measurements need a Xilinx VCU118.  Everything else is reproduced: the functional and
> security claims on QEMU, the attestation protocol in Tamarin, and the
> hardware claims in cycle-accurate Bluespec simulation of the real RTL
> (MiBench stands in for SPEC).
>
> **Time budget** (16-core desktop, 32 GB RAM, 50 GB free disk):
>
> | step | human | compute |
> |---|---|---|
> | build the images (`Dockerfile.prebuilt` + `Dockerfile.tamarin`; from source: ~8 h) | ~5 min | ~15 min |
> | [basic test](#basic-test) | ~5 min | ~5 min |
> | [all QEMU experiments](#one-command-for-all-qemu-experiments) (`run_all.sh`: E0-E4 and the end-to-end part of E5) | ~10 min | ~1 h (`--quick`: ~20 min) |
> | [Bluespec simulation](./Bluespec_simulation.md) (E6) | ~10 min | ~2-4 h |
> | [Tamarin proofs](#vic-remote-attestation-e5) (E5) | ~2 min | ~2 min |
> | **total** | **< 1 h** | **~3.5-5.5 h** (from source: ~11-13 h) |

## What is in this artifact

PRISM has five components. This repository ships the runtime in source,
patches for the other four on top of PICASSO's published repositories
(github.com/coloredcapabilities), and Dockerfiles that rebuild
the whole stack.



## Structure: paper claims -> experiments

`[QEMU]` runs in the Docker image; `[Bluespec Simulator]` runs in the full or
Bluesim-only image; `[dataset only]` cannot be regenerated without an FPGA or
a SPEC licence.

- [Basic test (E0)](#basic-test) `[QEMU]`: enclave create / enter / exit, contained in-enclave fault, OS-induced page fault interposed by the HMM
- [VI.A SGX applications (E1, C1)](#via-sgx-applications-e1) `[QEMU]` + `[dataset only]`: CryptoEnclave, sgx-kmeans and SGX_SQLite run in PRISM enclaves; the paper's timings come from the FPGA
- [VI.A SPEC CPU 2006](#via-spec-cpu-2006-dataset-only) `[dataset only]`: overhead factor PRISM 1.06x vs PICASSO 1.05x; C6 is evaluated with MiBench instead (E6)
- [Live-allocation bound (E2, C2)](#live-allocation-bound-e2) `[QEMU]`: peak live tracked objects of the SQLite workloads vs the 2^15 bound
- [VI.B Fixed costs](#vib-fixed-costs) `[dataset only]` + `[Docker]`: Table II area, critical path, HMM footprint
- [VI.C Temporal safety (E3, C3)](#vic-temporal-safety-e3) `[QEMU]`: Juliet CWE-416 392/392, temporal-safety stress, allocator fuzz
- [VI.C Isolation and robustness (E4, C4)](#vic-isolation-against-a-hostile-os-and-host-and-robustness-under-load-e4) `[QEMU]`: HAM denials, malformed HMM inputs, process lifecycle, hostile host, register-file confidentiality, interrupt-resume stress, churn
- [VI.C Remote attestation (E5, C5)](#vic-remote-attestation-e5) `[QEMU]` + `[Docker]`: Tamarin proofs; reports verified end to end
- [Bluespec simulation (E6, C6, C7)](./Bluespec_simulation.md) `[Bluespec Simulator]`: MiBench cycle overhead; bare-metal HAM/`cinvoke`/`texit` tests

Raw data behind every figure and table is under [`dataset/`](./dataset/). The log of the README flow inside a freshly built image is [`dataset/docker_validation_run.log`](./dataset/docker_validation_run.log).

---

## Getting Started

### Requirements

x86-64 host with Docker, 8+ cores, 32 GB RAM recommended, 50 GB free disk
(the images take ~6 GB on disk with `Dockerfile.prebuilt`, 28 GB from source).
Tested on Ubuntu 22.04/24.04. No special hardware for anything tagged `[QEMU]`.

### Build the images

Two images cover every experiment:

```sh
./docker_install.sh                     # installs Docker if missing (log out/in afterwards)
docker build --network=host -f Dockerfile.prebuilt -t prism         .  # E0-E4, E5 end to end, E6: ~15 min
docker build --network=host -f Dockerfile.tamarin  -t prism-tamarin .  # E5 Tamarin proofs: ~2 min, 0.2 GB
```

`prism` holds the QEMU software stack and the three Bluesim cores (`docker
images` shows ~9 GB; ~3 GB of that is the guest disk image's empty space,
which is stored sparse). `prism-tamarin` holds only Tamarin 1.12.0 and Maude
3.5.1 (release binaries, nothing compiled), on its own base image because the
Tamarin binary needs a newer Ubuntu than the CHERI toolchain. `prism` can
instead be built entirely from source with `Dockerfile` (below); the Tamarin
image is the same either way.

**Fast path (`Dockerfile.prebuilt`).** Only the two slow, PICASSO-derived
parts come prebuilt: CHERI LLVM/clang with the CheriBSD guest (hours, scales
with cores) and the three Bluesim cores (~1 h, single-threaded `bsc`). PRISM's
own code is still built from the pinned sources and `patches/`: CHERI-QEMU
with the HAM model, the HMM firmware (BBL), the SGX-compatible runtime and
every example. The resulting image has the same paths and environment as the
full one, so everything below applies unchanged.

The prebuilt parts are one tarball, `prism-prebuilt.tar.zst` (699 MB), attached
to the [v1.0 release](https://github.com/coloredcapabilities/prism_artifact/releases/tag/v1.0)
together with its `.sha256`. `docker build` downloads it, checks it against
the SHA-256 pinned in `Dockerfile.prebuilt` and unpacks it; nothing has to be
fetched by hand. It contains:

| path in the image | what |
|---|---|
| `cheri/output/sdk` | CHERI LLVM/clang, lld, binutils and the purecap sysroot (no QEMU, no debug files) |
| `cheri/output/cheribsd-riscv64-purecap.img`, `.../boot/kernel` | CheriBSD guest with `/dev/tee` and gdb; debug symbols and the base-system test suite removed |
| `cheri/Toooba` | the baseline, PICASSO and PRISM Bluesim cores and `Tests/` |
| `cheri/cheribsd/tests_programs/ccc` | cross-compiler wrapper used by the example Makefiles |
| `.ssh/id_ed25519` | throwaway key the guest accepts (local VM only) |

The tarball is copied out of an image built from source with `Dockerfile`
and validated with this README. `utils_script/make_prebuilt_tarball.sh prism`
recreates it from such an image; the contents match, the SHA-256 differs
(file timestamps), so pass the new hash with `--build-arg PREBUILT_SHA256=...`.

**Full build from source (`Dockerfile`).**

```sh
docker build --network=host -t prism .  # ~8 h on 16 cores, 28 GB
```

The full image clones the pinned repositories listed in
[`patches/README.md`](./patches/README.md), applies the PRISM patches and builds
the CheriBSD disk image, the PRISM QEMU and firmware, the example enclaves and
the three Bluesim cores. The two halves can also be built from source
separately:

```sh
docker build --network=host -f Dockerfile.qemu       -t prism         .  # QEMU stack only, ~5 h, 27 GB
docker build --network=host -f Dockerfile.experiment -t prism-sim     .  # Bluesim cores only, ~3 h, 2 GB
```

If a clone fails with a transient server error, re-run the same command: the
completed layers are cached.

### Run

Two terminals: one for the guest console, one for the host-side scripts.

```sh
# terminal 1: start the container and boot the guest (3-5 min to "login:")
docker run -it --name prism-run prism
./utils_script/start_qemu.sh            # guest console; ssh forwarded to port 10003

# terminal 2: host side, inside the same container
docker exec -it prism-run bash
cd ~/cheri && ./utils_script/run_basic_test.sh
```

All scripts read `SSH_PORT` (default `10003`) and `SSH_TARGET` (default
`root@127.0.0.1`) and accept `[user@host] [-p port]`.

### One command for all QEMU experiments

With the guest booted, E0 to E4 and the end-to-end part of E5 run and check
themselves against `dataset/`:

```sh
./utils_script/run_all.sh            # ~1 h; --quick: SQLite select1 only and a 30 s stress test (~20 min)
```

It ends with one `MATCH` / `MISMATCH` / `MISSING` line per experiment and
exits 0 only if everything matches (`check_results.py` compares deterministic
counters, never timings).

Run it on a freshly booted guest. Every enclave creation consumes one hardware
colour (hue), colours are never reused within a boot, and a boot has 62.
`run_all.sh --quick` needs about 48. When they are exhausted,
`sgx_create_enclave` fails with `ioctl failed: Operation not permitted`; reboot
the guest (`pkill -u "$USER" -f "[q]emu-system-riscv64cheri -M"`, then `start_qemu.sh`).

### Basic Test

`utils_script/run_basic_test.sh` runs the `faulttest` enclave (~1 minute):
creation, `cinvoke` entry and `texit` return, an out-of-bounds access inside
the enclave (caught by the HMM, reported as `SGX_ERROR_ENCLAVE_LOST`, enclave
reusable afterwards), and a controlled-channel probe (the host revokes an
enclave page with `mprotect`; the page fault is taken by the HMM, not the
kernel).

Pass criterion: `=== ALL PASS ===` and `app exit=0`.

<details>
<summary>Expected output (QEMU, clean run)</summary>

```
Enclave created (eid=32768)
[1] ecall_benign (expect SGX_SUCCESS)
    PASS
[2] ecall_fault (expect ENCLAVE_LOST = fault caught by HMM)
    PASS (in-enclave fault contained, host survived)
[3] ecall_benign again (expect SGX_SUCCESS = enclave reusable)
    PASS
[4] ecall_touch(off=0x200000) before unmap (expect SGX_SUCCESS)
    PASS
[5] host mprotect(enclave page 0x41600000, PROT_NONE) -> 0; ecall_touch (expect ENCLAVE_LOST = page fault caught by HMM)
    PASS (OS-induced page fault contained by HMM, host survived)
[6] host restores protection (mprotect RW -> 0); ecall_touch (expect ENCLAVE_LOST: revoked PTE is not lazily refilled)
    PASS (page stays revoked until the OS remaps it explicitly)
[7] ecall_benign again (expect SGX_SUCCESS)
    PASS
Enclave destroyed
=== ALL PASS ===
app exit=0
```

</details>

---

## VI.A SGX applications (E1)

**Claim (C1) [SGX compatibility]:** the three open-source SGX applications of
the paper (CryptoEnclave, sgx-kmeans, SGX_SQLite) build from their upstream
sources against the SGX-compatible runtime and run inside PRISM enclaves
(Sec. V.D, VI.A). The EDL interfaces are unchanged and the enclave code
changes by 14 to 16 lines per application. The paper's end-to-end timings were
measured on the FPGA ([`dataset/sgx_apps/`](./dataset/sgx_apps/)); on QEMU
this experiment shows the applications completing and reports their
allocation profile.

**Resources:** ~5 human-minutes + ~15 compute-minutes.

```sh
./utils_script/run_sgx_apps.sh            # or: run_sgx_apps.sh crypto | kmeans | sqlite
```

**Results.** Every run exits 0 and the `[pvt] REPORT` counters match
[`dataset/sgx_apps/qemu_pvt_reports.txt`](./dataset/sgx_apps/qemu_pvt_reports.txt)
(`peak_live` 1 for sha256, 4 for aes_cbc, 9 for kmeans, 230 for SQLite
select1; `untracked=0`). Timings on QEMU are not a claim.

<details>
<summary>Expected output (excerpt)</summary>

```
##### crypto_sha256 #####
EXIT=0
[pvt] REPORT peak_live=1 live_now=1 untracked=0 total_alloc=2 total_free=1 swept_caps=0 slots=32767 sweeps=0

##### crypto_aescbc #####
EXIT=0
[pvt] REPORT peak_live=4 live_now=4 untracked=0 total_alloc=7 total_free=3 swept_caps=0 slots=32767 sweeps=0

##### kmeans_100k_k2 #####
EXIT=0
[pvt] REPORT peak_live=9 live_now=1 untracked=0 total_alloc=9 total_free=8 swept_caps=0 slots=32767 sweeps=0

##### sqlite_select1 #####
EXIT=0
select1, 6.398438, 71.984375, 1.250000
[pvt] REPORT peak_live=230 live_now=0 untracked=0 total_alloc=58297 total_free=58297 swept_caps=184 slots=32767 sweeps=1
```

</details>

**Provenance.** Each `sgx-compat/examples/<app>` tree is a pinned upstream
commit plus one patch in [`patches/apps/`](./patches/apps/).
`./utils_script/check_app_provenance.sh` (needs network) re-clones the
upstreams, verifies this, and prints the table below; expected last line
`APP PROVENANCE: OK`. The SQLite amalgamation is the CHERI port
(CTSRD-CHERI/sqlite, SQLite 3.22.0), hash-checked by the script.
[`patches/README.md`](./patches/README.md) explains every changed line.

| app | upstream @ commit | enclave code | OS-interface shim | host code | build/harness |
|---|---|---|---|---|---|
| CryptoEnclave | github.com/hmofrad/CryptoEnclave @ `5c60615` | 14 | 0 | 124 | 340 |
| sgx-kmeans | github.com/dsc-sgx/sgx-kmeans @ `8ab6035` | 16 | 0 | 102 | 363 |
| SGX_SQLite | github.com/yerzhan7/SGX_SQLite @ `c470f0a` | 14 | 77 | 30 | 465 |

The shim column is SQLite's `ocall_types.h` and `ocall_interface.c`, which
describe the OS interface to the enclave and change for any non-glibc target.

## VI.A SPEC CPU 2006 (dataset only)

**Paper result (not an AE claim):** overhead factor ~1.06x geomean for PRISM
against 1.05x for PICASSO (Sec. VI.A). SPEC is licensed and the measurement
needs a VCU118, so the plotted factors are provided as data in
[`dataset/spec/spec_overhead_factor.csv`](./dataset/spec/spec_overhead_factor.csv)
with the procedure in [`FPGA.md`](./FPGA.md#spec-cpu-2006-sec-via-datasetspec).
The same property, that PRISM adds no cycles over PICASSO, is reproduced with
MiBench in the [Bluespec simulation (E6)](./Bluespec_simulation.md).

## Live-allocation bound (E2)

**Claim (C2) [Scalability]:** the 2^15 bound on simultaneously live
temporally-tracked objects per enclave is not reached by the paper's SQLite
workloads: peak live objects are 130-230 on `select1-3` and 1,308-1,673 on
the `index_between` cases (at most 5.1% of the bound), with no fallback to
untracked allocations (added in response to the reviews; Sec. VI).

**Resources:** ~10 human-minutes + ~1 compute-hour for all seven cases;
`select1` alone takes ~2 minutes.

```sh
./utils_script/extract_sqllogic.sh                     # once; fetches the sqllogictest corpus
./utils_script/run_sqlite_slt.sh                       # all seven cases
./utils_script/run_sqlite_slt.sh select1 select2       # subset
```

**Results.** `status` is `PASS` for every test, and `peak_live`,
`total_alloc` and `sweeps` match
[`dataset/sqlite_pvt/slt_summary.txt`](./dataset/sqlite_pvt/slt_summary.txt)
exactly. `swept_caps` can differ by a few capabilities between runs (by under 0.1%:
30141 vs 30147 on `ib_1_0` in our last run) and is not compared; `exec_s` is
host-dependent.

<details>
<summary>Expected output</summary>

```
test       status statements peak_live total_alloc sweeps swept_caps exec_s
select1    PASS   1031       230       58297       1      184        73.734375
select2    PASS   1031       130       9384        0      0          64.585938
select3    PASS   3351       199       101373      3      489        182.125000
ib_1_0     PASS   10022      1308      740835      22     30147      135.234375
ib_10_0    PASS   10033      1482      829355      25     38805      205.125000
ib_100_0   PASS   10123      1673      847136      26     35118      671.148438
ib_1000_0  PASS   3792       1539      203329      6      9605       1278.992188
```

</details>

## VI.B Fixed costs

**Paper result (not an AE claim):** PRISM adds ~16% logic, ~11% registers and
~8% memory to CHERI-Toooba on the VCU118 (Table II); the critical path grows
from 35.4 ns to 38.6 ns (PICASSO) and 39.2 ns (PRISM); the HMM firmware
occupies 273.7 KB (Sec. VI.B).

Table II and the critical path need Vivado 2019.1; [`FPGA.md`](./FPGA.md)
gives the build flow and our numbers are in
[`dataset/fpga_timing/`](./dataset/fpga_timing/). The HMM footprint is
measured on the firmware built in the image:

```sh
./utils_script/hmm_footprint.sh
```

It prints the unstripped ELF size (the paper's 273.7 KB), the stripped size
and the loaded footprint ([`dataset/hmm_footprint.txt`](./dataset/hmm_footprint.txt),
table in [`FPGA.md`](./FPGA.md#hmm-footprint-sec-vib-datasethmm_footprinttxt)).

## VI.C Temporal safety (E3)

**Claim (C3) [Security evaluation: temporal safety]:** all 392 vulnerable
Juliet CWE-416 use-after-free cases are detected by the enclave's temporal
allocator and none of the 392 benign cases is flagged (Sec. VI.C); the
allocator keeps working under identifier exhaustion (sweeps, reuse,
stale-capability revocation); 4x3000 random malloc/free/realloc operations
are robust.

**Resources:** ~10 human-minutes + ~27 compute-minutes.

```sh
./utils_script/run_juliet.sh        # Juliet use-after-free detection (~10 compute-minutes)
./utils_script/run_pvt_test.sh      # temporal-safety stress (~15 compute-minutes)
./utils_script/run_pvt_fuzz_test.sh # in-enclave allocator fuzz (~2 compute-minutes)
```

**Juliet.** All `good` and `bad` entries of the NIST Juliet CWE-416 cases are
compiled unmodified into one enclave and called through the SGX ECALL
interface. A `bad` case that returns `SGX_ERROR_ENCLAVE_LOST` was detected;
a `good` case must return `SGX_SUCCESS`. Pass criterion: `392 / 392` for both
`bad detected` and `good clean`, and the final line
`[OK] all bad cases detected, no false positives`. Our run:
[`dataset/juliet/`](./dataset/juliet/).

<details>
<summary>Expected output</summary>

```
=== In-enclave Juliet detection matrix ===
bad (vulnerable)             detected   total
CWE-416 use-after-free       392        392

good (benign)                clean      total
CWE-416                      392        392

[OK] all bad cases detected, no false positives
```

</details>

**Temporal-safety stress** (`pvt_test`). Runs twice: with the default budget
(32,767 slots) and with `TEE_PVT_SLOTS=64`, which exhausts the identifiers
after 64 allocations and forces sweeps. Both runs print
`REVOCATION+REUSE OK` (4,096 free/reuse rounds, 0 failures); the 64-slot run
also prints `SWEEP REVOKED STALE CAP OK`. Our runs:
[`dataset/pvt_test/`](./dataset/pvt_test/).

<details>
<summary>Expected output (64-slot run, tail)</summary>

```
--- revocation under reuse ---
reuse rounds=4096
  ok=4096
  failed=0
REVOCATION+REUSE OK
--- sweep revokes stale stored cap ---
stash tag before free=0x1
stash tag after sweep=0x0
SWEEP REVOKED STALE CAP OK
PVT TEST: PASS
```

</details>

**Allocator fuzz** (`pvt_fuzz_test`). 4 rounds x 3000 seeded random
malloc/free/realloc operations: patterns intact, no overlapping or untagged
allocations, use-after-free probes fault, double free is a safe no-op, heap
exhaustion returns NULL. Pass criterion: 6 `: PASS` lines and
`=== ALL PASS ===`. Our run:
[`dataset/pvt_fuzz_test/pvt_fuzz_test_qemu.txt`](./dataset/pvt_fuzz_test/pvt_fuzz_test_qemu.txt).

<details><summary>Expected output</summary>

```
=== PRISM PVT fuzz test ===
[1] random malloc/free/realloc 4x3000 ops, patterns intact (max live 495877 bytes) : PASS
[2] no overlapping or untagged allocations in 4 rounds : PASS
[3] UAF probes: 16/4096/70000 read + 256 write + realloc all fault : PASS
[4] double free: safe no-op, enclave usable : PASS
[5] heap exhaustion: NULL after 2 x 64KB (<=40), realloc OK : PASS
[6] enclave still usable (ping=42) : PASS
Summary: 6 passed, 0 failed
=== ALL PASS ===
app exit=0
```

</details>

## VI.C Isolation against a hostile OS and host, and robustness under load (E4)

**Claim (C4) [Security evaluation: isolation and robustness]:** the HAM denies
every access to enclave memory that does not carry the enclave's hue, and
hues are never reused within a boot (Sec. IV, VI.C); the HMM validates enclave
descriptions and attestation requests before trusting them (Sec. V.B); the
kernel driver reclaims enclave resources when a process dies (Sec. V.C); a
hostile host that misuses the raw entry and the driver is contained (Sec. V.C,
V.D); only the exit status leaves the enclave in registers, on any exit path.
Under load, the HMM's asynchronous exit and resume is lossless, and enclaves
survive create/destroy churn and attestation under load.

**Resources:** ~15 human-minutes + ~12 compute-minutes.

```sh
./utils_script/run_isolation_test.sh   # HAM denials                        (~2 compute-minutes)
./utils_script/run_abuse_test.sh       # malformed inputs to the HMM        (~1)
./utils_script/run_lifecycle_test.sh   # process lifecycle and fd misuse    (~1)
./utils_script/run_host_abuse_test.sh  # hostile host: raw entry, ioctl fuzz (~1)
./utils_script/run_regleak_test.sh     # register-file confidentiality      (~1)
./utils_script/run_stress_test.sh      # interrupt-resume stress            (~3; 60 s default, --seconds N)
./utils_script/run_churn_test.sh       # churn and attestation under load   (~1.5)
```

Every script ends with `=== ALL PASS ===` and exit 0. Our runs are under
[`dataset/`](./dataset/) in one directory per test.

| part | what it shows | pass criterion |
|---|---|---|
| isolation (`isolation_test`) | the host reading enclave memory, or using a leaked hue capability, gets `SIGBUS` (console `DENIED`); an enclave reading another enclave's memory gets `SGX_ERROR_ENCLAVE_LOST`; after destroy the leaked capability hits no mapping | 6 `PASS` lines (7 with the setup step) |
| malformed HMM inputs (`hmm_abuse_test`) | wrong sizes, bad `__cap_relocs` tables, attestation requests for other enclaves, double create are refused with `EINVAL`/`EPERM`/`EBUSY`, never a crash | 14 `: PASS` lines |
| lifecycle (`lifecycle_test`) | a child killed mid-ECALL or in an OCALL handler, fork, fd misuse and destroy-from-inside-OCALL leave the parent and fresh enclaves working | 5 `: PASS` lines, `colours used: 7` |
| hostile host (`host_abuse_test`) | garbage ECALL arguments, re-entrant entry, destroy mid-OCALL and 2000 random `/dev/tee` ioctls are contained | 18 `: PASS` lines, `colours used: 6` |
| register leak (`regleak_test`) | canaries in every register before `texit`, OCALL exit, `abort()`, a timer interrupt and a fault: only a0, a1 and the sentry reach the host; resumes restore everything | 6 `: PASS` lines, no `LEAK` line |
| interrupt-resume stress (`stress_test`) | two enclaves run compute, OCALL storms and heap churn for 60 s while timer interrupts land anywhere, including in the entry trampoline | `failures=0`, `intr_resumes` in the thousands |
| churn (`churn_test`) | 3+3 enclaves created and destroyed LIFO/FIFO with strictly increasing otypes; 500 attestation reports under load, the first 3 verified on the host | 10 guest `: PASS` lines, `VERIFY: ALL PASS` |

<details>
<summary>Expected output (summary lines of each part)</summary>

```
isolation_test    6 x "PASS ..."                               === ALL PASS ===   app exit=0
hmm_abuse_test    14 x ": PASS"                                === ALL PASS ===   app exit=0
lifecycle_test    Summary: 5 passed, 0 failed    colours used: 7   === ALL PASS ===   app exit=0
host_abuse_test   Summary: 18 passed, 0 failed   colours used: 6   === ALL PASS ===   app exit=0
regleak_test      Summary: 6 passed, 0 failed    colours used: 1   === ALL PASS ===   app exit=0
stress_test       ecalls=12288 ocalls=49152 intr_resumes=14616 failures=0   === ALL PASS ===   app exit=0
churn_test        Summary: 10 passed, 0 failed   === ALL PASS ===   app exit=0   VERIFY: ALL PASS
```

The stress counters depend on the host's speed; `check_results.py` checks
`failures=0` and `intr_resumes>0`. Challenges and signatures in the churn test
differ from run to run.

</details>

## VI.C Remote attestation (E5)

**Claim (C5) [Attestation: Tamarin proof and end-to-end verification]:** the
five security properties of the remote-attestation protocol (report
authenticity, HMM integrity, enclave integrity, key secrecy, freshness) are
proven as Tamarin lemmas (Sec. VI.C, Appendix C); a report the HMM signs for an
enclave verifies from public information alone (Sec. IV, VI.C).

**Resources:** ~3 human-minutes + ~3 compute-minutes.

```sh
# Tamarin proofs (separate image):
docker build --network=host -f Dockerfile.tamarin -t prism-tamarin .   # ~2 min
docker run --rm prism-tamarin                                           # ~2 compute-minutes

# Attestation end to end (QEMU image, guest booted):
./utils_script/run_attest_test.sh                                       # ~1 compute-minute
```

**Tamarin.** The model is [`tamarin/prism_attestation.spthy`](./tamarin/prism_attestation.spthy).
Expected: five `verified` lines and `TAMARIN: all 5 lemmas verified`. Proof
steps are deterministic (6, 6, 6, 2, 6); times depend on the host.

<details>
<summary>Expected output</summary>

```
lemma            verdict     steps    time(s)  mem(MiB)
signature_check  verified        6       0.57       495
tcb_code_check   verified        6       0.60       494
encl_code_check  verified        6       0.58       495
key_secrecy      verified        2       0.57       496
freshness        verified        6       0.59       495
TAMARIN: all 5 lemmas verified
```

</details>

**End to end.** `attest_test` requests reports with random challenges inside
the guest; `utils_script/verify_attestation.py` (pure Python Ed25519) checks
on the host that the measurement equals the SHA-256 of the bytes the loader
measured, that the HMM measurement equals the SHA-256 of the firmware's
immutable bytes, that every signature verifies under the HMM public key, and
that a report with a flipped challenge bit or rebound to another otype does
not. The prototype signs with the RFC 8032 test-vector key so that reports can
be verified offline; a deployment provisions a per-device key. Expected: 7
guest `: PASS` lines, `=== ALL PASS ===`, 8 `VERIFY ... : PASS` lines and
`VERIFY: ALL PASS`. Our run:
[`dataset/attest_test/attest_test_qemu.txt`](./dataset/attest_test/attest_test_qemu.txt).

<details><summary>Expected output (abridged)</summary>

```
=== PRISM attestation test ===
    [1] report for own enclave, non-zero signature : PASS
    [2] report measurement == create measurement : PASS
    [3] different challenge -> different signature : PASS
    [4] same challenge -> same signature : PASS
    [5] HMM measurement identical across reports : PASS
    [6] second enclave: same measurement, own otype, different signature : PASS
    [7] both enclaves entered : PASS
Summary: 7 passed, 0 failed
=== ALL PASS ===
VERIFY Ed25519 self-test (RFC 8032 test vector 1) : PASS
VERIFY reports found in the guest log : PASS (3 reports)
VERIFY HMM public key is the documented key : PASS (d75a980182b10ab7...)
VERIFY measurement == SHA-256 of the dumped measured bytes : PASS (279111545b57661b...)
VERIFY Ed25519 signature verifies for every report : PASS (3 reports, 2 enclave otypes)
VERIFY report with a flipped challenge bit does not verify : PASS
VERIFY report rebound to another otype does not verify : PASS
VERIFY HMM measurement == SHA-256 of the firmware [_ftext, __stop___cap_relocs) : PASS
VERIFY summary: 8 passed, 0 failed
VERIFY: ALL PASS
```

</details>



## Repository layout

```
Dockerfile, docker_install.sh    full image: QEMU-based stack + the three Bluesim cores
Dockerfile.prebuilt              same image in ~20 min: prebuilt clang/CheriBSD/Bluesim cores, PRISM parts from source
Dockerfile.qemu                  QEMU-based stack only
Dockerfile.experiment            the three Bluesim cores only (Bluespec_simulation.md)
Dockerfile.tamarin               Tamarin + Maude for the attestation-protocol proofs
rtl_tests/                       bare-metal HAM / cinvoke / texit tests for Bluesim and the FPGA (E6)
tamarin/                         Tamarin model of the remote-attestation protocol (5 lemmas)
patches/                         PICASSO base -> PRISM patches, application patches (patches/README.md)
sgx-compat/                      SGX-compatible runtime + EDL generator + example enclaves
utils_script/                    experiment drivers (utils_script/README.md)
dataset/                         raw numbers behind every figure/table (dataset/README.md)
appendix/                        NDSS artifact appendix (LaTeX)
FPGA.md                          hardware build and hardware-only claims
CHANGES.md                       changes since the submission
LICENSE, CITATION.cff
```

## Author environment

Software numbers (QEMU) were produced on an x86-64 Ubuntu 24.04 host with the
Docker toolchain above. Hardware numbers were produced on a VCU118 with Vivado
2019.1.3, two-core `soc_bluespec_p3` at 25 MHz, CheriBSD 15.0-CURRENT
(purecap), and the HMM firmware built with the CHERI LLVM of the image.
