/*
 * tee_cinvoke_pressure_test.c — Pipeline pressure: ALU work BEFORE cinvoke.
 *
 * Stresses the OOO pipeline by filling it with ALU instructions immediately
 * before cinvoke. This tests whether the serialization logic (suppress ALU
 * redirect, defer to commit) handles the case where many instructions are
 * in-flight when cinvoke reaches the ALU pipe.
 *
 * The instructions before cinvoke will be in various pipeline stages when
 * cinvoke commits. killAll must squash them cleanly.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_cinvoke_pressure_test OUT=tee_pressure
 *
 * tohost = 1: PASS
 * tohost = 5: FAIL (wrong enclave result)
 * tohost = 7: FAIL (enclave didn't complete)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 9

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t result_val = 0;

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_pressure(void)
{
    __asm__ volatile(
        /* Write 0x42 to result_val to prove we ran */
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, result_val      \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "li    a3, 0x42             \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_pressure_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_pressure;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_pressure_end;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enclave_top - enclave_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = ddc;
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    /*
     * Fill pipeline with ALU ops, then cinvoke.
     * These NOPs and ADDs will be in-flight when cinvoke hits ALU.
     * After cinvoke commits + killAll, they get squashed.
     * Tests: No stale ALU results corrupt enclave state.
     */
    __asm__ volatile(
        /* 20 ALU ops to fill the pipeline with in-flight instructions.
         * These use t0-t6 which are caller-saved and won't be needed. */
        "li    t0, 1                \n"
        "li    t1, 2                \n"
        "add   t2, t0, t1           \n"
        "add   t3, t2, t0           \n"
        "add   t4, t3, t1           \n"
        "add   t5, t4, t2           \n"
        "add   t6, t5, t3           \n"
        "add   t0, t6, t4           \n"
        "add   t1, t0, t5           \n"
        "add   t2, t1, t6           \n"
        "add   t3, t2, t0           \n"
        "add   t4, t3, t1           \n"
        "add   t5, t4, t2           \n"
        "add   t6, t5, t3           \n"
        "add   t0, t6, t4           \n"
        "add   t1, t0, t5           \n"
        "add   t2, t1, t6           \n"
        "add   t3, t2, t0           \n"
        "add   t4, t3, t1           \n"
        "add   t5, t4, t2           \n"
        /* Now cinvoke — pipeline should be full of the above ALU ops */
        "cllc    ca2, 1f            \n"
        "cinvoke %0, %1             \n"
        "1:                         \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3",
          "t0", "t1", "t2", "t3", "t4", "t5", "t6", "memory"
    );

    if (result_val != 0x42) {
        if (result_val == 0)
            tohost = 7;  /* enclave didn't run */
        else
            tohost = 5;  /* wrong value */
        while(1);
    }

    tohost = 1;
    while(1);
#else
    tohost = 1;
    while(1);
#endif
    return 0;
}
