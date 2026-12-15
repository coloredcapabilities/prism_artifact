#!/bin/bash
# Run all PRISM artifact experiments in sequence and validate the results against
# the reference dataset. This script combines E0–E4 and the attestation end-to-end part of E5
# (the Bluesim/FPGA experiments E6 and the Tamarin part of E5 are separate) into a single reproducible command.
#
# Usage:
#   ./run_all.sh [user@host] [-p port] [--quick] [--all-sqlite]
#
# Options:
#   [user@host]   SSH target override (default: root@127.0.0.1)
#   [-p port]     SSH port override (default: 10003)
#   --quick       30 s instead of 60 s interrupt-resume stress test
#   --all-sqlite  run all seven sqllogictest cases of E2 (~1 h more on QEMU)
#                 instead of the default single case ib_1_0 (~3 min)
#
# Default runtime: ~15 minutes on QEMU after the guest has booted.
#
# Colour budget: E0–E5 (attestation end-to-end) need about 47 colours (of 62 available). Run on a freshly
# booted guest. When colours are exhausted sgx_create_enclave fails with EPERM.
#
# Exit status: 0 if all experiments match the reference dataset, 1 otherwise.

set -u -o pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
. "$SCRIPT_DIR/env.sh"

# Parse arguments: --quick is ours, everything else ([user@host] [-p port]) is
# passed through to the individual scripts.
QUICK=0; ALL_SQLITE=0; PASS_ARGS=()
parse_target_args "$@"
for arg in "$@"; do
    case "$arg" in
        --quick) QUICK=1 ;;
        --all-sqlite) ALL_SQLITE=1 ;;
        *)       PASS_ARGS+=("$arg") ;;
    esac
done
set -- "${PASS_ARGS[@]}"

# Track experiment status (do not use set -e; we want to run all experiments)
declare -A STATUS
declare -A EXIT_CODE

run_experiment() {
    local name=$1
    local cmd=$2
    echo
    echo "========================================================================"
    echo "=== $(date '+%Y-%m-%d %H:%M:%S') $name"
    echo "========================================================================"
    shift 2
    # Run and tee to log file; with pipefail the status is the script's, not tee's
    "$cmd" "$@" 2>&1 | tee "$RESULTS_DIR/run_all_$name.log"
    EXIT_CODE[$name]=$?
    STATUS[$name]="done"
}

# Ensure guest is reachable
wait_for_guest 60 || exit 1

# E0: Basic test (faulttest)
run_experiment "basic_test" "$SCRIPT_DIR/run_basic_test.sh" "$@"

# E4: Isolation test (isolation negative tests part)
run_experiment "isolation_test" "$SCRIPT_DIR/run_isolation_test.sh" "$@"

# E4: Stress test (interrupt-resume stress part; asynchronous exits/resumes, OCALLs, heap churn, re-create)
if [ $QUICK = 1 ]; then
    run_experiment "stress_test" "$SCRIPT_DIR/run_stress_test.sh" "$@" --seconds 30
else
    run_experiment "stress_test" "$SCRIPT_DIR/run_stress_test.sh" "$@"
fi

# E4: HMM/kernel abuse test (malformed HMM inputs part; malformed ioctl inputs rejected cleanly)
run_experiment "abuse_test" "$SCRIPT_DIR/run_abuse_test.sh" "$@"

# E5: remote attestation end to end (attestation end-to-end part; reports verified on the host)
run_experiment "attest_test" "$SCRIPT_DIR/run_attest_test.sh" "$@"

# E4: process lifecycle and fd misuse (process lifecycle part)
run_experiment "lifecycle_test" "$SCRIPT_DIR/run_lifecycle_test.sh" "$@"

# E4: lifecycle churn and attestation under load (lifecycle churn part)
run_experiment "churn_test" "$SCRIPT_DIR/run_churn_test.sh" "$@"

# E4: hostile host: raw entry and ioctl fuzz (hostile host part)
run_experiment "host_abuse_test" "$SCRIPT_DIR/run_host_abuse_test.sh" "$@"

# E3: in-enclave allocator fuzz (allocator fuzz part)
run_experiment "pvt_fuzz_test" "$SCRIPT_DIR/run_pvt_fuzz_test.sh" "$@"

# E4: register-file confidentiality on every exit path (register-file confidentiality part)
run_experiment "regleak_test" "$SCRIPT_DIR/run_regleak_test.sh" "$@"

# E1: SGX applications (crypto, kmeans, sqlite)
run_experiment "sgx_apps" "$SCRIPT_DIR/run_sgx_apps.sh" "$@" all

# E3: PVT temporal safety test (temporal-safety stress part)
run_experiment "pvt_test" "$SCRIPT_DIR/run_pvt_test.sh" "$@"

# E3: Juliet use-after-free detection (Juliet UAF part)
run_experiment "juliet" "$SCRIPT_DIR/run_juliet.sh" "$@"

# E2: SQLite sqllogictest suite (needs the .sql scripts extracted from the corpus once)
if [ ! -d "${SQL_DIR:-$CHERI_ROOT/sqllogicscripts}" ]; then
    run_experiment "extract_sqllogic" "$SCRIPT_DIR/extract_sqllogic.sh"
fi
# Default: one case (ib_1_0: 1,308 peak live objects, 22 identifier sweeps,
# ~3 min); --all-sqlite runs all seven cases of the paper (~1 h).
if [ $ALL_SQLITE = 1 ]; then
    run_experiment "sqlite_slt" "$SCRIPT_DIR/run_sqlite_slt.sh" "$@"
else
    run_experiment "sqlite_slt" "$SCRIPT_DIR/run_sqlite_slt.sh" "$@" ib_1_0
fi

echo
echo "========================================================================"
echo "=== $(date '+%Y-%m-%d %H:%M:%S') All experiments completed"
echo "========================================================================"
echo

# Print summary of exit codes
echo "Experiment exit codes:"
for exp in basic_test isolation_test stress_test abuse_test attest_test lifecycle_test churn_test host_abuse_test pvt_fuzz_test regleak_test sgx_apps pvt_test juliet extract_sqllogic sqlite_slt; do
    if [ -n "${EXIT_CODE[$exp]:-}" ]; then
        printf "  %-20s exit=%d\n" "$exp" "${EXIT_CODE[$exp]}"
    fi
done
echo

# Validate results against reference dataset
echo "Validating results against reference dataset..."
python3 "$SCRIPT_DIR/check_results.py" "$RESULTS_DIR"
exit $?
