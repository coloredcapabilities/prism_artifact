/*
 * tee_store_burst_test.c — Enclave does burst of stores then texit.
 *
 * Stresses the LSQ/store-buffer interaction with TEE color deactivation.
 * When texit commits and deactivates the CAM, pending stores in the
 * store buffer still need to drain to memory with the correct color.
 *
 * The enclave writes 32 sequential values via TEE-colored cap, then
 * immediately texit. Main verifies all 32 values persisted.
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_store_burst_test OUT=tee_store_burst
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (store didn't persist — index in scratch[0])
 * tohost = 9: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 5
#define NSTORES   32

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

/* 8KB region: 4K code + 4K data */
__attribute__((aligned(8192), naked, section(".tee_enclave")))
void tee_enclave_stores(void)
{
    __asm__ volatile(
        /* ca0 = TEE-colored ptr to data area (base + 4096) */
        "cllc  ca3, tee_enclave_stores  \n"
        "cgetaddr a4, ca3               \n"
        "li    a3, 4096                 \n"
        "add   a4, a4, a3              \n"
        "csetaddr ca0, c31, a4          \n"

        /* Burst of 32 stores: buf[i] = i*0x1111 + 0xAA00 */
        "li    a1, 0                    \n"
        "li    t1, 32                   \n"
        "li    a5, 0x1111               \n"
        "li    a6, 0xAA00               \n"
        "100:                           \n"
        "mul   a3, a1, a5              \n"
        "add   a3, a3, a6              \n"
        "slli  a7, a1, 3               \n"
        "add   a7, a7, a4              \n"
        "csetaddr ct2, c31, a7          \n"
        "csd   a3, 0(ct2)              \n"
        "addi  a1, a1, 1               \n"
        "blt   a1, t1, 100b            \n"

        /* texit immediately after stores (LSQ pressure) */
        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_stores_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_stores;
    uint64_t enclave_top  = enclave_base + 8192;

    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(enclave_base);
    csrw_tee_cam_top(enclave_top);
    csrw_tee_cam_color(((uint64_t)1 << 16) | TEE_OTYPE);

#if __CHERI__
    void *__capability pcc = __builtin_cheri_program_counter_get();
    void *__capability code_cap = __builtin_cheri_address_set(pcc, enclave_base);
    code_cap = __builtin_cheri_bounds_set(code_cap, 8192);
    code_cap = __builtin_cheri_cc_set_type(code_cap, TEE_OTYPE_OF(TEE_OTYPE));

    void *__capability ddc = __builtin_cheri_global_data_get();
    void *__capability data_cap = __builtin_cheri_address_set(ddc, enclave_base);
    data_cap = __builtin_cheri_bounds_set(data_cap, 8192);
    data_cap = __builtin_cheri_perms_and(data_cap, ~(uint64_t)0x2);
    data_cap = __builtin_cheri_cc_set_type(data_cap, TEE_OTYPE_OF(TEE_OTYPE));

    if (!__builtin_cheri_tag_get(code_cap) || !__builtin_cheri_tag_get(data_cap)) {
        tohost = 9;
        while(1);
    }

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "memory"
    );

    /* Verify all 32 stores persisted (M-mode access to CAM region) */
    volatile uint64_t *data_area = (volatile uint64_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 4096);
    for (int i = 0; i < NSTORES; i++) {
        uint64_t expected = (uint64_t)i * 0x1111 + 0xAA00;
        if (data_area[i] != expected) {
            tohost = 3;
            while(1);
        }
    }

    tohost = 1;
    while(1);
#else
    tohost = 1;
    while(1);
#endif
    return 0;
}
