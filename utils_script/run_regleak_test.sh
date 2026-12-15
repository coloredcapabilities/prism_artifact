#!/bin/bash
# Register-leak test: does anything but a0 (and a1 = mcause on a fault) reach
# the host through the register file on any enclave exit path? The enclave
# fills every integer register with canaries (plus a tagged capability) before
# a normal return, an OCALL, abort(), a timer interrupt and a CHERI fault; the
# host dumps the register file at the return sentry before restoring anything.
#
#   ./run_regleak_test.sh [user@host] [-p port]        (~1 compute-min)
#
# Pass criterion: "=== ALL PASS ===" and exit 0.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/regleak_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/regleak_test'
gscp_to "$E/regleak_app" "$E/regleak_enclave.so" /root/regleak_test/
gssh 'cd /root/regleak_test && timeout 600 ./regleak_app ./regleak_enclave.so; echo "app exit=$?"' | tee "$RESULTS_DIR/regleak_test.log"

if grep -q "=== ALL PASS ===" "$RESULTS_DIR/regleak_test.log"; then
    echo "REGLEAK TEST: PASS"
else
    echo "REGLEAK TEST: FAIL"
    exit 1
fi
