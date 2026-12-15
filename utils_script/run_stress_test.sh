#!/bin/bash
# Stress test (E4, interrupt-resume stress part): sgx-compat/examples/stress_test. Two enclaves are hammered
# for a fixed time with no-op, compute, OCALL-storm and heap-churn ECALLs, then
# one is destroyed and a third created. Timer interrupts land inside enclave
# code and inside the entry trampoline, so this exercises the HMM's
# asynchronous exit (checkpoint, CAM deactivate, register scrub) and the
# resume gate thousands of times; the host verifies every result.
#
#   ./run_stress_test.sh [user@host] [-p port] [--seconds N]   (~N+1 compute-min; default 60 s)
#
# Pass criterion: "=== ALL PASS ===" and exit 0, with intr_resumes > 0 (the
# asynchronous-exit path was actually taken).
set -u
SECONDS_ARG=60; PASS_ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --seconds) SECONDS_ARG=$2; shift ;;
        *) PASS_ARGS+=("$1") ;;
    esac
    shift
done
set -- "${PASS_ARGS[@]}"
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/stress_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/stress_test'
gscp_to "$E/stress_app" "$E/stress_enclave.so" /root/stress_test/
gssh "cd /root/stress_test && timeout $((SECONDS_ARG * 4 + 120)) ./stress_app ./stress_enclave.so --seconds $SECONDS_ARG; echo \"app exit=\$?\"" | tee "$RESULTS_DIR/stress_test.log"
grep -q "=== ALL PASS ===" "$RESULTS_DIR/stress_test.log" && echo "STRESS TEST: PASS" || { echo "STRESS TEST: FAIL"; exit 1; }
