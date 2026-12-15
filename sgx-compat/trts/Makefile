# Makefile — Build libenclave_rt.a for PRISM enclaves
#
# Usage:
#   make          — build lib/libenclave_rt.a (32 MB heap, for the SGX applications)
#                   and lib/libenclave_rt_small.a (1 MB heap, for the test enclaves;
#                   identical otherwise). The heap size is compiled into the
#                   allocator object, hence two archives.
#   make clean    — remove build artifacts

SDK       = ${HOME}/cheri/output/sdk
SYSROOT   = $(SDK)/sysroot-riscv64-purecap/usr/lib
CC        = $(SDK)/bin/clang
CXX       = $(SDK)/bin/clang++
AR        = $(SDK)/bin/llvm-ar

BUILD     = build
OUTPUT    = lib/libenclave_rt.a
OUTPUT_SMALL = lib/libenclave_rt_small.a
HEAP_SIZE       = 0x2000000
HEAP_SIZE_SMALL = 0x100000


TARGET    = -target riscv64-unknown-freebsd -march=rv64gcxcheri -mabi=l64pc128d -mno-relax
CFLAGS    = $(TARGET) --sysroot=$(SDK)/sysroot-riscv64-purecap -O2 -fno-strict-aliasing -fPIC -DCHERI_SET_BOUNDS -DSAFE_FREEBUF -DUSE_LOCKS=0 -DTEE_TEMPORAL_MALLOC
CXXFLAGS  = $(TARGET) --sysroot=$(SDK)/sysroot-riscv64-purecap \
            -O2 -fno-strict-aliasing -fPIC -fvisibility=hidden -fno-exceptions -fno-rtti \
            -D_LIBCPP_HAS_NO_THREADS -D_LIBCPP_DISABLE_EXTERN_TEMPLATE

# Source libraries to extract from
LIBC_A          = $(SYSROOT)/libc.a
LIBM_A          = $(SYSROOT)/libm.a
LIBMD_A         = $(SYSROOT)/libmd.a
LIBCOMPILER_RT_A = $(SYSROOT)/libcompiler_rt.a
LIBCXX_A        = $(SYSROOT)/libc++.a

# Objects extracted from libc.a
# NOTE: strtol/strtoll/strtoul/strtoull/strtoimax/strtoumax/snprintf/vsnprintf/
# vfprintf/vfscanf/fvwrite/wsetup use TLS or FILE* internals and cannot be
# used in -nostdlib shared enclaves. TLS-free versions are in enclave_str_stubs.cpp.
LIBC_OBJS = memcpy.o memmove.o memset.o memcmp.o memchr.o bcmp.o bzero.o \
            strlen.o strnlen.o strcmp.o strncmp.o strcpy.o strncpy.o strlcpy.o \
            strcat.o strncat.o strlcat.o strchr.o strrchr.o strstr.o \
            strspn.o strcspn.o strtok.o \
            atoi.o atol.o atoll.o qsort.o bsearch.o abs.o labs.o

# Objects extracted from libm.a
LIBM_OBJS = e_sqrt.o e_sqrtf.o e_pow.o e_powf.o e_exp.o e_expf.o \
            e_log.o e_logf.o e_log2.o e_log2f.o e_log10.o e_log10f.o \
            s_sin.o s_sinf.o s_cos.o s_cosf.o s_tan.o s_tanf.o \
            s_atan.o s_atanf.o e_atan2.o e_atan2f.o \
            k_sin.o k_sinf.o k_cos.o k_cosf.o k_tan.o k_tanf.o k_rem_pio2.o \
            s_ceil.o s_ceilf.o s_floor.o s_floorf.o s_round.o s_roundf.o \
            s_trunc.o s_truncf.o s_fabs.o s_fabsf.o s_scalbn.o s_scalbnf.o \
            s_exp2.o s_exp2f.o s_log1p.o s_log1pf.o s_expm1.o s_expm1f.o \
            s_fma.o s_fmaf.o s_frexp.o s_frexpf.o s_modf.o s_modff.o \
            s_copysign.o s_copysignf.o s_fdim.o s_fmax.o s_fmaxf.o \
            s_fmin.o s_fminf.o e_fmod.o e_fmodf.o e_remainder.o e_remainderf.o

# Objects extracted from libmd.a (SHA256 for enclave_crypto HMAC)
LIBMD_OBJS = sha256c.o

# Objects extracted from libcompiler_rt.a
COMPILER_RT_OBJS = addtf3.o subtf3.o multf3.o divtf3.o \
                   extenddftf2.o extendsftf2.o trunctfdf2.o trunctfsf2.o \
                   comparetf2.o

# Objects extracted from libc++.a
LIBCXX_OBJS = algorithm.o

# Locally compiled objects
LOCAL_OBJS = $(BUILD)/enclave_stubs.o \
             $(BUILD)/enclave_cxx.o \
             $(BUILD)/enclave_libc_stubs.o \
             $(BUILD)/enclave_posix_stubs.o \
             $(BUILD)/enclave_dlmalloc.o \
             $(BUILD)/enclave_math.o \
             $(BUILD)/enclave_rdrand.o \
             $(BUILD)/enclave_crypto.o \
             $(BUILD)/enclave_locale_stubs.o \
             $(BUILD)/enclave_str_stubs.o \
             $(BUILD)/enclave_pvt.o \
             $(BUILD)/sgx_trts.o \
             $(BUILD)/tls_stub.o \
             $(BUILD)/tee_ecall_trampoline.o

