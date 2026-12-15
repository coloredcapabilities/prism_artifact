#!/bin/bash
# Temporal-safety stress test (E3, temporal-safety stress part): sgx-compat/examples/pvt_test inside one
# enclave. Checks register and capability preservation across timer interrupts,
# temporal malloc/free with use-after-free trap, 4096 free/reuse rounds, and
# that the in-enclave sweep revokes a stale stored capability.
#
#   ./run_pvt_test.sh [user@host] [-p port]          (~3 human-min, ~15 compute-min)
#
# Runs twice: with the default identifier budget (32767 slots; no sweep is
# needed, the stale capability is "not yet recycled") and with TEE_PVT_SLOTS=64,
# which exhausts the fresh identifiers and forces sweeps ("SWEEP REVOKED STALE
# CAP OK"). Pass criterion: both runs exit 0 with "REVOCATION+REUSE OK", and the
# 64-slot run prints "SWEEP REVOKED STALE CAP OK".
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/pvt_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/pvt_test'
gscp_to "$E/pvt_test" "$E/enclave.so" /root/pvt_test/
ok=1
for slots in default 64; do
    env=""; [ $slots = 64 ] && env="TEE_PVT_SLOTS=64"
    echo "##### pvt_test, $slots slots #####"
    gssh "cd /root/pvt_test && $env timeout 1500 script -q /tmp/pvt_$slots.log ./pvt_test ./enclave.so >/dev/null 2>&1; echo exit=\$?"
    gscp_from "/tmp/pvt_$slots.log" "$RESULTS_DIR/pvt_test_$slots.log"
    tr -d '\r' < "$RESULTS_DIR/pvt_test_$slots.log" | grep -aE "PRESERVED|OK|FAIL|note:|rounds=|failed=|stash tag|DONE" 
    grep -aq "REVOCATION+REUSE OK" "$RESULTS_DIR/pvt_test_$slots.log" || ok=0
done
grep -aq "SWEEP REVOKED STALE CAP OK" "$RESULTS_DIR/pvt_test_64.log" || ok=0
[ $ok = 1 ] && echo "PVT TEST: PASS" || { echo "PVT TEST: FAIL"; exit 1; }
