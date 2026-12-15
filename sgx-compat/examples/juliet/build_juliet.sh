#!/usr/bin/env bash
# Build the full C+C++ in-enclave Juliet enclave.
# 1) compile every testcase .c/.cpp -> build/obj/<base>.o in parallel
# 2) report failures (their table rows must be dropped, else link fails)
# 3) link all objs + runtime -> juliet_enclave.so ; build host app
set -u
cd "$(dirname "$0")"

CCC=${HOME}/cheri/cheribsd/tests_programs/ccc
SGX=../..
# Juliet checkout: override with JULIET_TC / JULIET_SUP (same vars as the Makefile)
JULIET_TC=${JULIET_TC:-${HOME}/cheri/juliet-picasso/testcases}
SUP=${JULIET_SUP:-${HOME}/cheri/juliet-picasso/testcasesupport}
GEN=Generated
OBJ=build/obj
LD=$SGX/trts/enclave.ld
LIB=$SGX/trts/lib/libenclave_rt.a
INC="-I$SGX/include -I$SGX/trts -I$GEN -I$SUP"
CF="-O1 -g -w -fPIC -fvisibility=hidden $INC"

# start clean: "$OBJ"/*.o is linked below, so objects of cases no longer in the
# table (e.g. CWE-415 from an earlier JULIET_CWES build) must not survive
rm -rf "$OBJ"
mkdir -p "$OBJ" "$GEN"
python3 gen_case_table.py "$JULIET_TC" "$GEN"
python3 "$SGX/edl/edl_codegen.py" Enclave/Enclave.edl --output-dir "$GEN"
: > build/fail.log

compile_one() {
  local src="$1" o
  o="$OBJ/$(basename "$src").o"
  if "$CCC" riscv64-purecap $CF -c "$src" -o "$o" >/dev/null 2>>build/fail.log; then :; else
    echo "FAIL $src" >> build/fail.log
  fi
}
export -f compile_one; export CCC CF OBJ

echo "[*] compiling testcases (parallel)..."
# shellcheck disable=SC2046
printf '%s\n' $(grep -oE "\S+\.(c|cpp)\b" "$GEN/juliet_srcs.mk" | grep -v "^JULIET") \
  | xargs -P"$(nproc)" -I{} bash -c 'compile_one "$@"' _ {}

nfail=$(grep -c '^FAIL ' build/fail.log 2>/dev/null || echo 0)
echo "[*] compile failures: $nfail (see build/fail.log)"
grep '^FAIL ' build/fail.log | head -20

echo "[*] compiling glue..."
"$CCC" riscv64-purecap $CF -c "$GEN/juliet_cases.cpp"      -o "$OBJ/_juliet_cases.o"   2>>build/fail.log
"$CCC" riscv64-purecap $CF -c Enclave/Enclave.c           -o "$OBJ/_enclave.o"        2>>build/fail.log
"$CCC" riscv64-purecap $CF -c Enclave/juliet_support.c    -o "$OBJ/_support.o"        2>>build/fail.log
"$CCC" riscv64-purecap $CF -c "$GEN/Enclave_t.c"          -o "$OBJ/_enclave_t.o"      2>>build/fail.log

echo "[*] linking enclave..."
"$CCC" riscv64-purecap -O1 -g -w -fPIC -fvisibility=hidden \
  -Wl,-Bsymbolic,-T,"$LD" -nostdlib -shared \
  -o juliet_enclave.so \
  "$SGX/trts/tee_ecall_trampoline.S" \
  "$OBJ"/*.o \
  "$LIB" 2>&1 | grep -iE "error|undefined|multiple def" | head -20

echo "[*] building host app..."
"$CCC" riscv64-purecap -O1 -g -w -I"$SGX/include" -I"$GEN" \
  -o juliet_app App/App.c "$GEN/juliet_names.c" "$GEN/Enclave_u.c" \
  "$SGX/urts/sgx_urts.c" "$SGX/urts/tee_cinvoke_ecall.S" -ldl 2>&1 | grep -iE "error|undefined" | head

ls -la juliet_enclave.so juliet_app 2>/dev/null
