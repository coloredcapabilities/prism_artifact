#!/bin/bash
# Convert the sqllogictest cases used in the paper into one-statement-per-line
# .sql scripts for sqllite_app (the SGX_SQLite host reads stdin line by line).
#
#   ./extract_sqllogic.sh [corpus_dir]
#       corpus_dir: a checkout of the sqllogictest test/ directory
#                   (default: $CHERI_ROOT/sqllogictest; if missing, the seven
#                    .test files used are fetched from the public mirror
#                    github.com/gregrahn/sqllogictest with curl)
# Writes $CHERI_ROOT/sqllogicscripts/{select1,select2,select3,ib_1_0,ib_10_0,ib_100_0,ib_1000_0}.sql
set -eu
. "$(dirname "$0")/env.sh"
CORPUS=${1:-$CHERI_ROOT/sqllogictest}
OUT=${SQL_DIR:-$CHERI_ROOT/sqllogicscripts}
if [ ! -d "$CORPUS" ]; then
    RAW=https://raw.githubusercontent.com/gregrahn/sqllogictest/master/test
    for f in select1.test select2.test select3.test index/between/1/slt_good_0.test \
             index/between/10/slt_good_0.test index/between/100/slt_good_0.test index/between/1000/slt_good_0.test; do
        mkdir -p "$CORPUS/$(dirname "$f")"
        curl -fsSL -o "$CORPUS/$f" "$RAW/$f" || { echo "fetch of $RAW/$f failed"; rm -rf "$CORPUS"; exit 1; }
    done
    echo "fetched 7 sqllogictest files into $CORPUS"
fi
mkdir -p "$OUT"
X=$SGX_COMPAT/examples/SGX_SQLite/extract.py
for t in select1 select2 select3; do python3 -I "$X" "$CORPUS/$t.test" --outdir "$OUT" | tail -1; done
for n in 1 10 100 1000; do
    python3 -I "$X" "$CORPUS/index/between/$n/slt_good_0.test" --outdir "$OUT/tmp_$n" >/dev/null
    mv "$OUT/tmp_$n/slt_good_0.sql" "$OUT/ib_${n}_0.sql"; rmdir "$OUT/tmp_$n"
    echo "Wrote $(wc -l < "$OUT/ib_${n}_0.sql") statements -> $OUT/ib_${n}_0.sql"
done
