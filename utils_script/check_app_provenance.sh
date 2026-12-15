#!/bin/bash
# Verify (or regenerate) the provenance of the three vendored SGX applications
# behind claim C1: each sgx-compat/examples/<app> tree must equal the pinned
# upstream commit plus patches/apps/<app>.patch, and the SQLite amalgamation
# must be the unmodified CTSRD-CHERI/sqlite one. Prints a per-category table of
# changed lines (enclave code / OS-interface shim / host / build harness, and how many of the enclave
# lines are measurement instrumentation) that the README reproduces.
#
#   ./utils_script/check_app_provenance.sh            # verify, needs network for the clones
#   ./utils_script/check_app_provenance.sh --regen    # rewrite patches/apps/*.patch from the vendored trees
#
# Exit 0 = every tree matches upstream + patch and the SQLite hashes match.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# Repository layout ($ROOT/sgx-compat, $ROOT/patches) by default. The Docker
# images install the two trees in different places, so fall back to $SGX_COMPAT
# (set by the Dockerfiles) and to the patches directory next to $HOME.
EX="$ROOT/sgx-compat/examples"
[ -d "$EX" ] || EX="${SGX_COMPAT:-$ROOT/sgx-compat}/examples"
PATCHES="$ROOT/patches/apps"
[ -d "$PATCHES" ] || PATCHES="$HOME/patches/apps"
for d in "$EX" "$PATCHES"; do
    [ -d "$d" ] || { echo "not found: $d (run this from a checkout of the repository)"; exit 2; }
done
REGEN=0; [ "${1:-}" = "--regen" ] && REGEN=1

# app | upstream repository | pinned commit (default branch head, Aug-Sep 2018)
APPS="CryptoEnclave|https://github.com/hmofrad/CryptoEnclave.git|5c606157464bba7a5b408edb5b772161db6dd0ad
sgx-kmeans|https://github.com/dsc-sgx/sgx-kmeans.git|8ab60358be126c0e8ae9ef2bc73bb30d7f13acc6
SGX_SQLite|https://github.com/yerzhan7/SGX_SQLite.git|c470f0a6afcbb2461a94faa6045df47450c3354b"

# Not part of the patch and not compared: build outputs, generated proxies,
# logs, test data, upstream sample keys/tokens, and the SQLite amalgamation
# (checked by hash below: it is CTSRD-CHERI/sqlite's, not upstream's 3.19.3).
EXCL=(-x Generated -x '*.so' -x '*_app' -x '*.o' -x '*.token' -x '*.pem' -x '*.log'
      -x '*.csv' -x '*.sql' -x data -x gutenberg -x .gitignore -x __pycache__ -x README.md -x LICENSE
      -x sqlite3.c -x sqlite3.h -x '*.db' -x select1)

# CTSRD-CHERI/sqlite @ db0b6b9bfc684dac2b5f1e9208e8c777b5979814 (SQLite 3.22.0 with the
# CHERI alignment/bounds patches), amalgamation as produced by `cheribuild.py sqlite-riscv64-purecap`.
SQLITE_C_MD5=995d3bad4ea722f05a459d8b6c57598e
SQLITE_H_MD5=e500aa5187e4ae157ef09b9787258bc0

TMP=$(mktemp -d /tmp/prism-app-provenance.XXXXXX); trap 'rm -rf "$TMP"' EXIT
rc=0

fetch() { # fetch <url> <sha> <dir>
    git init -q "$3" && git -C "$3" remote add origin "$1" &&
    git -C "$3" fetch -q --depth 1 origin "$2" && git -C "$3" checkout -q FETCH_HEAD &&
    rm -rf "$3/.git"
}

