#!/usr/bin/env bash
set -euo pipefail

# Extract needed .o files from CheriBSD purecap static libraries for enclave linking

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUTPUT_DIR="${SCRIPT_DIR}/lib"
SYSROOT="${HOME}/cheri/output/sdk/sysroot-riscv64-purecap/usr/lib"
LLVM_AR="${HOME}/cheri/output/sdk/bin/llvm-ar"

LIBC_A="${SYSROOT}/libc.a"
LIBM_A="${SYSROOT}/libm.a"
LIBCOMPILER_RT_A="${SYSROOT}/libcompiler_rt.a"
LIBCXX_A="${SYSROOT}/libc++.a"

# Verify libraries exist
for lib in "${LIBC_A}" "${LIBM_A}" "${LIBCOMPILER_RT_A}" "${LIBCXX_A}"; do
    if [[ ! -f "${lib}" ]]; then
        echo "ERROR: Required library not found: ${lib}" >&2
        exit 1
    fi
done

# Verify llvm-ar exists
if [[ ! -x "${LLVM_AR}" ]]; then
    echo "ERROR: llvm-ar not found at ${LLVM_AR}" >&2
    exit 1
fi

# Create output directory
mkdir -p "${OUTPUT_DIR}"

# Temporary extraction directories
TEMP_DIR="${OUTPUT_DIR}/.tmp"
rm -rf "${TEMP_DIR}"
mkdir -p "${TEMP_DIR}/libc" "${TEMP_DIR}/libm" "${TEMP_DIR}/compiler_rt" "${TEMP_DIR}/libcxx"

echo "Extracting libc objects..."
cd "${TEMP_DIR}/libc"

# String functions
LIBC_STRING_OBJS=(
    # Core memory operations
    "memcpy.o" "memmove.o" "memset.o" "memcmp.o" "memchr.o"
    "bcmp.o" "bzero.o"
    # String operations
    "strlen.o" "strnlen.o"
    "strcmp.o" "strncmp.o"
    "strcpy.o" "strncpy.o" "strlcpy.o"
    "strcat.o" "strncat.o" "strlcat.o"
    "strchr.o" "strrchr.o" "strstr.o"
    "strspn.o" "strcspn.o" "strtok.o"
)

# Stdio functions (snprintf family)
LIBC_STDIO_OBJS=(
    "fvwrite.o"
    "wsetup.o"
)

# Stdlib functions
LIBC_STDLIB_OBJS=(
    "atoi.o" "atol.o" "atoll.o"
    "qsort.o" "bsearch.o"
    "abs.o" "labs.o"
)

# Extract libc objects (ignore errors for missing .o files)
for obj in "${LIBC_STRING_OBJS[@]}" "${LIBC_STDIO_OBJS[@]}" "${LIBC_STDLIB_OBJS[@]}"; do
    if "${LLVM_AR}" x "${LIBC_A}" "${obj}" 2>/dev/null; then
        echo "  Extracted ${obj}"
    else
        echo "  WARNING: ${obj} not found in libc.a" >&2
    fi
done

echo "Extracting libm objects..."
cd "${TEMP_DIR}/libm"

# Math library objects
LIBM_OBJS=(
    # Elementary functions
    "e_sqrt.o" "e_sqrtf.o"
    "e_pow.o" "e_powf.o"
    "e_exp.o" "e_expf.o"
    "e_log.o" "e_logf.o"
    "e_log2.o" "e_log2f.o"
    "e_log10.o" "e_log10f.o"
    # Trigonometric
    "s_sin.o" "s_sinf.o"
    "s_cos.o" "s_cosf.o"
    "s_tan.o" "s_tanf.o"
    "s_atan.o" "s_atanf.o"
    "e_atan2.o" "e_atan2f.o"
    # Kernel functions (helpers for trig)
    "k_sin.o" "k_sinf.o"
    "k_cos.o" "k_cosf.o"
    "k_tan.o" "k_tanf.o"
    "k_rem_pio2.o"
    # Rounding/ceiling/floor
    "s_ceil.o" "s_ceilf.o"
    "s_floor.o" "s_floorf.o"
    "s_round.o" "s_roundf.o"
    "s_trunc.o" "s_truncf.o"
    # Other standard functions
    "s_fabs.o" "s_fabsf.o"
    "s_scalbn.o" "s_scalbnf.o"
    "s_exp2.o" "s_exp2f.o"
    "s_log1p.o" "s_log1pf.o"
    "s_expm1.o" "s_expm1f.o"
    "s_fma.o" "s_fmaf.o"
    "s_frexp.o" "s_frexpf.o"
    "s_modf.o" "s_modff.o"
    "s_copysign.o" "s_copysignf.o"
    "s_fdim.o"
    "s_fmax.o" "s_fmaxf.o"
    "s_fmin.o" "s_fminf.o"
    "e_fmod.o" "e_fmodf.o"
    "e_remainder.o" "e_remainderf.o"
)

