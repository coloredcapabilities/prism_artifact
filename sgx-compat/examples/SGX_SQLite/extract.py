#!/usr/bin/env python3
import argparse
from pathlib import Path

def extract_sql(test_file):
    statements = []
    with open(test_file) as f:
        lines = f.readlines()

    i = 0
    while i < len(lines):
        line = lines[i].strip()

        if line.startswith('statement') or line.startswith('query'):
            i += 1
            sql_parts = []
            while i < len(lines) and lines[i].strip() not in ('', '----'):
                sql_parts.append(lines[i].strip())
                i += 1
            if sql_parts:
                # Join multi-line SQL into one line and ensure it ends with ;
                sql = ' '.join(sql_parts)
                if not sql.endswith(';'):
                    sql += ';'
                statements.append(sql)
        i += 1

    return statements

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Extract SQL from sqllogictest .test files")
    parser.add_argument("tests", help=".test file or directory of .test files")
    parser.add_argument("--outdir", default="sql_out", help="Output directory (default: sql_out)")
    args = parser.parse_args()

    target = Path(args.tests)
    files = sorted(target.glob("**/*.test")) if target.is_dir() else [target]

    out_dir = Path(args.outdir)
    out_dir.mkdir(parents=True, exist_ok=True)

    for f in files:
        statements = extract_sql(f)
        if not statements:
            continue
        out_file = out_dir / (f.stem + ".sql")
        with open(out_file, "w") as out:
            out.write("\n".join(statements) + "\n")
        print(f"Wrote {len(statements)} statements -> {out_file}")
