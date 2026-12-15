#!/bin/bash
# HMM/kernel abuse test (E4, malformed HMM inputs part): sgx-compat/examples/hmm_abuse_test. Feeds
# malformed enclave descriptions straight to the /dev/tee ioctls (bad sizes and
# alignment, enclave too small for the monitor's areas, malformed or
# out-of-region __cap_relocs tables, attestation requests for otypes the
# caller does not own, double create) and expects a clean error for each,
# then checks that a normal enclave still works.
#
#   ./run_abuse_test.sh [user@host] [-p port]        (~1 compute-min)
#
# Pass criterion: "=== ALL PASS ===" and exit 0, with the guest still alive.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/hmm_abuse_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/hmm_abuse_test'
gscp_to "$E/abuse_app" "$E/abuse_enclave.so" /root/hmm_abuse_test/
gssh 'cd /root/hmm_abuse_test && timeout 300 ./abuse_app ./abuse_enclave.so; echo "app exit=$?"' | tee "$RESULTS_DIR/abuse_test.log"
grep -q "=== ALL PASS ===" "$RESULTS_DIR/abuse_test.log" && echo "ABUSE TEST: PASS" || { echo "ABUSE TEST: FAIL"; exit 1; }
