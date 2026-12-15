/*
 * enclave_pvt.h — Per-enclave Private Validity Table (temporal safety)
 *
 * Otype encoding (bit-field):
 *   bits[20:15] = tee_id (6 bits, values 1–63)
 *   bits[14:0]  = pvt_idx (15 bits, 0=plain, >0=temporal)
 *
 *   otype = (tee_id << 15) | pvt_idx
 *
 * PVT is a bitmap, zeroed by the HMM at creation: bit (pvt_idx-1) = 0 means
 * the slot is live (or never used), 1 means it was freed (dead). On free the
 * bit is set → any capability still carrying that otype is dead. Hardware
 * checks the bit on every load/store through a temporal otype.
 */

#ifndef ENCLAVE_PVT_H
#define ENCLAVE_PVT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* PVT configuration.
 * The runtime otype layout can be read from CSR 0xCC1 (U-mode read-only
 * alias of M-mode CSR 0x39A / TEE_ID_WIDTH; the same CSR libc's allocator
 * reads). The HMM programs the width at boot; reading it here avoids a
 * hardcoded shift.
 *
 * Layout: 21-bit otype = [tee_id (top W bits) | pvt_idx (low 21-W bits)]
 *   pvt_tee_id_shift() returns (21 - W)
 *   pvt_idx_mask()     returns (1 << (21-W)) - 1
 */
#define CSR_TEE_ID_WIDTH_U  0xCC1
#define TEE_OTYPE_BITS      21

/* Runtime CSR read for the ID width. Off by default (the default width 6 is
 * what the HMM programs); a core without CSR 0xCC1 would trap the U-mode
 * read. Set ENABLE_TEE_WIDTH_CSR=1 in CFLAGS to read it on QEMU/Toooba. */
#ifndef ENABLE_TEE_WIDTH_CSR
#define ENABLE_TEE_WIDTH_CSR 0
#endif

static inline uint32_t pvt_tee_id_width(void) {
#if ENABLE_TEE_WIDTH_CSR
    uint64_t w;
    __asm__ volatile ("csrr %0, %1" : "=r"(w) : "n"(CSR_TEE_ID_WIDTH_U));
    return (uint32_t)(w ? w : 6);
#else
    return 6;  /* default width; matches BBL's tee_color_init */
#endif
}

static inline uint32_t pvt_tee_id_shift(void) {
    return TEE_OTYPE_BITS - pvt_tee_id_width();
}

static inline uint64_t pvt_idx_mask(void) {
    return (1UL << pvt_tee_id_shift()) - 1;
}

/* Legacy compile-time constants — kept for callers that need integer
 * literals. Match the default width=6 layout. Runtime code MUST prefer
 * the pvt_tee_id_shift() / pvt_idx_mask() accessors. */
#define PVT_TEE_ID_SHIFT  15
#define PVT_IDX_MASK      0x7FFF    /* 15 bits */

/* PVT_MAX_OTYPES is the MAXIMUM number of temporal slots an enclave can have
 * and fixes the bitmap byte-size reserved at the end of the enclave region.
 * This MUST match BBL's reservation (pvt_bitmap_sz in tee_create). The actual
 * live slot count is chosen per-enclave at creation (tic_pvt_slots, or the
 * TEE_PVT_SLOTS environment variable in the host) and read at runtime by
 * tee_pvt_init from the 8-byte header the HMM writes just below the bitmap
 * (CSR 0x399 holds the same value but is M-mode-only); it never exceeds this
 * maximum.
 *
 * Set to the full 15-bit pvt_idx space: pvt_idx ∈ [1, 32767] (0 = non-temporal),
 * so 32767 slots. Bitmap = ceil(32767/8) = 4096 bytes. */
