#!/bin/bash
# Lifecycle test: exercises kernel driver cleanup paths when processes die
# or misuse the /dev/tee fd. Tests child process termination mid-ECALL,
# termination during OCALL, fork with live enclave, fd misuse, and
# destroy-from-OCALL scenarios.
#
#   ./run_lifecycle_test.sh [user@host] [-p port]        (~1 compute-min)
#
# Pass criterion: "=== ALL PASS ===" and exit 0, with the guest still alive.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/lifecycle_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/lifecycle_test'
gscp_to "$E/lifecycle_app" "$E/lifecycle_enclave.so" /root/lifecycle_test/
gssh 'cd /root/lifecycle_test && timeout 300 ./lifecycle_app ./lifecycle_enclave.so; echo "app exit=$?"' | tee "$RESULTS_DIR/lifecycle_test.log"

# Check if the guest is still alive (kernel didn't panic)
if gssh uname -r > /dev/null 2>&1; then
    echo "guest alive : PASS"
    GUEST_OK=1
else
    echo "guest alive : FAIL"
    GUEST_OK=0
fi

# Check test results
if grep -q "=== ALL PASS ===" "$RESULTS_DIR/lifecycle_test.log" && [ "$GUEST_OK" = "1" ]; then
    echo "LIFECYCLE TEST: PASS"
    exit 0
else
    echo "LIFECYCLE TEST: FAIL"
    exit 1
fi
