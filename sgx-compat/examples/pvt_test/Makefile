# Makefile — PVT temporal safety test enclave

ENCLAVE_NAME = enclave
APP_NAME     = pvt_test

EXTRA_CFLAGS = -DHEAP_SIZE=0x100000

ARCH       = riscv64-purecap
CCC        = ${HOME}/cheri/cheribsd/tests_programs/ccc
SGX_COMPAT = ../..
EDL_TOOL   = $(SGX_COMPAT)/edl/edl_codegen.py
GEN_DIR    = Generated
ROOTFS     = ${HOME}/cheri/output/rootfs-riscv64-purecap

CINVOKE_ECALL_ASM = $(SGX_COMPAT)/urts/tee_cinvoke_ecall.S

# ---- Flags ----

CFLAGS_COMMON = -O2 -g -Wall -Wcheri $(EXTRA_CFLAGS)
ENCLAVE_LD    = $(SGX_COMPAT)/trts/enclave.ld
CFLAGS_ENC    = $(CFLAGS_COMMON) -fPIC -shared -fvisibility=hidden \
                -I$(SGX_COMPAT)/include -I$(SGX_COMPAT)/trts -I$(GEN_DIR) \
                -Wl,-T,$(ENCLAVE_LD) -Wl,-Bsymbolic -nostdlib
CFLAGS_HOST   = $(CFLAGS_COMMON) -I$(SGX_COMPAT)/include -I$(GEN_DIR)

# Use full libenclave_rt.a (includes PVT, malloc, crypto, math)
ENCLAVE_LIBS = $(SGX_COMPAT)/trts/lib/libenclave_rt.a

.PHONY: all generate clean install

all: generate $(ENCLAVE_NAME).so $(APP_NAME)

# ---- EDL code generation ----

generate: Enclave/Enclave.edl
	python3 $(EDL_TOOL) $< --output-dir $(GEN_DIR)

# ---- Enclave (.so) ----

$(ENCLAVE_NAME).so: generate $(SGX_COMPAT)/trts/tee_ecall_trampoline.S \
                    Enclave/Enclave.c $(GEN_DIR)/Enclave_t.c
	$(CCC) $(ARCH) $(CFLAGS_ENC) -o $@ \
		$(SGX_COMPAT)/trts/tee_ecall_trampoline.S \
		Enclave/Enclave.c \
		$(GEN_DIR)/Enclave_t.c \
		$(ENCLAVE_LIBS)

# ---- Host app ----

$(APP_NAME): generate App/App.c $(GEN_DIR)/Enclave_u.c \
             $(SGX_COMPAT)/urts/sgx_urts.c $(CINVOKE_ECALL_ASM)
	$(CCC) $(ARCH) $(CFLAGS_HOST) -o $@ \
		App/App.c \
		$(GEN_DIR)/Enclave_u.c \
		$(SGX_COMPAT)/urts/sgx_urts.c \
		$(CINVOKE_ECALL_ASM) -ldl -lc++

# ---- Install to rootfs ----

install: all
	mkdir -p $(ROOTFS)/root/pvt_test
	cp $(APP_NAME) $(ENCLAVE_NAME).so $(ROOTFS)/root/pvt_test/

# ---- Clean ----

clean:
	rm -f $(APP_NAME) $(ENCLAVE_NAME).so
	rm -rf $(GEN_DIR)
