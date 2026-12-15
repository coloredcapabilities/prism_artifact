#!/bin/bash
# Churn test (E4, lifecycle churn part): sgx-compat/examples/churn_test on the guest tests enclave
# lifecycle churn (create/destroy patterns, otype uniqueness), attestation under
# load (500 GEN_ATT reports with fresh challenges), and stale-state safety
# (cinvoke with destroyed enclave's caps raises signal, GEN_ATT with wrong otype
# fails). verify_attestation.py checks the first 3 reports on the host.
#
#   ./run_churn_test.sh [user@host] [-p port]        (~1 compute-min)
#   BBL_ELF=path/to/bbl  the firmware ELF that runs as the HMM (default: the
#                        cheribuild output; set BBL_ELF= to skip that check)
#
# Pass criterion: "=== ALL PASS ===" (guest) and "VERIFY: ALL PASS" (host), exit 0.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/churn_test
BBL_ELF=${BBL_ELF-$CHERI_ROOT/build/bbl-baremetal-riscv64-purecap-build/bbl}
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/churn_test'
gscp_to "$E/churn_app" "$E/churn_enclave.so" /root/churn_test/
gssh 'cd /root/churn_test && rm -f measured.bin && SGX_URTS_DUMP_MEASURED=/root/churn_test/measured.bin timeout 300 ./churn_app ./churn_enclave.so 2>&1; echo "app exit=$?"' > "$RESULTS_DIR/churn_test.log"
gscp_from /root/churn_test/measured.bin "$RESULTS_DIR/churn_measured.bin"
python3 -I "$(dirname "$0")/verify_attestation.py" "$RESULTS_DIR/churn_test.log" "$RESULTS_DIR/churn_measured.bin" \
    ${BBL_ELF:+--bbl "$BBL_ELF"} >> "$RESULTS_DIR/churn_test.log" 2>&1
cat "$RESULTS_DIR/churn_test.log"
if grep -q "=== ALL PASS ===" "$RESULTS_DIR/churn_test.log" && grep -q "VERIFY: ALL PASS" "$RESULTS_DIR/churn_test.log"; then
    echo "CHURN TEST: PASS"
else
    echo "CHURN TEST: FAIL"; exit 1
fi
