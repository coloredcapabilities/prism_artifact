#!/bin/bash

INPUT_DIR="sqllogictest"
OUTPUT_DIR="sqllogicscripts"

find "$INPUT_DIR" -name "*.test" | while read -r f; do
    # Get path relative to input dir, e.g. evidence/in1.test
    relative="${f#$INPUT_DIR/}"
    # Build output path, swapping .test for .sql
    out="$OUTPUT_DIR/${relative%.test}.sql"
    # Create output subdirectory if needed
    mkdir -p "$(dirname $out)"
    python3 extract.py "$f" --outdir "$(dirname $out)"
done
