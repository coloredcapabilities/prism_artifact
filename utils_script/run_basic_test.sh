#!/bin/bash
# Basic test ("kick the tires"): deploy the faulttest enclave to the guest and
# run it. Exercises enclave creation (HMM measurement + HAM programming),
# cinvoke/texit, a contained in-enclave CHERI fault, and the controlled-channel
# probe (OS revokes an enclave page; the HMM, not the kernel, takes the fault).
#
#   ./run_basic_test.sh [user@host] [-p port]        (~2 human-min, ~1 compute-min)
#
# Pass criterion: the last line is "=== ALL PASS ===" and the app exits 0.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/faulttest
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/faulttest'
gscp_to "$E/faulttest_app" "$E/faulttest_enclave.so" /root/faulttest/
gssh 'cd /root/faulttest && ./faulttest_app ./faulttest_enclave.so; echo "app exit=$?"' | tee "$RESULTS_DIR/basic_test.log"
grep -q "=== ALL PASS ===" "$RESULTS_DIR/basic_test.log" && echo "BASIC TEST: PASS" || { echo "BASIC TEST: FAIL"; exit 1; }
