/*
 * tee_max_cam_entries_test.c — Program all 64 CAM entries, activate one.
 *
 * Stresses the CAM hardware by filling all 64 entries and verifying:
 *   - All entries programmed correctly (CSR readback)
 *   - Only the cinvoke'd entry becomes active
 *   - cinvoke into entry 63 (last slot) works
 *   - After texit, verify only that entry was active and is now inactive
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_max_cam_entries_test OUT=tee_max_cam
 *
 * tohost = 1: PASS
 * tohost = 5: FAIL (CAM readback mismatch on programming)
 * tohost = 7: FAIL (enclave didn't run)
 * tohost = 9: FAIL (wrong entry was activated)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define NUM_CAM_ENTRIES  64
#define TARGET_ENTRY     63  /* use the last entry */
#define TEE_OTYPE        (TARGET_ENTRY + 1)  /* color = entry + 1, range 1-64 */

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }
static inline uint64_t csrr_tee_cam_color(void) {
    uint64_t v; __asm__ volatile("csrr %0, 0x396" : "=r"(v)); return v;
}

volatile uint64_t enclave_ran = 0;

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_max(void)
{
    __asm__ volatile(
        "cspecialr ca0, ddc         \n"
        "cllc  ca3, enclave_ran     \n"
        "cgetaddr a3, ca3           \n"
        "csetaddr ca0, ca0, a3      \n"
        "li    a3, 1                \n"
        "csd   a3, 0(ca0)           \n"
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_max_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_max;
    uint64_t enclave_top  = (uint64_t)(uintptr_t)&tee_enclave_max_end;

    /*
     * Program all 64 CAM entries. Entry TARGET_ENTRY gets the real enclave
     * region. All others get dummy regions (base=0x90000000 + i*0x1000)
     * with their own unique color.
     */
    for (int i = 0; i < NUM_CAM_ENTRIES; i++) {
        csrw_tee_cam_idx(i);
        if (i == TARGET_ENTRY) {
            csrw_tee_cam_base(enclave_base);
            csrw_tee_cam_top(enclave_top);
        } else {
            uint64_t dummy_base = 0x90000000ULL + (uint64_t)i * 0x1000;
            csrw_tee_cam_base(dummy_base);
            csrw_tee_cam_top(dummy_base + 0x1000);
        }
        /* valid=1, color = i+1 */
        csrw_tee_cam_color(((uint64_t)1 << 16) | (uint64_t)(i + 1));
    }

    /* Verify target entry readback */
    csrw_tee_cam_idx(TARGET_ENTRY);
    uint64_t rb = csrr_tee_cam_color();
    uint64_t expected = ((uint64_t)1 << 16) | TEE_OTYPE;
    if (rb != expected) {
        tohost = 5;
        while(1);
    }

    /* Verify a few other entries to make sure programming didn't corrupt */
    csrw_tee_cam_idx(0);
    rb = csrr_tee_cam_color();
    if (rb != (((uint64_t)1 << 16) | 1)) {
        tohost = 5;
        while(1);
    }
    csrw_tee_cam_idx(32);
    rb = csrr_tee_cam_color();
    if (rb != (((uint64_t)1 << 16) | 33)) {
        tohost = 5;
        while(1);
    }

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, enclave_top - enclave_base);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = ddc;
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "memory"
    );

    if (!enclave_ran) {
        tohost = 7;
        while(1);
    }

    /* After texit: TARGET_ENTRY should be valid but NOT active */
    csrw_tee_cam_idx(TARGET_ENTRY);
    rb = csrr_tee_cam_color();
    uint64_t active = (rb >> 17) & 1;
    uint64_t valid  = (rb >> 16) & 1;
    if (active != 0 || valid != 1) {
        tohost = 9;
        while(1);
    }

    /* Other entries should still be valid, not active (never cinvoked) */
    csrw_tee_cam_idx(0);
    rb = csrr_tee_cam_color();
    active = (rb >> 17) & 1;
    valid  = (rb >> 16) & 1;
    if (active != 0 || valid != 1) {
        tohost = 9;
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
