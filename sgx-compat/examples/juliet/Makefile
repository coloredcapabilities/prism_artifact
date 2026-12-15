# Makefile — in-enclave Juliet CWE-416 runner (JULIET_CWES adds CWE-415).
#
#   make generate   — scan Juliet sources, emit dispatch + name tables + stubs
#   make            — build juliet_enclave.so + juliet_app (one-shot; ./build_juliet.sh builds per-file in parallel, preferred)
#   make install    — copy to QEMU rootfs
#   make clean

ENCLAVE_NAME = juliet_enclave
APP_NAME     = juliet_app

ARCH       = riscv64-purecap
CCC        = ${HOME}/cheri/cheribsd/tests_programs/ccc
SGX_COMPAT = ../..
EDL_TOOL   = $(SGX_COMPAT)/edl/edl_codegen.py
GEN_DIR    = Generated
ROOTFS     = ${HOME}/cheri/output/rootfs-riscv64-purecap

JULIET_TC  ?= ${HOME}/cheri/juliet-picasso/testcases
JULIET_SUP ?= ${HOME}/cheri/juliet-picasso/testcasesupport

CINVOKE_ECALL_ASM = $(SGX_COMPAT)/urts/tee_cinvoke_ecall.S
ENCLAVE_LD        = $(SGX_COMPAT)/trts/enclave.ld
ENCLAVE_LIBS      = $(SGX_COMPAT)/trts/lib/libenclave_rt.a

CFLAGS_COMMON = -O1 -g -w
# enclave: freestanding, testcasesupport headers, silence Juliet's warnings
CFLAGS_ENC    = $(CFLAGS_COMMON) -fPIC -shared -fvisibility=hidden \
                -I$(SGX_COMPAT)/include -I$(SGX_COMPAT)/trts -I$(GEN_DIR) \
                -I$(JULIET_SUP) -Wl,-Bsymbolic,-T,$(ENCLAVE_LD) -nostdlib
CFLAGS_HOST   = $(CFLAGS_COMMON) -I$(SGX_COMPAT)/include -I$(GEN_DIR)

# NOTE: do NOT link enclave_malloc.c here — its strong malloc/free would
# override the WEAK temporal dlmalloc (enclave_dlmalloc.o, built with
# -DTEE_TEMPORAL_MALLOC) inside libenclave_rt.a, disabling UAF/double-free
# revocation. libm also comes from the archive, so enclave_math.c is unneeded.
TRTS_SRCS =

.PHONY: all generate clean install

all: generate $(ENCLAVE_NAME).so $(APP_NAME)

generate: Enclave/Enclave.edl gen_case_table.py
	python3 gen_case_table.py $(JULIET_TC) $(GEN_DIR)
	python3 $(EDL_TOOL) Enclave/Enclave.edl --output-dir $(GEN_DIR)

# pull in JULIET_SRCS (the 282 testcase .c files) produced by the generator
-include $(GEN_DIR)/juliet_srcs.mk

$(ENCLAVE_NAME).so: generate
	$(CCC) $(ARCH) $(CFLAGS_ENC) -o $@ \
		$(SGX_COMPAT)/trts/tee_ecall_trampoline.S \
		Enclave/Enclave.c \
		Enclave/juliet_support.c \
		$(GEN_DIR)/juliet_cases.cpp \
		$(GEN_DIR)/Enclave_t.c \
		$(TRTS_SRCS) \
		$(JULIET_SRCS) \
		$(ENCLAVE_LIBS)

$(APP_NAME): generate
	$(CCC) $(ARCH) $(CFLAGS_HOST) -o $@ \
		App/App.c \
		$(GEN_DIR)/juliet_names.c \
		$(GEN_DIR)/Enclave_u.c \
		$(SGX_COMPAT)/urts/sgx_urts.c \
		$(CINVOKE_ECALL_ASM) -ldl

install: all
	mkdir -p $(ROOTFS)/root/$(ENCLAVE_NAME)
	cp $(APP_NAME) $(ENCLAVE_NAME).so $(ROOTFS)/root/$(ENCLAVE_NAME)/

clean:
	rm -f $(APP_NAME) $(ENCLAVE_NAME).so
	rm -rf $(GEN_DIR)