for obj in "${LIBM_OBJS[@]}"; do
    if "${LLVM_AR}" x "${LIBM_A}" "${obj}" 2>/dev/null; then
        echo "  Extracted ${obj}"
    else
        echo "  WARNING: ${obj} not found in libm.a" >&2
    fi
done

echo "Extracting libcompiler_rt objects..."
cd "${TEMP_DIR}/compiler_rt"

# Compiler runtime (soft-float quad precision + comparison)
COMPILER_RT_OBJS=(
    "addtf3.o" "subtf3.o" "multf3.o" "divtf3.o"
    "extenddftf2.o" "extendsftf2.o"
    "trunctfdf2.o" "trunctfsf2.o"
    "comparetf2.o"  # quad precision comparisons (needed by algorithm.o)
)

for obj in "${COMPILER_RT_OBJS[@]}"; do
    if "${LLVM_AR}" x "${LIBCOMPILER_RT_A}" "${obj}" 2>/dev/null; then
        echo "  Extracted ${obj}"
    else
        echo "  WARNING: ${obj} not found in libcompiler_rt.a" >&2
    fi
done

echo "Extracting libc++ objects..."
cd "${TEMP_DIR}/libcxx"

# C++ STL algorithm support (provides std::sort instantiations)
LIBCXX_OBJS=(
    "algorithm.o"   # std::sort for all primitive types
    "functional.o"  # std::function, std::hash
    "memory.o"      # std::shared_ptr, std::unique_ptr
    "string.o"      # std::string
    "new.o"         # operator new/delete
    "hash.o"        # std::hash specializations
)

#    stdexcept.o   # std::runtime_error etc
#    typeinfo.o    # type_info base


for obj in "${LIBCXX_OBJS[@]}"; do
    if "${LLVM_AR}" x "${LIBCXX_A}" "${obj}" 2>/dev/null; then
        echo "  Extracted ${obj}"
    else
        echo "  WARNING: ${obj} not found in libc++.a" >&2
    fi
done

echo "Compiling enclave support files..."
cd "${SCRIPT_DIR}"

# Compile the stub file if it exists
if [[ -f "enclave_stubs.c" ]]; then
    ${HOME}/cheri/output/sdk/bin/clang \
        -target riscv64-unknown-freebsd \
        --sysroot=${HOME}/cheri/output/sdk/sysroot-riscv64-purecap \
        -march=rv64gcxcheri \
        -mabi=l64pc128d \
        -mno-relax \
        -O2 \
        -fPIC \
        -c enclave_stubs.c \
        -o "${TEMP_DIR}/enclave_stubs.o"
    echo "  Compiled enclave_stubs.o"
else
    echo "  WARNING: enclave_stubs.c not found, skipping" >&2
fi

# Compile the C++ runtime support file if it exists
if [[ -f "enclave_cxx.cpp" ]]; then
    ${HOME}/cheri/output/sdk/bin/clang++ \
        -target riscv64-unknown-freebsd \
        --sysroot=${HOME}/cheri/output/sdk/sysroot-riscv64-purecap \
        -march=rv64gcxcheri \
        -mabi=l64pc128d \
        -mno-relax \
        -O2 \
        -fPIC \
        -fvisibility=hidden \
        -fno-exceptions \
        -fno-rtti \
        -D_LIBCPP_HAS_NO_THREADS \
        -D_LIBCPP_DISABLE_EXTERN_TEMPLATE \
        -c enclave_cxx.cpp \
        -o "${TEMP_DIR}/enclave_cxx.o"
    echo "  Compiled enclave_cxx.o (C++ runtime + std::string)"
else
    echo "  WARNING: enclave_cxx.cpp not found, skipping" >&2
fi

echo "Creating libenclave_rt.a..."
cd "${TEMP_DIR}"

# Collect all .o files
ALL_OBJS=()
for dir in libc libm compiler_rt libcxx; do
    while IFS= read -r -d '' obj; do
        ALL_OBJS+=("${obj}")
    done < <(find "${dir}" -name "*.o" -print0)
done

# Add compiled objects if they exist
if [[ -f "enclave_stubs.o" ]]; then
    ALL_OBJS+=("enclave_stubs.o")
fi

if [[ -f "enclave_cxx.o" ]]; then
    ALL_OBJS+=("enclave_cxx.o")
fi

# Create the archive
if [[ ${#ALL_OBJS[@]} -eq 0 ]]; then
    echo "ERROR: No object files found to archive" >&2
    exit 1
fi

"${LLVM_AR}" rcs "${OUTPUT_DIR}/libenclave_rt.a" "${ALL_OBJS[@]}"

echo "Created ${OUTPUT_DIR}/libenclave_rt.a with ${#ALL_OBJS[@]} objects"

# Cleanup
cd "${SCRIPT_DIR}"
rm -rf "${TEMP_DIR}"

echo "Library extraction complete."
