#!/bin/bash
# PVT fuzz test: sgx-compat/examples/pvt_fuzz_test. Fuzzes the enclave's
# temporal-safe heap allocator (dlmalloc non-reuse + PRISM PVT colour stamping)
# from inside the enclave with seeded random malloc/free/realloc sequences and
# deliberate use-after-free probes that must fault.
#
#   ./run_pvt_fuzz_test.sh [user@host] [-p port]        (~1 compute-min)
#
# Pass criterion: "=== ALL PASS ===" and exit 0.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
E=$SGX_COMPAT/examples/pvt_fuzz_test
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/pvt_fuzz_test'
gscp_to "$E/pvt_fuzz_app" "$E/pvt_fuzz_enclave.so" /root/pvt_fuzz_test/
gssh 'cd /root/pvt_fuzz_test && timeout 600 ./pvt_fuzz_app; echo "app exit=$?"' | tee "$RESULTS_DIR/pvt_fuzz_test.log"
grep -q "=== ALL PASS ===" "$RESULTS_DIR/pvt_fuzz_test.log" && echo "PVT FUZZ TEST: PASS" || { echo "PVT FUZZ TEST: FAIL"; exit 1; }
