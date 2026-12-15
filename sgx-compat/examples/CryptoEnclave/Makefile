# Makefile — PRISM SGX-compat enclave template
#
# To create a new enclave project:
#   1. Copy this directory
#   2. Edit Enclave/Enclave.edl (define ECALLs/OCALLs)
#   3. Edit Enclave/Enclave.c (implement ECALL logic)
#   4. Edit App/App.c (host application)
#   5. make && make install
#
# Usage:
#   make           — build enclave + host app
#   make install   — copy to QEMU rootfs
#   make clean

# ---- Configuration (edit these) ----

ENCLAVE_NAME = crypto_enclave
APP_NAME     = crypto_app

# Add -DHEAP_SIZE=0x20000 to increase enclave heap (default: 64KB)
EXTRA_CFLAGS = -DLTC_CLEAN_STACK

ARCH       = riscv64-purecap
CCC        = ${HOME}/cheri/cheribsd/tests_programs/ccc
SGX_COMPAT = ../..
EDL_TOOL   = $(SGX_COMPAT)/edl/edl_codegen.py
GEN_DIR    = Generated
ROOTFS     = ${HOME}/cheri/output/rootfs-riscv64-purecap

TEE_TESTS    = ${HOME}/cheri/cheribsd/tests_programs
CINVOKE_ASM  =   # legacy tests_programs/tee_cinvoke_asm.S removed 2026-12-15 (tee_cinvoke was unused)
CINVOKE_ECALL_ASM = $(SGX_COMPAT)/urts/tee_cinvoke_ecall.S

# ---- Flags ----

CFLAGS_COMMON = -O2 -g -Wall -Wcheri $(EXTRA_CFLAGS)
ENCLAVE_LD    = $(SGX_COMPAT)/trts/enclave.ld
# include/tlibc first: the SGX SDK's stdio view (no printf prototype), so the
# enclave's own `void printf()` on top of its print OCALL compiles as on SGX.
CFLAGS_ENC    = $(CFLAGS_COMMON) -fPIC -shared -fvisibility=hidden -I$(SGX_COMPAT)/include/tlibc \
                -I$(SGX_COMPAT)/include -I$(SGX_COMPAT)/trts -I$(GEN_DIR) \
                -I./Common \
                -Wl,-Bsymbolic,-T,$(ENCLAVE_LD) -nostdlib \
                -I${HOME}/cheri/output/sdk/sysroot-riscv64-purecap/usr/include/c++/v1 

CFLAGS_HOST   = $(CFLAGS_COMMON) -I$(SGX_COMPAT)/include -I$(GEN_DIR) -I./Common

# ---- Trusted runtime library ----
# All runtime components (malloc, trampoline, math, crypto, stubs) are in libenclave_rt.a.
# Rebuild with: cd $(SGX_COMPAT)/trts && make clean && make
ENCLAVE_LIBS = $(SGX_COMPAT)/trts/lib/libenclave_rt.a

.PHONY: all generate clean install

all: generate $(ENCLAVE_NAME).so $(APP_NAME)

# ---- EDL code generation ----

generate: Enclave/Enclave.edl
	python3 $(EDL_TOOL) $< --output-dir $(GEN_DIR) --enclave_c_or_cxx cxx --pvt-report

# ---- Enclave (.so) ----

$(ENCLAVE_NAME).so: generate Enclave/Enclave.cpp $(GEN_DIR)/Enclave_t.cpp $(ENCLAVE_LIBS)
	$(CCC) $(ARCH) $(CFLAGS_ENC) -o $@ \
		Enclave/Enclave.cpp \
		$(GEN_DIR)/Enclave_t.cpp \
		-L$(SGX_COMPAT)/trts/lib -lenclave_rt \
		-lmd -lcrypto

# ---- Host app ----

$(APP_NAME): generate App/App.cpp $(GEN_DIR)/Enclave_u.cpp \
             $(SGX_COMPAT)/urts/sgx_urts.c  $(CINVOKE_ECALL_ASM)
	$(CCC) $(ARCH) $(CFLAGS_HOST) -o $@ \
		App/App.cpp \
		$(GEN_DIR)/Enclave_u.cpp \
		$(SGX_COMPAT)/urts/sgx_urts.c \
		$(CINVOKE_ECALL_ASM) -ldl -lc++

# ---- Install to rootfs ----

install: all
	mkdir -p $(ROOTFS)/root/$(ENCLAVE_NAME)
	cp $(APP_NAME) $(ENCLAVE_NAME).so $(ROOTFS)/root/$(ENCLAVE_NAME)/
	cp $(APP_NAME) $(ENCLAVE_NAME).so ~/cheri/test_data/

# ---- Clean ----

clean:
	rm -f $(APP_NAME) $(ENCLAVE_NAME).so
	rm -rf $(GEN_DIR)
