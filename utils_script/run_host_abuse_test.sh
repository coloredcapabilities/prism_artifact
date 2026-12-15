#!/bin/bash
# Host abuse test: hostile host process attacking the TEE driver/entry mechanism.
# Covers garbage ECALL args, cross-stream/re-entrant entry, stale caps, and ioctl fuzz.
#
#   ./run_host_abuse_test.sh [user@host] [-p port]        (~2 compute-min)
#
# Pass criterion: "=== ALL PASS ===" and exit 0, with the guest still alive.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/host_abuse_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/host_abuse_test'
gscp_to "$E/host_abuse_app" "$E/host_abuse_enclave.so" /root/host_abuse_test/
gssh 'cd /root/host_abuse_test && timeout 300 ./host_abuse_app ./host_abuse_enclave.so; echo "app exit=$?"' | tee "$RESULTS_DIR/host_abuse_test.log"

# Check for pass
if grep -q "=== ALL PASS ===" "$RESULTS_DIR/host_abuse_test.log"; then
    # Verify guest is still alive
    if gssh uname -r > /dev/null 2>&1; then
        echo "guest alive : PASS"
        echo "HOST ABUSE TEST: PASS"
    else
        echo "guest alive : FAIL"
        echo "HOST ABUSE TEST: FAIL"
        exit 1
    fi
else
    echo "HOST ABUSE TEST: FAIL"
    exit 1
fi
