# Utility scripts

All scripts source `env.sh`; every setting is an environment variable with a
default, and the guest-facing scripts also accept `[user@host] [-p port]`.

| script | runs on | what it does |
|---|---|---|
| `run_all.sh [user@host] [-p port] [--quick]` | host -> guest | **one-command reproduction**: runs E0-E4 and the attestation end-to-end part of E5 in sequence (`--quick`: SQLite `select1` only and a 30 s stress test), logs to `$RESULTS_DIR/run_all_*.log`, then runs `check_results.py` and exits with its status (about 1 h on a fast host, 20 min with `--quick`; needs ~47 colours, run on a freshly booted guest; `dataset/run_all_quick_full_image.log` is a clean `--quick` run) |
| `check_results.py <results_dir> [--dataset <dir>]` | host | compares the produced logs with `dataset/`: one `MATCH` / `MISMATCH` / `MISSING` line per experiment (deterministic counters only, never timings); exit 0 iff every present experiment matches |
| `env.sh` | host | shared settings: `CHERI_ROOT`, `SGX_COMPAT`, `SSH_PORT` (default 10003), `SSH_TARGET` (default `root@127.0.0.1`), `RESULTS_DIR`, `SSH_MUX_DIR` (control socket of the one multiplexed ssh connection all scripts share; see README) |
| `start_qemu.sh [-d]` | host | boot the PRISM CheriBSD guest in QEMU via cheribuild; `-d` backgrounds it and waits for ssh |
| `run_basic_test.sh` | host -> guest | basic test: `faulttest` enclave (create, enter, contained fault, controlled-channel probe); pass = `=== ALL PASS ===` |
| `run_sgx_apps.sh [crypto\|kmeans\|sqlite\|all]` | host -> guest | the three SGX applications of Sec. VI.A with timing lines and `[pvt] REPORT` allocation counters |
| `check_app_provenance.sh [--regen]` | host (network) | re-clones the three upstream SGX applications at their pinned commits, applies `patches/apps/*.patch`, diffs against the vendored trees and checks the SQLite amalgamation hashes; prints the changed-line table of the README's E1 section; `--regen` rewrites the patches |
| `extract_sqllogic.sh [corpus_dir]` | host | convert the paper's sqllogictest cases to one-statement-per-line `.sql` files |
| `run_sqlite_slt.sh [tests...]` | host -> guest | SGX_SQLite on select1-3 and index_between 1/10/100/1000, prints the live-allocation table |
| `run_juliet.sh` | host -> guest | in-enclave Juliet CWE-415/416 run, prints the detection matrix |
| `run_pvt_test.sh` | host -> guest | temporal-safety stress test with default and 64-slot identifier budgets |
| `run_isolation_test.sh` | host -> guest | isolation negative tests: host / cross-enclave / leaked-capability accesses denied |
| `run_stress_test.sh [--seconds N]` | host -> guest | interrupt-resume stress on two enclaves (compute, OCALL storm, heap churn, destroy + re-create); pass = `=== ALL PASS ===` with `intr_resumes > 0` |
| `run_abuse_test.sh` | host -> guest | malformed `/dev/tee` requests (sizes, forged `__cap_relocs`, foreign attestation otypes, double create) rejected cleanly; pass = `=== ALL PASS ===` |
| `run_attest_test.sh` | host -> guest -> host | attestation reports for random challenges (guest), then `verify_attestation.py`: measurement recomputed from the dumped enclave bytes, Ed25519 signature verified under the HMM key, tampered reports rejected, HMM measurement recomputed from the firmware ELF (`BBL_ELF`); pass = `=== ALL PASS ===` and `VERIFY: ALL PASS` |
| `run_lifecycle_test.sh` | host -> guest | lifecycle test: kernel cleanup on SIGKILL mid-ECALL/in OCALL, fork with live enclave, fd misuse (invalid eid, double destroy, EBUSY), destroy from inside OCALL contained; pass = `=== ALL PASS ===` with 7 colours used |
| `run_churn_test.sh` | host -> guest -> host | churn test: lifecycle churn (LIFO/FIFO), 500 attestation reports verified, stale otype/caps denied; pass = `=== ALL PASS ===` and `VERIFY: ALL PASS` with 8 colours used |
| `run_host_abuse_test.sh` | host -> guest | host abuse test: garbage ECALL args, cross-stream entry, re-entrant entry, destroy mid-OCALL, 2000-ioctl fuzz; pass = `=== ALL PASS ===` with 6 colours used |
| `run_pvt_fuzz_test.sh` | host -> guest | pvt fuzz test: 4x3000 random malloc/free/realloc, UAF probes fault, double-free safe, heap exhaustion returns NULL; pass = `=== ALL PASS ===` with 1 colour used |
| `run_regleak_test.sh` | host -> guest | register-leak test: canaries in every integer register before a normal return, OCALL, abort, timer interrupt and fault; the register file is dumped at the sentry; pass = `=== ALL PASS ===`, no `LEAK` line, 1 colour used |
| `verify_attestation.py <log> <measured.bin> [--bbl <elf>]` | host | the verifier behind `run_attest_test.sh`: pure Python (hashlib only), RFC 8032 reference Ed25519 self-tested against the RFC vectors |
| `run_tamarin.sh [model.spthy]` | Tamarin image (or any host with tamarin-prover) | proves the five attestation lemmas, prints verdict / steps / time / memory |
| `mibench/run_mibench.sh`, `mibench/compare_mibench.py` | Bluesim image | MiBench cycle overhead on the baseline, PICASSO and PRISM cores |
| `rtl_tests/run_tee_rtl_tests.sh [elf_dir] [test...]` | Bluesim image (or FPGA ELF loader) | runs the bare-metal HAM / `cinvoke` / `texit` tests of `rtl_tests/` on a core (`SIM=$SIM_PRISM` default, `$SIM_PICASSO` as negative control), decodes `tohost`, prints PASS / FAIL per test and the transition cycle counts |
| `hmm_footprint.sh [bbl_elf]` | host (Docker or build host) | HMM firmware sizes: unstripped / stripped ELF, loaded text+data+bss, TEE + crypto object share, lines changed vs upstream riscv-pk (`dataset/hmm_footprint.txt`) |
| `collect_critical_path.sh <vivado project dirs>` | FPGA build host | tabulate critical path / Fmax / area from Vivado implementation reports (`dataset/fpga_timing/critical_path.csv`) |
| `make_prebuilt_tarball.sh [image] [outdir]` | host with Docker | recreates `prism-prebuilt.tar.zst`, the input of `Dockerfile.prebuilt`, from an image built from source (prunes debug symbols and the test suite from the guest, rebuilds the disk image, packs and compresses; prints the SHA-256) |

Guest-side logs are copied to `$RESULTS_DIR` (default `$CHERI_ROOT/results`).
