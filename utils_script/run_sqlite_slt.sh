#!/bin/bash
# SGX_SQLite on the sqllogictest subset used in the paper (select1-3 and
# index_between 1/10/100/1000), with the trusted runtime's live-allocation
# counters. Reproduces the "Upper bound on live allocations" numbers
# (dataset/sqlite_pvt/) and shows every statement completing inside the enclave.
#
#   ./extract_sqllogic.sh                      # once: .test -> .sql (needs the corpus)
#   ./run_sqlite_slt.sh [user@host] [-p port] [test ...]
#        default tests: select1 select2 select3 ib_1_0 ib_10_0 ib_100_0 ib_1000_0
#        (~10 human-min; ~1 h compute on QEMU for all seven, select1 alone ~2 min)
#
# Output: one table row per test with pass/fail, statements executed, peak
# live tracked objects, total allocations, sweeps and swept capabilities.
set -u
. "$(dirname "$0")/env.sh"; parse_target_args "$@"
SQL=${SQL_DIR:-$CHERI_ROOT/sqllogicscripts}
EX=$SGX_COMPAT/examples/SGX_SQLite
TESTS=(); for a in "$@"; do case "$a" in select*|ib_*) TESTS+=("$a");; esac; done
[ ${#TESTS[@]} -eq 0 ] && TESTS=(select1 select2 select3 ib_1_0 ib_10_0 ib_100_0 ib_1000_0)
[ -d "$SQL" ] || { echo "no $SQL: run ./extract_sqllogic.sh first"; exit 1; }
wait_for_guest 60 || exit 1
gssh 'mkdir -p /root/sqlite/slt'
gscp_to "$EX/sqllite_app" "$EX/sqllite_enclave.so" /root/sqlite/
for t in "${TESTS[@]}"; do gscp_to "$SQL/$t.sql" /root/sqlite/slt/; done
OUT=$RESULTS_DIR/sqlite_slt_summary.txt
printf "%-10s %-6s %-10s %-9s %-11s %-6s %-10s %-8s\n" test status statements peak_live total_alloc sweeps swept_caps exec_s | tee "$OUT"
i=0
for t in "${TESTS[@]}"; do
    gssh "cd /root/sqlite && rm -f $t $t-journal && timeout 5400 script -q /tmp/slt_$t.log sh -c './sqllite_app $t < slt/$t.sql' >/dev/null 2>&1" || true
    if ! gscp_from "/tmp/slt_$t.log" "$RESULTS_DIR/slt_$t.log" 2>/dev/null; then
        printf "%-10s %-6s guest unreachable\n" "$t" "FAIL" | tee -a "$OUT"
        if ! gssh true 2>/dev/null; then
            rest=("${TESTS[@]:$i}")
            echo
            echo "The guest's sshd stopped answering during $t. This is the known otype"
            echo "exhaustion of long-lived processes (README, 'One command for all QEMU"
            echo "experiments'): check the guest console for 'TEE CAM: DENIED (confinement)'."
            echo "Reboot the guest (pkill -f \"[q]emu-system-riscv64cheri\"; ./utils_script/start_qemu.sh)"
            echo "and resume with:  $0 ${rest[*]}"
            exit 2
        fi
        i=$((i+1)); continue
    fi
    i=$((i+1))
    tr -d '\r' < "$RESULTS_DIR/slt_$t.log" > "$RESULTS_DIR/slt_$t.clean"
    st=$(( $(grep -ao '> ' "$RESULTS_DIR/slt_$t.clean" | wc -l) - 1 ))
    rep=$(grep -ao '\[pvt\] REPORT[^>]*' "$RESULTS_DIR/slt_$t.clean" | tail -1)
    g() { echo "$rep" | grep -o "$1=[0-9]*" | cut -d= -f2; }
    ok=$(grep -aq 'successfully returned' "$RESULTS_DIR/slt_$t.clean" && echo PASS || echo FAIL)
    ex=$(grep -a "^$t, " "$RESULTS_DIR/slt_$t.clean" | tail -1 | awk -F', ' '{print $3}')
    printf "%-10s %-6s %-10s %-9s %-11s %-6s %-10s %-8s\n" "$t" "$ok" "$st" "$(g peak_live)" "$(g total_alloc)" "$(g sweeps)" "$(g swept_caps)" "${ex:-?}" | tee -a "$OUT"
done
echo; echo "compare with dataset/sqlite_pvt/slt_summary.txt (peak_live/total_alloc/sweeps are deterministic; exec_s depends on the host)"
