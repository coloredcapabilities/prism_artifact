# Makefile — regleak_test (register-file confidentiality on every exit path)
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

ENCLAVE_NAME = regleak_enclave
APP_NAME     = regleak_app

# Extra compiler flags for the enclave and the host app.
EXTRA_CFLAGS =

ARCH       = riscv64-purecap
CCC        = ${HOME}/cheri/cheribsd/tests_programs/ccc
SGX_COMPAT = ../..
EDL_TOOL   = $(SGX_COMPAT)/edl/edl_codegen.py
GEN_DIR    = Generated
ROOTFS     = ${HOME}/cheri/output/rootfs-riscv64-purecap

TEE_TESTS    = ${HOME}/cheri/cheribsd/tests_programs
CINVOKE_ECALL_ASM = $(SGX_COMPAT)/urts/tee_cinvoke_ecall.S

# ---- Flags ----

CFLAGS_COMMON = -O2 -g -Wall -Wcheri $(EXTRA_CFLAGS)
ENCLAVE_LD    = $(SGX_COMPAT)/trts/enclave.ld
CFLAGS_ENC    = $(CFLAGS_COMMON) -fPIC -shared -fvisibility=hidden \
                -I$(SGX_COMPAT)/include -I$(SGX_COMPAT)/trts -I$(GEN_DIR) \
                -Wl,-T,$(ENCLAVE_LD) -Wl,-Bsymbolic -nostdlib -Wl,-z,defs
CFLAGS_HOST   = $(CFLAGS_COMMON) -I$(SGX_COMPAT)/include -I$(GEN_DIR)

# Trusted runtime, linked into every enclave: the temporal (PVT) allocator,
# libc string/stdio and libm subsets, the entry trampoline, crypto helpers.
# libenclave_rt_small.a has a 1 MB heap; libenclave_rt.a (used by the SGX
# applications) is the same library with a 32 MB heap. Build both with:
#   cd $(SGX_COMPAT)/trts && make
ENCLAVE_LIBS = $(SGX_COMPAT)/trts/lib/libenclave_rt_small.a

.PHONY: all generate clean install

all: generate $(ENCLAVE_NAME).so $(APP_NAME)

# ---- EDL code generation ----

generate: Enclave/Enclave.edl
	python3 $(EDL_TOOL) $< --output-dir $(GEN_DIR)

# ---- Enclave (.so) ----

$(ENCLAVE_NAME).so: generate $(SGX_COMPAT)/trts/tee_ecall_trampoline.S \
                    Enclave/Enclave.c $(GEN_DIR)/Enclave_t.c $(ENCLAVE_LIBS)
	$(CCC) $(ARCH) $(CFLAGS_ENC) -o $@ \
		$(SGX_COMPAT)/trts/tee_ecall_trampoline.S \
		Enclave/Enclave.c Enclave/canary.S \
		$(GEN_DIR)/Enclave_t.c \
		$(ENCLAVE_LIBS)

# ---- Host app ----

$(APP_NAME): generate App/App.c $(GEN_DIR)/Enclave_u.c \
             $(SGX_COMPAT)/urts/sgx_urts.c $(CINVOKE_ECALL_ASM)
	$(CCC) $(ARCH) $(CFLAGS_HOST) -o $@ \
		App/App.c App/regleak_cinvoke.S \
		$(GEN_DIR)/Enclave_u.c \
		$(SGX_COMPAT)/urts/sgx_urts.c \
		$(CINVOKE_ECALL_ASM) -ldl

# ---- Install to rootfs ----

install: all
	mkdir -p $(ROOTFS)/root/$(ENCLAVE_NAME)
	cp $(APP_NAME) $(ENCLAVE_NAME).so $(ROOTFS)/root/$(ENCLAVE_NAME)/

# ---- Clean ----

clean:
	rm -f $(APP_NAME) $(ENCLAVE_NAME).so
	rm -rf $(GEN_DIR)
