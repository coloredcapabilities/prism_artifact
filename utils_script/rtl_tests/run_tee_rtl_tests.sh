#!/bin/bash
# Run the bare-metal TEE hardware tests (rtl_tests/*.elf) on a Bluesim core and
# print one PASS/FAIL line per test. Each test runs in M-mode, programs the HAM
# through the HMM CSRs, builds hue-sealed capabilities, enters with cinvoke and
# leaves with texit; the result is written to the `tohost` word (1 = PASS,
# other odd values = failure code documented in the test's source header).
#
#   ./run_tee_rtl_tests.sh [elf_dir] [test ...]
#       SIM         simulator binary (default: $SIM_PRISM, the PRISM core)
#       TOOOBA_ROOT Toooba tree with Tests/elf_to_hex (default: $HOME/cheri/Toooba)
#       e.g. SIM=$SIM_PICASSO ./run_tee_rtl_tests.sh   # negative control: core without the HAM
#
# 29 tests x 10-60 s each in Bluesim.
set -u
SIM=${SIM:-${SIM_PRISM:-}}
TOOOBA_ROOT=${TOOOBA_ROOT:-$HOME/cheri/Toooba}
BUILD_DIR=${BUILD_DIR:-$TOOOBA_ROOT/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim}
ELF_TO_HEX=${ELF_TO_HEX:-$TOOOBA_ROOT/Tests/elf_to_hex/elf_to_hex}
ELF_DIR=${1:-$(dirname "$0")/../../rtl_tests}; shift || true
LOG_DIR=${LOG_DIR:-$PWD/tee_rtl_logs}; mkdir -p "$LOG_DIR"
[ -x "$SIM" ] || { echo "no simulator: SIM=$SIM"; exit 1; }
[ -x "$ELF_TO_HEX" ] || { echo "no elf_to_hex at $ELF_TO_HEX"; exit 1; }
WORK=$(mktemp -d); cp "$SIM" "$WORK/exe_HW_sim"; cp "$SIM.so" "$WORK/exe_HW_sim.so" 2>/dev/null || true
tests=("$@"); [ ${#tests[@]} -eq 0 ] && tests=($(cd "$ELF_DIR" && ls tee_*.elf | sed 's/\.elf$//'))
pass=0; fail=0
printf "%-26s %-6s %s\n" test result "tohost / note"
for t in "${tests[@]}"; do
    elf="$ELF_DIR/$t.elf"; [ -f "$elf" ] || { printf "%-26s %-6s %s\n" "$t" SKIP "no elf"; continue; }
    ( cd "$WORK" && "$ELF_TO_HEX" "$elf" Mem.hex >/dev/null 2>&1 && timeout 600 ./exe_HW_sim +tohost > "$LOG_DIR/$t.log" 2>&1 ) || true
    v=$(grep -a "tohost" "$LOG_DIR/$t.log" | grep -oE "0x[0-9a-fA-F]+|[0-9]+" | tail -1)
    if [ "$t" = tee_transition_cycles ] && [ -n "$v" ] && [ $(( v & 0xff )) = 1 ]; then
        # result word: [63:32] cycles per cinvoke+texit round trip, [31:8] cycles per plain call
        trip=$(( (v >> 32) & 0xffffffff )); call=$(( (v >> 8) & 0xffffff ))
        printf "%-26s %-6s %s\n" "$t" PASS "cinvoke+texit round trip = $trip cycles/iter, plain cjalr+cret call = $call cycles/iter"
        pass=$((pass+1)); continue
    fi
    if [[ "$t" == tee_ham_active_cost* ]] && [ -n "$v" ] && [ $(( v & 0xff )) = 1 ]; then
        # result word: [63:32] cycles of the loop inside the enclave (hue active, incl. one cinvoke+texit),
        #              [31:8] cycles of the same loop as the host (no hue, incl. one cjalr+cret)
        encl=$(( (v >> 32) & 0xffffffff )); host=$(( (v >> 8) & 0xffffff ))
        if [ "$t" = tee_ham_active_cost_cc ]; then
            printf "%-26s %-6s %s\n" "$t" PASS "host loop through PICASSO-coloured cap = $encl cycles, through plain cap = $host cycles (no HAM involved)"
        else
            printf "%-26s %-6s %s\n" "$t" PASS "loop in enclave (hue active) = $encl cycles, same loop as host (no hue) = $host cycles"
        fi
        pass=$((pass+1)); continue
    fi
    case "${v:-}" in
        1|0x1|0x0000000000000001) printf "%-26s %-6s %s\n" "$t" PASS "tohost=1"; pass=$((pass+1));;
        "")                       printf "%-26s %-6s %s\n" "$t" FAIL "no tohost (timeout/hang)"; fail=$((fail+1));;
        *)                        printf "%-26s %-6s %s\n" "$t" FAIL "tohost=$v"; fail=$((fail+1));;
    esac
done
rm -rf "$WORK"
echo "SUMMARY: $pass passed, $fail failed, core=$(basename "$SIM")"
[ $fail = 0 ]
