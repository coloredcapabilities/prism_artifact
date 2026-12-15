#!/bin/bash
# Build all TEE hardware tests for Bluesim
# Each produces an ELF in the output directory

set -e

MAKE_FLAGS="PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM"

echo "=== Building tee_cinvoke_texit_test ==="
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_texit_test OUT=tee_cinvoke_texit clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_texit_test OUT=tee_cinvoke_texit

echo "=== Building tee_non_tee_denied_test (CSR readback) ==="
make $MAKE_FLAGS CORE_FILES=tee_non_tee_denied_test OUT=tee_csr_readback clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_non_tee_denied_test OUT=tee_csr_readback

echo "=== Building tee_rapid_reentry_test ==="
make $MAKE_FLAGS CORE_FILES=tee_rapid_reentry_test OUT=tee_rapid clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_rapid_reentry_test OUT=tee_rapid

echo "=== Building tee_back_to_back_cinvoke_test ==="
make $MAKE_FLAGS CORE_FILES=tee_back_to_back_cinvoke_test OUT=tee_b2b clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_back_to_back_cinvoke_test OUT=tee_b2b

echo "=== Building tee_enclave_compute_test ==="
make $MAKE_FLAGS CORE_FILES=tee_enclave_compute_test OUT=tee_compute clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_enclave_compute_test OUT=tee_compute

echo "=== Building tee_color_switch_test ==="
make $MAKE_FLAGS CORE_FILES=tee_color_switch_test OUT=tee_color_switch clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_color_switch_test OUT=tee_color_switch

echo "=== Building tee_cinvoke_pressure_test ==="
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_pressure_test OUT=tee_pressure clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_pressure_test OUT=tee_pressure

echo "=== Building tee_ld_after_cinvoke_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ld_after_cinvoke_test OUT=tee_ld_after clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ld_after_cinvoke_test OUT=tee_ld_after

echo "=== Building tee_max_cam_entries_test ==="
make $MAKE_FLAGS CORE_FILES=tee_max_cam_entries_test OUT=tee_max_cam clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_max_cam_entries_test OUT=tee_max_cam

echo "=== Building tee_enclave_branch_test ==="
make $MAKE_FLAGS CORE_FILES=tee_enclave_branch_test OUT=tee_branch clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_enclave_branch_test OUT=tee_branch

echo "=== Building tee_mmode_cam_bypass_test ==="
make $MAKE_FLAGS CORE_FILES=tee_mmode_cam_bypass_test OUT=tee_mmode_bypass clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_mmode_cam_bypass_test OUT=tee_mmode_bypass

echo "=== Building tee_heavy_mem_enclave_test ==="
make $MAKE_FLAGS CORE_FILES=tee_heavy_mem_enclave_test OUT=tee_heavy_mem clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_heavy_mem_enclave_test OUT=tee_heavy_mem

echo "=== Building tee_cinvoke_redirect_stress_test ==="
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_redirect_stress_test OUT=tee_redirect_stress clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_redirect_stress_test OUT=tee_redirect_stress

echo "=== Building tee_ocall_loop_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ocall_loop_test OUT=tee_ocall_loop clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ocall_loop_test OUT=tee_ocall_loop

echo "=== Building tee_store_burst_test ==="
make $MAKE_FLAGS CORE_FILES=tee_store_burst_test OUT=tee_store_burst clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_store_burst_test OUT=tee_store_burst

echo "=== Building tee_mixed_size_access_test ==="
make $MAKE_FLAGS CORE_FILES=tee_mixed_size_access_test OUT=tee_mixed_access clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_mixed_size_access_test OUT=tee_mixed_access

echo "=== Building tee_epoch_exhaust_test ==="
make $MAKE_FLAGS CORE_FILES=tee_epoch_exhaust_test OUT=tee_epoch_exhaust clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_epoch_exhaust_test OUT=tee_epoch_exhaust

echo "=== Building tee_cinvoke_after_branch_test ==="
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_after_branch_test OUT=tee_after_branch clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_cinvoke_after_branch_test OUT=tee_after_branch

echo ""
echo "All builds complete. ELFs:"
ls -la tmp_bin/tee_*.elf 2>/dev/null || echo "(check output directory)"

echo "=== Building tee_cjalr_link_test ==="
make $MAKE_FLAGS CORE_FILES=tee_cjalr_link_test OUT=tee_cjalr_link clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_cjalr_link_test OUT=tee_cjalr_link

echo "=== Building tee_multi_enclave_test ==="
make $MAKE_FLAGS CORE_FILES=tee_multi_enclave_test OUT=tee_multi_enclave clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_multi_enclave_test OUT=tee_multi_enclave

echo "=== Building tee_transition_cycles_test ==="
make $MAKE_FLAGS CORE_FILES=tee_transition_cycles_test OUT=tee_transition_cycles clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_transition_cycles_test OUT=tee_transition_cycles

echo "=== Building tee_umode_confinement_test ==="
make $MAKE_FLAGS CORE_FILES=tee_umode_confinement_test OUT=tee_umode_conf clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_umode_confinement_test OUT=tee_umode_conf

echo "=== Building tee_smode_confinement_test ==="
make $MAKE_FLAGS CORE_FILES=tee_smode_confinement_test OUT=tee_smode_conf clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_smode_confinement_test OUT=tee_smode_conf

echo "=== Building tee_ham_active_cost_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_test OUT=tee_ham_active_cost clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_test OUT=tee_ham_active_cost

echo "=== Building tee_ham_active_cost_ld_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_ld_test OUT=tee_ham_active_cost_ld clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_ld_test OUT=tee_ham_active_cost_ld

echo "=== Building tee_ham_active_cost_st_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_st_test OUT=tee_ham_active_cost_st clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_st_test OUT=tee_ham_active_cost_st

echo "=== Building tee_ham_active_cost_sp_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_sp_test OUT=tee_ham_active_cost_sp clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_sp_test OUT=tee_ham_active_cost_sp

echo "=== Building tee_ham_active_cost_eo_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_eo_test OUT=tee_ham_active_cost_eo clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_eo_test OUT=tee_ham_active_cost_eo

echo "=== Building tee_ham_active_cost_cc_test ==="
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_cc_test OUT=tee_ham_active_cost_cc clean 2>/dev/null || true
make $MAKE_FLAGS CORE_FILES=tee_ham_active_cost_cc_test OUT=tee_ham_active_cost_cc
