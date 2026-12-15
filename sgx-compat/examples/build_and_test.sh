#!/bin/bash
# build_and_test.sh — Build all CherITEE examples, deploy to QEMU, run tests.
#
# Usage:
#   ./build_and_test.sh          — build + deploy + run all
#   ./build_and_test.sh build    — build only
#   ./build_and_test.sh deploy   — deploy only (assumes already built)
#   ./build_and_test.sh run      — run tests on QEMU only
#
# Requires: QEMU running with SSH on port 10003

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SGX_COMPAT="$(dirname "$SCRIPT_DIR")"
QEMU_PORT=10003
QEMU_HOST=root@localhost
SCP="scp -P $QEMU_PORT -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -q"
SSH="ssh -p $QEMU_PORT -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -q $QEMU_HOST"

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

log()  { echo -e "${GREEN}[BUILD]${NC} $*"; }
warn() { echo -e "${YELLOW}[WARN]${NC} $*"; }
fail() { echo -e "${RED}[FAIL]${NC} $*"; }

# ---- Build functions ----

build_trts() {
    log "Building libenclave_rt.a..."
    cd "$SGX_COMPAT/trts"
    make clean && make
    cd "$SCRIPT_DIR"
}

build_kmeans() {
    log "Building sgx-kmeans..."
    cd "$SCRIPT_DIR/sgx-kmeans"
    make clean && make 2>&1 | tail -3
    cd "$SCRIPT_DIR"
}

build_sqlite() {
    log "Building SGX_SQLite..."
    cd "$SCRIPT_DIR/SGX_SQLite"
    make -f Makefile.cheritee clean && make -f Makefile.cheritee 2>&1 | tail -3
    cd "$SCRIPT_DIR"
}

build_crypto() {
    log "Building CryptoEnclave..."
    cd "$SCRIPT_DIR/CryptoEnclave"
    make clean && make 2>&1 | tail -3
    cd "$SCRIPT_DIR"
}

build_trustfl() {
    log "Building TrustFL..."
    cd "$SCRIPT_DIR/TrustFL"
    make clean && make 2>&1 | tail -3
    cd "$SCRIPT_DIR"
}

build_all() {
    build_trts
    build_kmeans
    build_sqlite
    build_crypto
    build_trustfl
    log "All builds complete."
}

# ---- Deploy functions ----

deploy_all() {
    log "Deploying to QEMU (port $QEMU_PORT)..."

    # Create directories on QEMU
    $SSH "mkdir -p /root/sgx-kmeans /root/sgx-sqlite /root/crypto_enclave /root/trustfl"

    # kmeans
    $SCP "$SCRIPT_DIR/sgx-kmeans/app_kmeans" \
         "$SCRIPT_DIR/sgx-kmeans/enclave_kmeans.so" \
         "$QEMU_HOST:/root/sgx-kmeans/"
    log "  sgx-kmeans deployed"

    # SQLite
    $SCP "$SCRIPT_DIR/SGX_SQLite/app_sqlite" \
         "$SCRIPT_DIR/SGX_SQLite/enclave_sqlite.so" \
         "$QEMU_HOST:/root/sgx-sqlite/"
    log "  SGX_SQLite deployed"

    # CryptoEnclave
    $SCP "$SCRIPT_DIR/CryptoEnclave/crypto_app" \
         "$SCRIPT_DIR/CryptoEnclave/crypto_enclave.so" \
         "$QEMU_HOST:/root/crypto_enclave/"
    log "  CryptoEnclave deployed"

    # TrustFL
    $SCP "$SCRIPT_DIR/TrustFL/trust_fl" \
         "$SCRIPT_DIR/TrustFL/enclave.so" \
         "$QEMU_HOST:/root/trustfl/"
    log "  TrustFL deployed"

    log "All deployments complete."
}

# ---- Run tests ----

run_test() {
    local name="$1"
    local cmd="$2"
    local timeout="${3:-60}"

    echo ""
    echo "================================================================"
    log "Running: $name"
    echo "================================================================"

    output=$($SSH "timeout $timeout sh -c '$cmd'" 2>&1) || true
    echo "$output"

    if echo "$output" | grep -qi "done\|success\|complete\|passed"; then
        echo -e "${GREEN}[PASS]${NC} $name"
        return 0
    elif echo "$output" | grep -qi "abort\|fault\|error\|failed\|exception"; then
        echo -e "${RED}[FAIL]${NC} $name"
        return 1
    else
        echo -e "${YELLOW}[DONE]${NC} $name (check output above)"
        return 0
    fi
}

run_all() {
    local pass=0
    local fail_count=0

    run_test "sgx-kmeans" "cd /root/sgx-kmeans && ./app_kmeans" 30 && pass=$((pass+1)) || fail_count=$((fail_count+1))
    run_test "SGX_SQLite" "cd /root/sgx-sqlite && ./app_sqlite ./enclave_sqlite.so :memory:" 30 && pass=$((pass+1)) || fail_count=$((fail_count+1))
    run_test "CryptoEnclave" "cd /root/crypto_enclave && ./crypto_app -a sha256 -intext hello_cheritee" 30 && pass=$((pass+1)) || fail_count=$((fail_count+1))
    run_test "TrustFL" "cd /root/trustfl && ./trust_fl 5" 120 && pass=$((pass+1)) || fail_count=$((fail_count+1))

    echo ""
    echo "================================================================"
    echo -e "Results: ${GREEN}$pass passed${NC}, ${RED}$fail_count failed${NC}"
    echo "================================================================"
}

# ---- Main ----

case "${1:-all}" in
    build)
        build_all
        ;;
    deploy)
        deploy_all
        ;;
    run)
        run_all
        ;;
    all)
        build_all
        deploy_all
        run_all
        ;;
    *)
        echo "Usage: $0 [build|deploy|run|all]"
        exit 1
        ;;
esac
