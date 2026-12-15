#!/bin/bash
# Prove the five lemmas of PRISM's remote-attestation protocol model with the
# Tamarin prover (Sec. VI.C "Secure Measurement and Attestation", Appendix C).
#
#   ./run_tamarin.sh [path/to/prism_attestation.spthy]     (~1 human-minute, ~1 compute-minute)
#
# Prints one line per lemma: verdict (verified / falsified), proof steps,
# Tamarin processing time and peak memory, then the all-lemma verdict summary.
# Pass criterion: all five lemmas "verified".
set -u
MODEL=${1:-$(dirname "$0")/../tamarin/prism_attestation.spthy}
[ -f "$MODEL" ] || MODEL=${TAMARIN_MODEL:-$HOME/tamarin/prism_attestation.spthy}
OUT=${RESULTS_DIR:-$PWD}/tamarin; mkdir -p "$OUT"
command -v tamarin-prover >/dev/null || { echo "tamarin-prover not found"; exit 1; }
echo "tamarin-prover $(tamarin-prover --version 2>/dev/null | head -1 | sed 's/^tamarin-prover //')  maude $(maude --version 2>/dev/null)"
printf "%-16s %-10s %6s %10s %9s\n" lemma verdict steps "time(s)" "mem(MiB)"
fail=0
for lemma in signature_check tcb_code_check encl_code_check key_secrecy freshness; do
    tamarin-prover "$MODEL" --prove=$lemma +RTS -s -RTS > "$OUT/$lemma.txt" 2>&1
    line=$(grep -E "^\s*$lemma .*: (verified|falsified)" "$OUT/$lemma.txt" | head -1)
    verdict=$(echo "$line" | grep -oE "verified|falsified"); steps=$(echo "$line" | grep -oE "[0-9]+ steps" | cut -d' ' -f1)
    t=$(grep -E "processing time" "$OUT/$lemma.txt" | grep -oE "[0-9.]+s" | head -1 | tr -d s)
    mem=$(grep -E "total memory in use" "$OUT/$lemma.txt" | awk '{print $1}')
    printf "%-16s %-10s %6s %10s %9s\n" "$lemma" "${verdict:-?}" "${steps:-?}" "${t:-?}" "${mem:-?}"
    [ "$verdict" = verified ] || fail=1
done
[ $fail = 0 ] && echo "TAMARIN: all 5 lemmas verified" || { echo "TAMARIN: FAIL"; exit 1; }
