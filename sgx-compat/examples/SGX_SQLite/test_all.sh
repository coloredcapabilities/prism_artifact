#!/bin/sh
echo "----- Running selected sqllogic tests ----"
find ./sqllogicscripts -name "*.sql" | while read -r f; do
    subpath="${f#./sqllogicscripts/}"
    debugfile="./debug/debug_$(echo "$subpath" | tr '/' '_').txt"
    echo "Running: $f"
    LD_LIBRARY_PATH=. ./sqlite_app "$(basename "$f" .sql)" < "$f" > "$debugfile" 2>&1
    if grep -q "successfully returned" "$debugfile"; then
        echo "${subpath}  SUCCESS" >> status.txt
    else
        echo "${subpath}  FAIL" >> status.txt
    fi
done
