# Makefile — sgx-kmeans PRISM example
#
# Usage:
#   make           — build enclave + host app
#   make generate  — run EDL codegen only
#   make install   — copy binaries to QEMU rootfs
#   make clean

ENCLAVE_NAME = kmeans_enclave
APP_NAME     = kmeans_app
ARCH       = riscv64-purecap
CCC        = ${HOME}/cheri/cheribsd/tests_programs/ccc
SGX_COMPAT = ../..
EDL_TOOL   = $(SGX_COMPAT)/edl/edl_codegen.py
GEN_DIR    = Generated
SYSROOT    = ${HOME}/cheri/output/sdk/sysroot-riscv64-purecap
ROOTFS     = ${HOME}/cheri/output/rootfs-riscv64-purecap

# Source paths
CINVOKE_ECALL_ASM = $(SGX_COMPAT)/urts/tee_cinvoke_ecall.S

# Flags
CFLAGS_COMMON = -O2 -g -Wall -Wcheri
ENCLAVE_LD    = $(SGX_COMPAT)/trts/enclave.ld
CFLAGS_ENC    = $(CFLAGS_COMMON) -fPIC -fvisibility=hidden -shared \
                -I$(SGX_COMPAT)/include -I$(SGX_COMPAT)/trts -I$(GEN_DIR) \
                -Wl,-Bsymbolic,-T,$(ENCLAVE_LD) -nostdlib \
                -I${HOME}/cheri/output/sdk/sysroot-riscv64-purecap/usr/include/c++/v1 

CFLAGS_HOST   = $(CFLAGS_COMMON) -I$(SGX_COMPAT)/include -I$(GEN_DIR)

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

$(APP_NAME): generate App/App.cpp App/sgx_utils/sgx_utils.cpp \
             $(GEN_DIR)/Enclave_u.cpp \
             $(SGX_COMPAT)/urts/sgx_urts.c $(CINVOKE_ECALL_ASM)
	$(CCC) $(ARCH) $(CFLAGS_HOST) -o $@ \
		App/App.cpp \
		App/sgx_utils/sgx_utils.cpp \
		$(GEN_DIR)/Enclave_u.cpp \
		$(SGX_COMPAT)/urts/sgx_urts.c \
		$(CINVOKE_ECALL_ASM) -ldl -lc++

# ---- Install to rootfs ----

install: all
	mkdir -p $(ROOTFS)/root/$(ENCLAVE_NAME)
	cp $(APP_NAME) $(ENCLAVE_NAME).so $(ROOTFS)/root/$(ENCLAVE_NAME)/
	[ -f enclave.token ] && cp enclave.token $(ROOTFS)/root/$(ENCLAVE_NAME)/ || true
	[ -d input_files ] && cp -r input_files $(ROOTFS)/root/$(ENCLAVE_NAME)/ || true

# ---- Clean ----

clean:
	rm -f $(APP_NAME) $(ENCLAVE_NAME).so
	rm -rf $(GEN_DIR)
