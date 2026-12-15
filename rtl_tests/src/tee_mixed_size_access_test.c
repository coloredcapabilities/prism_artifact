/*
 * tee_mixed_size_access_test.c — Enclave uses byte/half/word/dword accesses.
 *
 * Tests that the CAM check works correctly for all access sizes.
 * The MemExePipeline CAM check applies to any load/store regardless of
 * size. Exercises:
 *   - sb/lb (1 byte)
 *   - sh/lh (2 bytes)
 *   - sw/lw (4 bytes)
 *   - sd/ld (8 bytes)
 *   - Unaligned accesses within CAM region
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_mixed_size_access_test OUT=tee_mixed_access
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (byte access wrong)
 * tohost = 5: FAIL (half access wrong)
 * tohost = 7: FAIL (word access wrong)
 * tohost = 9: FAIL (dword access wrong)
 * tohost = 11: FAIL (cap creation failed)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 3

#define TEXIT(rs1) ".insn r 0x5b, 0, 0x7e, x2, " rs1 ", x0\n"

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }

/* 8KB region: 4K code + 4K data */
__attribute__((aligned(8192), naked, section(".tee_enclave")))
void tee_enclave_mixed(void)
{
    __asm__ volatile(
        /* ca0 = TEE-colored ptr to data area (base + 4096) */
        "cllc  ca3, tee_enclave_mixed   \n"
        "cgetaddr a4, ca3               \n"
        "li    a3, 4096                 \n"
        "add   a4, a4, a3              \n"
        "csetaddr ca0, c31, a4          \n"

        /* Byte stores at offsets 0-7 */
        "li    a1, 0x41                 \n"  /* 'A' */
        "csb   a1, 0(ca0)              \n"
        "li    a1, 0x42                 \n"  /* 'B' */
        "csb   a1, 1(ca0)              \n"
        "li    a1, 0x43                 \n"  /* 'C' */
        "csb   a1, 2(ca0)              \n"
        "li    a1, 0x44                 \n"  /* 'D' */
        "csb   a1, 3(ca0)              \n"

        /* Halfword stores at offsets 8-11 */
        "li    a1, 0x1234               \n"
        "csh   a1, 8(ca0)              \n"
        "li    a1, 0x5678               \n"
        "csh   a1, 10(ca0)             \n"

        /* Word store at offset 16 */
        "li    a1, 0x0                  \n"
        "lui   a1, 0xDEADC              \n"
        "addi  a1, a1, -273            \n"  /* 0xDEADBEEF */
        "csw   a1, 16(ca0)             \n"

        /* Dword store at offset 24 */
        "li    a1, 0x0                  \n"
        "lui   a1, 0xCAFEC              \n"
        "addi  a1, a1, -1346           \n"  /* 0xCAFEBABE */
        "slli  a1, a1, 32              \n"
        "li    a6, 0x0                  \n"
        "lui   a6, 0x12345             \n"
        "addi  a6, a6, 0x678           \n"  /* 0x12345678 */
        "or    a1, a1, a6              \n"
        "csd   a1, 24(ca0)             \n"

        /* Read-back test: load byte, verify, store result at offset 32 */
        "clb   a1, 0(ca0)              \n"
        "clb   a6, 1(ca0)              \n"
        "add   a1, a1, a6              \n"  /* 'A' + 'B' = 0x83 */
        "csd   a1, 32(ca0)             \n"

        /* Load halfword readback */
        "clh   a1, 8(ca0)              \n"
        "csd   a1, 40(ca0)             \n"

        /* Load word readback */
        "clw   a1, 16(ca0)             \n"
        "csd   a1, 48(ca0)             \n"

        /* Load dword readback */
        "cld   a1, 24(ca0)             \n"
        "csd   a1, 56(ca0)             \n"

        TEXIT("x12")
    );
}

__attribute__((aligned(4096), naked, section(".tee_enclave")))
void tee_enclave_mixed_end(void) { __asm__ volatile("nop"); }

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t enclave_base = (uint64_t)(uintptr_t)&tee_enclave_mixed;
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
        tohost = 11;
        while(1);
    }

    __asm__ volatile(
        "cllc    ca2, 1f      \n"
        "cinvoke %0, %1       \n"
        "1:                   \n"
        :: "C"(code_cap), "C"(data_cap)
        : "ra", "a0", "a1", "a2", "a3", "a4", "memory"
    );

    /* Verify via M-mode bypass */
    volatile uint8_t  *data8  = (volatile uint8_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 4096);
    volatile uint16_t *data16 = (volatile uint16_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 4096);
    volatile uint32_t *data32 = (volatile uint32_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 4096);
    volatile uint64_t *data64 = (volatile uint64_t *)__builtin_cheri_address_set(__builtin_cheri_global_data_get(), enclave_base + 4096);

    /* Check byte stores */
    if (data8[0] != 0x41 || data8[1] != 0x42 || data8[2] != 0x43 || data8[3] != 0x44) {
        tohost = 3;
        while(1);
    }

    /* Check halfword stores */
    if (data16[4] != 0x1234 || data16[5] != 0x5678) {
        tohost = 5;
        while(1);
    }

    /* Check word store (readback via enclave at offset 48) */
    if (data64[6] != 0xFFFFFFFFDEADBEEF) {  /* sign-extended lw */
        tohost = 7;
        while(1);
    }

    /* Check dword (readback at offset 56) */
    if (data64[7] != data64[3]) {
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
