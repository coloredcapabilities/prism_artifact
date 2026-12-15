/*
 * tee_rapid_reentry_test.c — Stress cinvoke→texit→cinvoke rapid re-entry.
 *
 * Tests the OOO pipeline under rapid activate/deactivate cycling.
 * The commit stage must cleanly handle:
 *   - deactivateColor from texit
 *   - activateColor from next cinvoke
 *   - No stale CAM state between entries
 *
 * Does 16 rapid cinvoke→texit round-trips, verifying the enclave
 * increments a counter each time.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_rapid_reentry_test OUT=tee_rapid
 *
 * tohost = 1: PASS (16 round-trips completed)
 * tohost = 5: FAIL (enclave counter mismatch)
 * tohost = 7: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE     3
#define NUM_ENTRIES  16

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

volatile uint64_t enclave_counter = 0;

/*
 * Enclave code: increments enclave_counter via DDC, then texit.
 * Uses DDC (uncolored) to write the counter so M-mode bypass allows it.
 */
__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_rapid(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, enclave_counter \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "cld   a3, 0(ca0)           \n"
        "addi  a3, a3, 1            \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_rapid_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_rapid;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_rapid_end;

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

    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) {
        tohost = 7;
        while(1);
    }

    for (int i = 0; i < NUM_ENTRIES; i++) {
        __asm__ volatile(
            "cllc    ca2, 1f      \n"
            "cinvoke %0, %1       \n"
            "1:                   \n"
            :: "C"(code_cap), "C"(data_cap)
            : "ra", "a0", "a1", "a2", "a3", "memory"
        );
    }

    if (enclave_counter != NUM_ENTRIES) {
        tohost = 5;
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
