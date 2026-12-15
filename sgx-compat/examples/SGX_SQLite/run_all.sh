#!/bin/bash
RUNS=10

mapfile -t FILES < <(find ../../sqllogictest/sqllogicscripts -name "*.sql")


#echo "----- Running selected sqllogic tests ----"

for f in "${FILES[@]}"; do
    name=$(basename "$f" .sql)
    echo "${f}"
    for i in $(seq 1 $RUNS); do
        echo "[${i}/${RUNS}] ./app ${name} < ${f}"
        ./app "${name}" < "${f}" > /dev/null 2>&1
    done
done