# Same objects with the small-heap allocator.
LOCAL_OBJS_SMALL = $(patsubst $(BUILD)/enclave_dlmalloc.o,$(BUILD)/enclave_dlmalloc_small.o,$(LOCAL_OBJS))

.PHONY: all clean

all: $(OUTPUT) $(OUTPUT_SMALL)

# ---- Archive ----
# Use wildcard to only include objects that were actually extracted
$(OUTPUT): $(LOCAL_OBJS) $(BUILD)/libc/.extracted $(BUILD)/libm/.extracted \
           $(BUILD)/libmd/.extracted $(BUILD)/compiler_rt/.extracted $(BUILD)/libcxx/.extracted | lib
	$(AR) rcs $@ $(LOCAL_OBJS) $$(find $(BUILD)/libc $(BUILD)/libm $(BUILD)/libmd $(BUILD)/compiler_rt $(BUILD)/libcxx -name '*.o')
	@echo "Created $@ with $$(find $(BUILD) -name '*.o' | wc -l) objects"

$(OUTPUT_SMALL): $(LOCAL_OBJS_SMALL) $(BUILD)/libc/.extracted $(BUILD)/libm/.extracted \
           $(BUILD)/libmd/.extracted $(BUILD)/compiler_rt/.extracted $(BUILD)/libcxx/.extracted | lib
	$(AR) rcs $@ $(LOCAL_OBJS_SMALL) $$(find $(BUILD)/libc $(BUILD)/libm $(BUILD)/libmd $(BUILD)/compiler_rt $(BUILD)/libcxx -name '*.o')
	@echo "Created $@ (heap $(HEAP_SIZE_SMALL))"

lib:
	mkdir -p lib

# ---- Extract from system archives ----
# We extract all objects from each archive in one shot per archive,
# then the individual .o targets are satisfied by the directory rule.

$(BUILD)/libc/.extracted: $(LIBC_A) | $(BUILD)/libc
	cd $(BUILD)/libc && $(AR) x $(LIBC_A) $(LIBC_OBJS) 2>/dev/null || true
	@touch $@

$(BUILD)/libm/.extracted: $(LIBM_A) | $(BUILD)/libm
	cd $(BUILD)/libm && $(AR) x $(LIBM_A) $(LIBM_OBJS) 2>/dev/null || true
	@touch $@

$(BUILD)/libmd/.extracted: $(LIBMD_A) | $(BUILD)/libmd
	cd $(BUILD)/libmd && $(AR) x $(LIBMD_A) $(LIBMD_OBJS) 2>/dev/null || true
	@touch $@

$(BUILD)/compiler_rt/.extracted: $(LIBCOMPILER_RT_A) | $(BUILD)/compiler_rt
	cd $(BUILD)/compiler_rt && $(AR) x $(LIBCOMPILER_RT_A) $(COMPILER_RT_OBJS) 2>/dev/null || true
	@touch $@

$(BUILD)/libcxx/.extracted: $(LIBCXX_A) | $(BUILD)/libcxx
	cd $(BUILD)/libcxx && $(AR) x $(LIBCXX_A) $(LIBCXX_OBJS) 2>/dev/null || true
	@touch $@


# ---- Compile local sources ----
$(BUILD)/enclave_stubs.o: enclave_stubs.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/enclave_cxx.o: enclave_cxx.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/enclave_libc_stubs.o: enclave_libc_stubs.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/enclave_posix_stubs.o: enclave_posix_stubs.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/enclave_dlmalloc.o: enclave_dlmalloc.c dlmalloc_nonreuse.c dlmalloc_nonreuse.h ../include/enclave_pvt.h | $(BUILD)
	$(CC) $(CFLAGS) -DHEAP_SIZE=$(HEAP_SIZE) -std=c11 -I../include -c $< -o $@

$(BUILD)/enclave_dlmalloc_small.o: enclave_dlmalloc.c dlmalloc_nonreuse.c dlmalloc_nonreuse.h ../include/enclave_pvt.h | $(BUILD)
	$(CC) $(CFLAGS) -DHEAP_SIZE=$(HEAP_SIZE_SMALL) -std=c11 -I../include -c $< -o $@

$(BUILD)/enclave_math.o: enclave_math.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/enclave_rdrand.o: enclave_rdrand.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -I../include -c $< -o $@

$(BUILD)/enclave_crypto.o: enclave_crypto.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -I../include -c $< -o $@

$(BUILD)/enclave_locale_stubs.o: enclave_locale_stubs.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/enclave_str_stubs.o: enclave_str_stubs.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/enclave_pvt.o: enclave_pvt.c ../include/enclave_pvt.h | $(BUILD)
	$(CC) $(CFLAGS) -I../include -c $< -o $@

$(BUILD)/sgx_trts.o: sgx_trts.c | $(BUILD)
	$(CC) $(CFLAGS) -I../include -c $< -o $@

$(BUILD)/tls_stub.o: tls_stub.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/tee_ecall_trampoline.o: tee_ecall_trampoline.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

# ---- Directory creation ----
$(BUILD):
	mkdir -p $@

$(BUILD)/libc $(BUILD)/libm $(BUILD)/libmd $(BUILD)/compiler_rt $(BUILD)/libcxx:
	mkdir -p $@

# ---- Clean ----
clean:
	rm -rf $(BUILD) $(OUTPUT) $(OUTPUT_SMALL)
