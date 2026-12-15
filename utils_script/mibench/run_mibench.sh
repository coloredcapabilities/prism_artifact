#!/bin/bash
# Run the MiBench suite (Toooba Tests/benchmarks, bare-metal) on the Bluesim
# builds of the three cores of Table II and report cycle overhead factors:
#   CHERI-Toooba baseline, PICASSO, PRISM.
# Bluesim is a cycle-accurate simulation of the RTL, so cycle ratios are
# meaningful (unlike QEMU); absolute times are not comparable to the FPGA.
#
#   ./run_mibench.sh                 # all three cores, then compare
#   ./run_mibench.sh prism           # one core only (baseline|picasso|prism)
#
# Environment: TOOOBA_ROOT (default $HOME/cheri/Toooba), SIM_BASELINE,
# SIM_PICASSO, SIM_PRISM (defaults: exe_HW_sim_{baseline,picasso,prism} in the
# bluesim build dir). 15 benchmarks x 3 cores; 2-4 h total in Bluesim.
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
LOG_DIR="${LOG_DIR:-${SCRIPT_DIR}/bench_log}"
TOOOBA_ROOT="${TOOOBA_ROOT:-$HOME/cheri/Toooba}"
BUILD_DIR="${TOOOBA_ROOT}/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim"
SIM_BASELINE="${SIM_BASELINE:-${BUILD_DIR}/exe_HW_sim_baseline}"
SIM_PICASSO="${SIM_PICASSO:-${BUILD_DIR}/exe_HW_sim_picasso}"
SIM_PRISM="${SIM_PRISM:-${BUILD_DIR}/exe_HW_sim_prism}"
mkdir -p "$LOG_DIR"

run_one() { # run_one <name> <simulator>
    local name=$1 sim=$2
    local logs="${BUILD_DIR}/Logs_${name}" out="${LOG_DIR}/mibench_${name}.csv"
    [ -x "$sim" ] || { echo "ERROR: simulator for $name not found: $sim"; return 1; }
    echo "==== $name: $sim"
    rm -rf "$logs"; mkdir -p "$logs"
    ( cd "$BUILD_DIR" && "${TOOOBA_ROOT}/Tests/Run_benchmarks.py" "$sim" "${TOOOBA_ROOT}" "$logs" ) || true
    : > "$out"
    for logfile in "$logs"/*.bin.log; do
        [ -f "$logfile" ] || continue
        # last "instret:<n> ... <cycles>" line -> "benchmark, cycles, instrs"
        res=$(tac "$logfile" | grep -m1 "instret" | sed 's/^instret:\([[:digit:]]*\).*   \([[:digit:]]*\)$/\2, \1/' 2>/dev/null || echo "0, 0")
        echo "$(basename "$logfile" .bin.log), $res" >> "$out"
    done
    echo "results: $out"
}

WHICH=${1:-all}
case $WHICH in
    all)      run_one baseline "$SIM_BASELINE"; run_one picasso "$SIM_PICASSO"; run_one prism "$SIM_PRISM"
              python3 "${SCRIPT_DIR}/compare_mibench.py" "$LOG_DIR/mibench_baseline.csv" "$LOG_DIR/mibench_picasso.csv" "$LOG_DIR/mibench_prism.csv" | tee "$LOG_DIR/mibench_comparison.txt" ;;
    baseline) run_one baseline "$SIM_BASELINE" ;;
    picasso)  run_one picasso  "$SIM_PICASSO" ;;
    prism)    run_one prism    "$SIM_PRISM" ;;
    *) echo "usage: $0 [all|baseline|picasso|prism]"; exit 1 ;;
esac
