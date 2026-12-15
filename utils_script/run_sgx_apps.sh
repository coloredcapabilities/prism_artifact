#!/bin/bash
# Run the three SGX applications of the paper (Sec. VI.A, "SGX Applications")
# inside PRISM enclaves on the guest and print each one's end-to-end timing
# line and its temporal-allocation report.
#
#   ./run_sgx_apps.sh [user@host] [-p port] [crypto|kmeans|sqlite|all]
#                                                  (~5 human-min, ~15 compute-min on QEMU)
#
# Each app prints "<name>, <create_s>, <exec_s>, <destroy_s>" (same format as
# the FPGA numbers in dataset/sgx_apps/) and, at the end of its main ECALL,
# "[pvt] REPORT peak_live=... total_alloc=... total_free=... sweeps=..." from
# the trusted runtime's temporal allocator.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
WHAT=all; for a in "$@"; do case "$a" in crypto|kmeans|sqlite|all) WHAT=$a;; esac; done
EX=$SGX_COMPAT/examples
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/crypto /root/kmeans /root/sqlite'

run_guest() { # run_guest <name> <dir> <cmd> <timeout_s>
    echo; echo "##### $1 #####"
    gssh "cd $2 && timeout $4 script -q /tmp/$1.log sh -c '$3' >/dev/null 2>&1; echo EXIT=\$?"
    gscp_from "/tmp/$1.log" "$RESULTS_DIR/$1.log"
    tr -d '\r' < "$RESULTS_DIR/$1.log" | grep -aE "^[a-z0-9_]+, [0-9.]+, [0-9.]+, [0-9.]+$|successfully|Error" | tail -3
    tr -d '\r' < "$RESULTS_DIR/$1.log" | grep -aoE '\[pvt\] REPORT[^>]*' | tail -1
}

if [ $WHAT = all ] || [ $WHAT = crypto ]; then
    gscp_to "$EX/CryptoEnclave/crypto_app" "$EX/CryptoEnclave/crypto_enclave.so" /root/crypto/
    run_guest crypto_sha256 /root/crypto "./crypto_app -a sha256 -intext hello_prism" 600
    run_guest crypto_aescbc /root/crypto "./crypto_app -a aes_cbc -randomkey 16 -intext hello_prism_hello_prism" 600
fi
if [ $WHAT = all ] || [ $WHAT = kmeans ]; then
    gscp_to "$EX/sgx-kmeans/kmeans_app" "$EX/sgx-kmeans/kmeans_enclave.so" "$EX/sgx-kmeans/data/input_100000.txt" /root/kmeans/
    run_guest kmeans_100k_k2 /root/kmeans "./kmeans_app input_100000.txt 2" 1800
fi
if [ $WHAT = all ] || [ $WHAT = sqlite ]; then
    gscp_to "$EX/SGX_SQLite/sqllite_app" "$EX/SGX_SQLite/sqllite_enclave.so" "$EX/SGX_SQLite/select1.sql" /root/sqlite/
    run_guest sqlite_select1 /root/sqlite "rm -f select1; ./sqllite_app select1 < select1.sql" 1800
fi
echo; echo "logs in $RESULTS_DIR/"
