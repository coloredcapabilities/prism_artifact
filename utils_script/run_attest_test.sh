#!/bin/bash
# Remote attestation end to end (E5, attestation end-to-end part): sgx-compat/examples/attest_test on the
# guest requests signed reports from the HMM through /dev/tee with random
# challenges; verify_attestation.py checks them on the host: the measurement
# is recomputed from the bytes the URTS dumps (SGX_URTS_DUMP_MEASURED), the
# Ed25519 signature is verified under the HMM public key, tampered reports
# fail, and the HMM measurement is recomputed from the firmware ELF.
#
#   ./run_attest_test.sh [user@host] [-p port]        (~1 compute-min)
#   BBL_ELF=path/to/bbl  the firmware ELF that runs as the HMM (default: the
#                        cheribuild output; set BBL_ELF= to skip that check)
#
# Pass criterion: "=== ALL PASS ===" (guest) and "VERIFY: ALL PASS" (host), exit 0.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/attest_test
BBL_ELF=${BBL_ELF-$CHERI_ROOT/build/bbl-baremetal-riscv64-purecap-build/bbl}
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/attest_test'
gscp_to "$E/attest_app" "$E/attest_enclave.so" /root/attest_test/
gssh 'cd /root/attest_test && rm -f measured.bin && SGX_URTS_DUMP_MEASURED=/root/attest_test/measured.bin timeout 120 ./attest_app ./attest_enclave.so 2>&1; echo "app exit=$?"' > "$RESULTS_DIR/attest_test.log"
gscp_from /root/attest_test/measured.bin "$RESULTS_DIR/attest_measured.bin"
python3 -I "$(dirname "$0")/verify_attestation.py" "$RESULTS_DIR/attest_test.log" "$RESULTS_DIR/attest_measured.bin" \
    ${BBL_ELF:+--bbl "$BBL_ELF"} >> "$RESULTS_DIR/attest_test.log" 2>&1
cat "$RESULTS_DIR/attest_test.log"
if grep -q "=== ALL PASS ===" "$RESULTS_DIR/attest_test.log" && grep -q "VERIFY: ALL PASS" "$RESULTS_DIR/attest_test.log"; then
    echo "ATTEST TEST: PASS"
else
    echo "ATTEST TEST: FAIL"; exit 1
fi