echo "$APPS" | while IFS='|' read -r app url sha; do
    work="$TMP/$app"; mkdir -p "$work"
    if ! fetch "$url" "$sha" "$work/a"; then echo "$app: FETCH FAILED ($url @ $sha)"; exit 2; fi
    if [ $REGEN = 1 ]; then
        mkdir -p "$PATCHES"
        rm -rf "$work/b" && cp -r "$EX/$app" "$work/b"
        (cd "$work" && diff -ruN "${EXCL[@]}" a b > "$PATCHES/$app.patch"; [ $? -le 1 ]) || { echo "$app: diff failed"; exit 2; }
        echo "$app: wrote patches/apps/$app.patch ($(grep -c '^[-+][^-+]' "$PATCHES/$app.patch") changed lines)"
    else
        (cd "$work/a" && patch -p1 -s -N < "$PATCHES/$app.patch") || { echo "$app: PATCH DOES NOT APPLY"; exit 1; }
        if (cd "$work" && diff -r "${EXCL[@]}" a "$EX/$app" > "$work/residual.diff"); then
            echo "$app: OK  (upstream $sha + patches/apps/$app.patch == sgx-compat/examples/$app)"
        else
            echo "$app: MISMATCH, residual diff:"; head -20 "$work/residual.diff"; exit 1
        fi
    fi
done || rc=$?

# SQLite amalgamation provenance (not an upstream SGX_SQLite file).
c=$(md5sum "$EX/SGX_SQLite/Enclave/sqlite3.c" | cut -c1-32)
h=$(md5sum "$EX/SGX_SQLite/Enclave/sqlite3.h" | cut -c1-32)
if [ "$c" = "$SQLITE_C_MD5" ] && [ "$h" = "$SQLITE_H_MD5" ]; then
    echo "SGX_SQLite/Enclave/sqlite3.{c,h}: OK  (CTSRD-CHERI/sqlite db0b6b9 amalgamation, SQLite 3.22.0, unmodified)"
else
    echo "SGX_SQLite/Enclave/sqlite3.{c,h}: MISMATCH (md5 $c / $h)"; rc=1
fi

# Changed-line table from the patches (what the README quotes).
python3 - "$PATCHES" <<'PY'
import re, sys, pathlib
pd = pathlib.Path(sys.argv[1])
instr = re.compile(r'tee_pvt_report|__pvt_debug|enclave_pvt\.h|Measurement plumbing|measurement: peak live|clock\(\)|CLOCKS_PER_SEC|sgx_timing|_time\b|begin = clock|end = clock')
def cat(f):
    # shim = files that only describe the OS interface to the enclave (SGX_SQLite's
    # hand-copied glibc typedefs and its libc-call forwarding stubs), not enclave logic
    if f in ('ocall_types.h', 'Enclave/ocall_interface.c'): return 'shim'
    if f.startswith(('Enclave/', 'Common/')) or f.endswith('.edl'): return 'enclave'
    if f.startswith('App/') or f == 'kmeans.cpp': return 'host'
    return 'build'
rows = []; perfile = {}
for p in sorted(pd.glob('*.patch')):
    n = {'enclave': 0, 'shim': 0, 'host': 0, 'build': 0}; ins = dict(n); cur = None; f = None
    perfile[p.stem] = {}
    for line in p.read_text(errors='replace').splitlines():
        if line.startswith('+++ '):
            f = line[4:].split('\t')[0].split('/', 1)[1]; cur = cat(f); continue
        if cur and len(line) > 0 and line[0] in '+-' and not line.startswith(('+++', '---')):
            n[cur] += 1; perfile[p.stem][f] = perfile[p.stem].get(f, 0) + 1
            if instr.search(line): ins[cur] += 1
    rows.append(f"| {p.stem} | {n['enclave']} | {ins['enclave']} | {n['shim']} | {n['host']} | {ins['host']} | {n['build']} |")
print(); print("Changed lines (added + removed) per vendored application, by category:")
print("| app | enclave code | of which instrumentation | OS-interface shim | host code | of which timing | build/harness |")
print("|---|---|---|---|---|---|---|"); print("\n".join(rows))
print(); print("Per file:")
for app, files in perfile.items():
    for f, c in sorted(files.items(), key=lambda kv: -kv[1]):
        print(f"  {app:14s} {c:5d}  {f}")
PY

[ $rc = 0 ] && echo "APP PROVENANCE: OK" || echo "APP PROVENANCE: FAIL"
exit $rc
