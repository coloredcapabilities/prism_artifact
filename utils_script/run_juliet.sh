#!/bin/bash
# In-enclave Juliet CWE-416 (use after free) run,
# Sec. VI.C "In-enclave use-after-free detection". All test cases are linked
# into ONE enclave; the host calls each bad() and good() function through the
# SGX ECALL interface and scores the outcome:
#     bad  -> SGX_ERROR_ENCLAVE_LOST  = detected (HMM caught the in-enclave fault)
#     good -> SGX_SUCCESS             = clean    (ENCLAVE_LOST would be a false positive)
#
#   ./run_juliet.sh [user@host] [-p port]        (~5 human-min, ~40 compute-min on QEMU)
#
# Pass criterion (paper): every bad case detected, no false positives, i.e. the
# final line "[OK] all bad cases detected, no false positives".
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
J=$SGX_COMPAT/examples/juliet
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/juliet'
gscp_to "$J/juliet_app" "$J/juliet_enclave.so" /root/juliet/
gssh 'cd /root/juliet && timeout 7200 script -q /tmp/juliet.log ./juliet_app ./juliet_enclave.so >/dev/null 2>&1; echo EXIT=$?'
gscp_from /tmp/juliet.log "$RESULTS_DIR/juliet.log"
tr -d '\r' < "$RESULTS_DIR/juliet.log" | sed -n '/=== In-enclave Juliet detection matrix ===/,$p'
