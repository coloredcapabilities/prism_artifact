# Makefile — SQLite enclave app, ported from Intel SGX to RISC-V (CheriBSD/CHERITEE)
#
# Converted from the original Intel SGX Makefile. SGX-specific concepts that
# have no RISC-V/CheriBSD equivalent (enclave signing, sgx_edger8r, the real
# SGX trusted/untrusted runtime libraries) have been replaced or dropped —
# see inline notes below.
#
# Usage:
#   make           — build enclave + host app
#   make install   — copy to QEMU rootfs
#   make clean

# ---- Configuration ----

ENCLAVE_NAME = sqllite_enclave
APP_NAME     = sqllite_app


EXTRA_CFLAGS = -DSQLITE_OMIT_VACUUM -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL=1 \
	       -DHEAP_SIZE=0x00400000 \
               -DSQLITE_THREADSAFE=0 -DHAVE_STDINT_H -fno-exceptions -fno-rtti \
               -DSQLITE_TEMP_STORE=3 \
               -DSQLITE_BYTEORDER=1234

ARCH       = riscv64-purecap
CCC        = ${HOME}/cheri/cheribsd/tests_programs/ccc
SGX_COMPAT = ../..
EDL_TOOL   = ../../edl/edl_codegen.py
GEN_DIR    = Generated
ROOTFS     = ${HOME}/cheri/output/rootfs-riscv64-purecap

TEE_TESTS         = ${HOME}/cheri/cheribsd/tests_programs
CINVOKE_ASM       =   # legacy tests_programs/tee_cinvoke_asm.S removed 2026-12-15 (tee_cinvoke was unused)
CINVOKE_ECALL_ASM = $(SGX_COMPAT)/urts/tee_cinvoke_ecall.S


CFLAGS_COMMON = -O2 -g -Wall -Wcheri -fno-strict-aliasing $(EXTRA_CFLAGS) 
ENCLAVE_LD    = $(SGX_COMPAT)/trts/enclave.ld

CFLAGS_ENC    = $(CFLAGS_COMMON) -fPIC -shared -fvisibility=hidden \
                -I$(SGX_COMPAT)/include -I$(SGX_COMPAT)/trts -I$(GEN_DIR) -IEnclave \
                -Wl,-Bsymbolic,-T,$(ENCLAVE_LD) -nostdlib \
                -I${HOME}/cheri/output/sdk/sysroot-riscv64-purecap/usr/include/c++/v1

CFLAGS_HOST   = $(CFLAGS_COMMON) -I$(SGX_COMPAT)/include -I$(GEN_DIR) -IApp


ENCLAVE_SRCS = Enclave/Enclave.cpp \
               Enclave/sqlite3.c \
               Enclave/ocall_interface.c

ENCLAVE_LIBS = $(SGX_COMPAT)/trts/lib/libenclave_rt.a

# ---- App sources ----
# Original SGX build compiled App.cpp + ocalls.c as separate objects.

APP_SRCS = App/App.cpp \
           App/ocalls.c

.PHONY: all generate clean install

all: generate $(ENCLAVE_NAME).so $(APP_NAME)

# ---- EDL code generation ----
# Replaces sgx_edger8r. Reads Enclave/Enclave.edl, emits Enclave_u.c/.h and
# Enclave_t.c/.h into Generated/ (analogous to the original's App/Enclave_u.*
# and Enclave/Enclave_t.* outputs).

generate: Enclave/Enclave.edl
	python3 $(EDL_TOOL) $< --output-dir $(GEN_DIR) --enclave_c_or_cxx cxx --pvt-report

# ---- Enclave (.so) ----
# Replaces the original's two-step Enclave_t.o + Enclave_Cpp_Objects link
# against sgx_trts_sim/sgx_tstdc/sgx_tcxx/sgx_tcrypto/sgx_tservice_sim.
# Those trusted runtime libraries don't exist for RISC-V/CheriBSD; the
# replacement is the prebuilt ENCLAVE_LIBS archive (libenclave_rt.a).
#
# NOTE: there is no enclave-signing step here — sgx_sign / Enclave_private.pem
# / Enclave.config.xml have no CheriBSD equivalent and have been dropped.
# The .so produced below is the final enclave artifact (cf. Signed_Enclave_Name
# in the original).

$(ENCLAVE_NAME).so: generate $(ENCLAVE_SRCS) $(GEN_DIR)/Enclave_t.cpp $(ENCLAVE_LIBS)
	$(CCC) $(ARCH) $(CFLAGS_ENC) -o $@ \
		$(ENCLAVE_SRCS) \
		$(GEN_DIR)/Enclave_t.cpp \
		-L$(SGX_COMPAT)/trts/lib -lenclave_rt \
		-lmd -lcrypto -lcompiler_rt

# ---- Host app ----
# Replaces the original's App_Name link against sgx_urts_sim/sgx_uae_service_sim
# (or the HW equivalents). Those become sgx_urts.c + the cinvoke asm shims
# provided by the SGX-compat layer.

$(APP_NAME): generate $(APP_SRCS) $(GEN_DIR)/Enclave_u.cpp \
             $(SGX_COMPAT)/urts/sgx_urts.c $(CINVOKE_ECALL_ASM)
		$(CCC) $(ARCH) $(CFLAGS_HOST) -Wl,--export-dynamic -o $@ \
		$(APP_SRCS) \
		$(GEN_DIR)/Enclave_u.cpp \
		$(SGX_COMPAT)/urts/sgx_urts.c \
		$(CINVOKE_ECALL_ASM) -ldl -lc++

# ---- Install to rootfs ----

install: all
	mkdir -p $(ROOTFS)/root/$(ENCLAVE_NAME)
	cp $(APP_NAME) $(ENCLAVE_NAME).so $(ROOTFS)/root/$(ENCLAVE_NAME)/
	cp $(APP_NAME) $(ENCLAVE_NAME).so ~/cheri/test_sqlite/

# ---- Clean ----

clean:
	rm -f $(APP_NAME) $(ENCLAVE_NAME).so
	rm -rf $(GEN_DIR)
