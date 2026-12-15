#!/bin/bash
# FPGA only. Tabulate processor-clock critical path, Fmax estimate and area for
# routed Vivado implementation runs of the GFE SoC (CHERI-Toooba baseline,
# PICASSO, PRISM). Reads the reports Vivado writes during implementation; no
# Vivado invocation. Produces the rows of dataset/fpga_timing/critical_path.csv.
#
#   cd <GFE>/vivado && ./collect_critical_path.sh <project_dir>...
set -u
CLK=${CLK:-mmcm_clkout1}; PERIOD=${PERIOD:-40}
[ $# -ge 1 ] || { echo "usage: $0 project_dir..."; exit 1; }
printf "%-42s %-7s %-9s %8s %10s %9s %10s %10s\n" project run routed "WNS(ns)" "crit(ns)" "Fmax(MHz)" "LUT-logic" "registers"
for proj in "$@"; do proj=${proj%/}
  for rundir in "$proj"/*.runs/impl_*; do [ -d "$rundir" ] || continue
    run=$(basename "$rundir"); ts=$(ls "$rundir"/*timing_summary_routed.rpt 2>/dev/null | head -1)
    ut=$(ls "$rundir"/*utilization_placed.rpt 2>/dev/null | head -1); rs=$(ls "$rundir"/*route_status.rpt 2>/dev/null | head -1)
    routed="?"; [ -n "$rs" ] && { grep -qE "Nets with routing errors[^0-9]*[1-9]" "$rs" && routed=INCOMPLETE || routed=yes; }
    wns="-"; crit="-"; fmax="-"
    if [ -n "$ts" ]; then
      wns=$(awk -v c="$CLK" '/Intra Clock Table/{f=1} /Inter Clock Table/{f=0} f && $1==c {print $2; exit}' "$ts")
      [ -n "$wns" ] && { crit=$(awk -v p=$PERIOD -v w=$wns 'BEGIN{printf "%.3f",p-w}'); fmax=$(awk -v p=$PERIOD -v w=$wns 'BEGIN{printf "%.2f",1000/(p-w)}'); } || wns="-"
    else routed=no-report; fi
    luts="-"; regs="-"
    [ -n "$ut" ] && { luts=$(grep -m1 -E "^\| +LUT as Logic" "$ut" | awk -F'|' '{gsub(/ /,"",$3); print $3}'); regs=$(grep -m1 -E "^\| +CLB Registers" "$ut" | awk -F'|' '{gsub(/ /,"",$3); print $3}'); }
    printf "%-42s %-7s %-9s %8s %10s %9s %10s %10s\n" "${proj:0:42}" "$run" "$routed" "$wns" "$crit" "$fmax" "$luts" "$regs"
  done
done
echo; echo "crit = $PERIOD ns - WNS of $CLK; Fmax_est = 1000/crit. Only routed=yes rows carry valid timing."