#define PVT_MAX_OTYPES    32767     /* max temporal slots per enclave (full 15-bit) */
#define PVT_BITMAP_SIZE   ((PVT_MAX_OTYPES + 7) / 8)  /* 4096 bytes */
/* 8-byte header immediately below the bitmap: BBL writes the live slot count
 * here so the U-mode enclave can read it (CSR 0x399 is M-mode-only). MUST
 * match PVT_HDR_SIZE in BBL's tee_color.h. */
#define PVT_HDR_SIZE      8

/*
 * tee_pvt_init — locate the PVT bitmap (via the enclave-wide data cap and
 * the bitmap VA the HMM published in the SSA) and read the live slot count.
 * The bitmap itself was zeroed by the HMM at creation. Called lazily by the
 * allocator hooks; calling it explicitly is optional.
 */
void tee_pvt_init(void);

/*
 * tee_malloc_temporal — allocate memory with temporal safety.
 *
 * Returns a capability with temporal otype (pvt_idx > 0).
 * Hardware checks PVT on every load/store — no software deref needed.
 * Returns NULL if out of temporal otypes or out of heap memory.
 */
void *tee_malloc_temporal(size_t size);

/*
 * tee_free_temporal — free a temporally-protected allocation.
 *
 * Sets the PVT bit → otype is now dead.
 * Any stale copy of this cap can never be dereferenced again.
 */
void tee_free_temporal(void *ptr);

/*
 * tee_deref — software PVT check (debug/fallback).
 *
 * In hardware mode, temporal caps are directly dereferenceable.
 * This function provides explicit software checking.
 * Returns the pointer if live, NULL if revoked.
 */
void *tee_deref(void *ptr);

/*
 * tee_pvt_is_live — query whether a temporal slot is still valid.
 * temporal_idx is the 0-based bitmap bit (pvt_idx - 1).
 */
int tee_pvt_is_live(uint32_t temporal_idx);

/*
 * tee_pvt_active_count — return number of active allocations.
 */
uint32_t tee_pvt_active_count(void);
/* Measurement helpers: peak simultaneously-live tracked allocations so far,
 * and the number of allocations that fell back to an untracked capability. */
void     tee_pvt_report(void);
uint32_t tee_pvt_peak_count(void);
uint32_t tee_pvt_untracked_count(void);
uint32_t tee_pvt_total_alloc_count(void);   /* cumulative tracked allocations */
uint32_t tee_pvt_total_free_count(void);    /* cumulative slot frees (revocations) */

/*
 * pvt_alloc_slot — hand out a live PVT slot (bitmap bit pvt_idx-1 == 0):
 * a fresh monotonic index while any remain, otherwise one reclaimed by the
 * revocation sweep. The bitmap is the only state (no per-slot metadata;
 * raw_ptr/size are unused). Returns pvt_idx (1-based), or 0 if exhausted.
 */
uint32_t pvt_alloc_slot(void *raw_ptr, size_t size);

/*
 * pvt_free_slot — revoke the cap's slot: SET the dead bit (pvt_idx-1) and
 * fence, so every capability still carrying that otype faults from now on.
 * Returns the cap re-typed to the enclave base otype (for passing to free()),
 * or NULL if ptr is not one of our live temporal caps (e.g. a double free).
 */
void *pvt_free_slot(void *ptr);

/*
 * pvt_set_otype — apply temporal otype to a capability.
 * otype = (tee_id << 15) | pvt_idx
 */
void *pvt_set_otype(void *cap, uint32_t pvt_idx);

/*
 * pvt_strip_otype — re-type a cap back to the enclave base otype (pvt_idx=0)
 * using the runtime tee_id width. Inverse of pvt_set_otype's field split.
 */
void *pvt_strip_otype(void *cap);

/*
 * pvt_is_temporal_cap — 1 if ptr carries one of our temporal otypes
 * (this enclave's tee_id with pvt_idx > 0), else 0. Lets the free path tell a
 * temporal allocation (route to pvt_free_slot) from a plain one (raw free).
 */
int pvt_is_temporal_cap(void *ptr);

#ifdef __cplusplus
}
#endif

#endif /* ENCLAVE_PVT_H */
