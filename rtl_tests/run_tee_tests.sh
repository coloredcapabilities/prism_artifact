#!/bin/bash
# Run TEE hardware tests on Bluesim
# Usage: ./run_tee_tests.sh [test_name]
#   If test_name given, runs only that test. Otherwise runs all.
#
# Must be run from the Bluesim build directory:
#   cd ~/cheri/colored-toooba/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim

set -e

BLUESIM_DIR="$HOME/cheri/colored-toooba/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim"
ELF_TO_HEX="$HOME/cheri/colored-toooba/Tests/elf_to_hex/elf_to_hex"
TEST_DIR="$HOME/cheri/colored-sw-test"

# Test list: elf_name output_log
declare -A TESTS=(
    [cinvoke_texit]="tee_cinvoke_texit.elf"
    [csr_readback]="tee_csr_readback.elf"
    [rapid_reentry]="tee_rapid.elf"
    [back_to_back]="tee_b2b.elf"
    [compute]="tee_compute.elf"
    [color_switch]="tee_color_switch.elf"
    [pressure]="tee_pressure.elf"
    [ld_after]="tee_ld_after.elf"
    [max_cam]="tee_max_cam.elf"
    [branch]="tee_branch.elf"
    [multi_enclave]="tee_multi_enclave.elf"
    [cjalr_link]="tee_cjalr_link.elf"
    [mmode_bypass]="tee_mmode_bypass.elf"
    [heavy_mem]="tee_heavy_mem.elf"
    [redirect_stress]="tee_redirect_stress.elf"
    [ocall_loop]="tee_ocall_loop.elf"
    [store_burst]="tee_store_burst.elf"
    [mixed_access]="tee_mixed_access.elf"
    [epoch_exhaust]="tee_epoch_exhaust.elf"
    [after_branch]="tee_after_branch.elf"
)

cd "$BLUESIM_DIR"

run_test() {
    local name=$1
    local elf=$2
    local elf_path="$TEST_DIR/$elf"
    local log="tee_${name}.log"

    if [ ! -f "$elf_path" ]; then
        echo "[$name] SKIP — $elf not found (not built?)"
        return
    fi

    echo -n "[$name] Converting ELF... "
    "$ELF_TO_HEX" "$elf_path" Mem.hex > /dev/null 2>&1

    echo -n "Running... "
    timeout 300 ./exe_HW_sim +tohost > "$log" 2>&1 || true

    # Check result: look for tohost value
    local tohost=$(grep -oP 'tohost = \K[0-9]+' "$log" | tail -1)
    if [ -z "$tohost" ]; then
        tohost=$(grep -oP 'PASS|FAIL' "$log" | tail -1)
    fi

    if echo "$log" | grep -q "tohost" 2>/dev/null; then
        : # handled below
    fi

    # Parse tohost from simulation output
    local result=$(grep "tohost" "$log" | grep -oP '0x[0-9a-fA-F]+|[0-9]+' | tail -1)
    if [ -z "$result" ]; then
        result="TIMEOUT/UNKNOWN"
    fi

    case "$result" in
        1|0x1|0x0000000000000001)
            echo "PASS"
            ;;
        *)
            echo "FAIL (tohost=$result) — see $log"
            ;;
    esac
}

if [ -n "$1" ]; then
    # Run single test
    if [ -n "${TESTS[$1]}" ]; then
        run_test "$1" "${TESTS[$1]}"
    else
        echo "Unknown test: $1"
        echo "Available: ${!TESTS[*]}"
        exit 1
    fi
else
    # Run all tests
    echo "=== TEE Hardware Tests (Bluesim) ==="
    echo ""
    for name in multi_enclave cinvoke_texit confinement ifetch_conf multi_entry napot csr_readback no_branch \
                rapid_reentry back_to_back store_conf compute color_switch boundary pressure ld_after max_cam branch \
                mmode_bypass heavy_mem redirect_stress ocall_loop store_burst mixed_access epoch_exhaust after_branch; do
        run_test "$name" "${TESTS[$name]}"
    done
    echo ""
    echo "Done. Logs in $BLUESIM_DIR/tee_*.log"
fi
