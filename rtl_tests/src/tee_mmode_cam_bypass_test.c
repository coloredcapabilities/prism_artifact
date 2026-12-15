/*
 * tee_mmode_cam_bypass_test.c — Verify M-mode bypasses CAM check.
 *
 * Tests the prv_reg == prvM bypass in CsrFile.bsv. When a CAM entry is
 * manually set to active+valid, M-mode should still be able to load/store
 * the protected region using a non-TEE (otype 0) capability.
 *
 * Without the bypass, M-mode access to an active CAM region with wrong
 * color would hang or trap the hardware.
 *
 * Steps:
 *   1. Write known data to a buffer
 *   2. Program CAM entry covering that buffer (valid + active)
 *   3. M-mode reads the buffer (otype-0 cap → accessColor=0 ≠ CAM color)
 *   4. Verify read returns correct data (proves bypass works)
 *   5. M-mode writes to the buffer while CAM is active
 *   6. Read back and verify write succeeded
 *   7. Deactivate CAM, re-read to confirm
 *
 * Build:
 *   make PORT_DIR=riscv-bare-metal GFE_TARGET=P3 CHERI=1 TOOLCHAIN=LLVM \
 *        CORE_FILES=tee_mmode_cam_bypass_test OUT=tee_mmode_bypass
 *
 * tohost = 1: PASS
 * tohost = 3: FAIL (M-mode read while CAM active returned wrong value)
 * tohost = 5: FAIL (M-mode write while CAM active didn't persist)
 * tohost = 7: FAIL (post-deactivation read failed)
 * tohost = 9: FAIL (CAM CSR readback mismatch)
 */

#include <stdint.h>
#include <cheriintrin.h>
/* Hue lives in the top id_width bits of the 21-bit otype: with the default
 * id_width=6 the hue h is encoded as otype h<<15 (pvt_idx 0). HAM colour CSRs
 * take the bare hue. */
#define TEE_OTYPE_OF(h) (((uint64_t)(h)) << 15)

#define TEE_OTYPE 10

extern volatile uint64_t tohost;

static inline void csrw_tee_cam_idx(uint64_t v)   { __asm__ volatile("csrw 0x393, %0" :: "r"(v)); }
static inline void csrw_tee_cam_base(uint64_t v)  { __asm__ volatile("csrw 0x394, %0" :: "r"(v)); }
static inline void csrw_tee_cam_top(uint64_t v)   { __asm__ volatile("csrw 0x395, %0" :: "r"(v)); }
static inline void csrw_tee_cam_color(uint64_t v) { __asm__ volatile("csrw 0x396, %0" :: "r"(v)); }
static inline uint64_t csrr_tee_cam_color(void) {
    uint64_t v; __asm__ volatile("csrr %0, 0x396" : "=r"(v)); return v;
}

/* Buffer in TEE-protected region (4KB aligned, 4KB size) */
__attribute__((aligned(4096)))
volatile uint64_t tee_buffer[512];

__attribute__((optnone))
int main(int argc __attribute__((unused)), char **argv __attribute__((unused)))
{
    uint64_t buf_base = (uint64_t)(uintptr_t)&tee_buffer[0];
    uint64_t buf_top  = buf_base + sizeof(tee_buffer);

    /* Step 1: Write known data before CAM activation */
    tee_buffer[0] = 0xDEADBEEF;
    tee_buffer[1] = 0xCAFEBABE;
    tee_buffer[2] = 0x12345678;
    tee_buffer[3] = 0xA5A5A5A5;

    /* Step 2: Program CAM entry as valid AND active (bit 17 + bit 16) */
    csrw_tee_cam_idx(0);
    csrw_tee_cam_base(buf_base);
    csrw_tee_cam_top(buf_top);
    uint64_t color_val = ((uint64_t)1 << 17) | ((uint64_t)1 << 16) | TEE_OTYPE;
    csrw_tee_cam_color(color_val);

    /* Verify CSR write */
    uint64_t rb = csrr_tee_cam_color();
    if (rb != color_val) {
        tohost = 9;
        while(1);
    }

    /* Step 3: M-mode read — using normal pointer (otype 0 DDC-relative access)
     * If M-mode bypass works, this read goes through despite active CAM + wrong color */
    uint64_t val0 = tee_buffer[0];
    uint64_t val1 = tee_buffer[1];
    uint64_t val2 = tee_buffer[2];
    uint64_t val3 = tee_buffer[3];

    if (val0 != 0xDEADBEEF || val1 != 0xCAFEBABE ||
        val2 != 0x12345678 || val3 != 0xA5A5A5A5) {
        tohost = 3;
        while(1);
    }

    /* Step 5: M-mode write while CAM is active */
    tee_buffer[4] = 0x11111111;
    tee_buffer[5] = 0x22222222;
    tee_buffer[6] = 0x33333333;
    tee_buffer[7] = 0x44444444;

    /* Step 6: Read back and verify */
    if (tee_buffer[4] != 0x11111111 || tee_buffer[5] != 0x22222222 ||
        tee_buffer[6] != 0x33333333 || tee_buffer[7] != 0x44444444) {
        tohost = 5;
        while(1);
    }

    /* Step 7: Deactivate CAM (clear active bit, keep valid) */
    csrw_tee_cam_idx(0);
    uint64_t deact = ((uint64_t)1 << 16) | TEE_OTYPE; /* valid=1, active=0 */
    csrw_tee_cam_color(deact);

    /* Read again to confirm data still correct */
    if (tee_buffer[0] != 0xDEADBEEF || tee_buffer[4] != 0x11111111) {
        tohost = 7;
        while(1);
    }

    tohost = 1;
    while(1);
    return 0;
}
