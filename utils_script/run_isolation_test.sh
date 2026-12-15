#!/bin/bash
# Isolation negative tests (E4, isolation negative tests part): sgx-compat/examples/isolation_test. Two
# enclaves A and B; every access below must be denied by the Hue-Addressed
# Memory: host reads A through its own mapping; host uses a hue capability A
# leaked to it; A reads B's memory through a host pointer; host uses the leaked
# capability after A is destroyed. A's secret must stay intact and B must keep
# working. Denials surface as SIGBUS in the host (caught) or ENCLAVE_LOST.
#
#   ./run_isolation_test.sh [user@host] [-p port]     (~2 human-min, ~2 compute-min)
#
# Pass criterion: "=== ALL PASS ===" and exit 0. The guest console additionally
# shows one "TEE CAM: DENIED (...)" line per denied access.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/isolation_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/isolation_test'
gscp_to "$E/isolation_app" "$E/isolation_enclave.so" /root/isolation_test/
gssh 'cd /root/isolation_test && timeout 600 ./isolation_app ./isolation_enclave.so; echo "app exit=$?"' | tee "$RESULTS_DIR/isolation_test.log"
grep -q "=== ALL PASS ===" "$RESULTS_DIR/isolation_test.log" && echo "ISOLATION TEST: PASS" || { echo "ISOLATION TEST: FAIL"; exit 1; }
