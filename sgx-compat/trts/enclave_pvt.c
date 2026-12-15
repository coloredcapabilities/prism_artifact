/*
 * enclave_pvt.c — Private Validity Table implementation (temporal safety)
 *
 * Otype encoding:
 *   otype = (tee_id << 15) | pvt_idx
 *   tee_id ∈ [1,63], pvt_idx > 0 for temporal caps
 *
 * Hardware checks:
 *   1. Extract tee_id = otype >> 15 → CAM check (spatial)
 *   2. Extract pvt_idx = otype & 0x7FFF → if > 0, PVT check (temporal)
 *
 * PVT bitmap bit (pvt_idx - 1): 0=live, 1=dead (revoked).
 */

#include "enclave_pvt.h"
#include "enclave_malloc.h"
#include <stdint.h>
#include <stddef.h>

/*
 * PVT bitmap — the last PVT_BITMAP_SIZE bytes of the enclave region, zeroed
 * by the HMM at creation. The hardware temporal check (QEMU model and RTL)
 * reads the same bytes this code writes.
 */
static volatile uint8_t *pvt_ptr = NULL;

/* Enclave-wide data cap (base=region start, len=region size), captured at
 * init from the SSA slot. Used by the revocation sweep to reach every byte
 * of the enclave region. */
static void *pvt_enclave_cap = NULL;

/* Number of temporal slots this enclave supports (from BBL, ≤ PVT_MAX_OTYPES). */
static uint32_t pvt_slot_count = PVT_MAX_OTYPES;

/* Temporal-safety allocation model (bitmap-only, no per-slot metadata):
 *
 *  - Tags are MONOTONIC: alloc hands out pvt_high_water++ until the tag space
 *    is exhausted; free only sets the dead bit. While fresh tags remain, a
 *    dangling cap's tag stays dead forever, so use-after-free always traps and
 *    can never alias a newer allocation.
 *
 *  - On exhaustion we RECLAIM dead slots for reuse, but only after a batch
 *    revocation sweep (pvt_sweep) has cleared every memory-resident cap that
 *    still references a dead slot. A single sweep makes ALL currently-dead
 *    slots safe at once, so it snapshots them into pvt_free_list and hands them
 *    out one-by-one WITHOUT re-sweeping until the list drains. Slots freed
 *    *after* a sweep are intentionally not in the list (their stale caps were
 *    not cleared, so they are not yet safe to reuse); the next sweep collects
 *    them. This bounds sweeps to one per ~slot_count allocations — the sweep
 *    cost is amortized, not paid per free. */
static uint32_t pvt_high_water = 0;
static uint32_t pvt_active = 0;
/* Measurement: peak simultaneously-live tracked allocations, and how many
 * allocations fell back to an untracked (plain hue) capability because the
 * slot space was exhausted. Reported through __pvt_debug each time the peak
 * crosses a 256-slot boundary, and exact via tee_pvt_peak_count(). */
static uint32_t pvt_active_peak = 0;
static uint32_t pvt_untracked_allocs = 0;
/* Cumulative counters for measurement: tracked slot allocations, slot frees
 * (= revocations of a temporal identifier) and caps cleared by sweeps. */
static uint32_t pvt_total_allocs = 0;
static uint32_t pvt_total_frees  = 0;
static unsigned long pvt_dbg_revoked_total = 0;
static uint32_t pvt_peak_reported = 0;

/* Reclaim free-list: slot indices proven safe by the most recent sweep. */
static uint16_t pvt_free_list[PVT_MAX_OTYPES];
static uint32_t pvt_free_n = 0;

/* Frees since the last sweep. A sweep can only reclaim slots that were freed
 * since it last ran, so if this is 0 there is nothing new to find — skip the
 * (expensive, O(region)) sweep. Prevents re-sweeping on every allocation when
 * the live set stays near capacity. */
static uint32_t pvt_freed_since_sweep = 0;

static int pvt_initialized = 0;

/* ---- Bitmap helpers ----
 * Convention: bit=0 → live (or free slot), bit=1 → revoked/dead */

/*
 * pvt_sync — order a just-written validity bit before any later access that
 * the hardware temporal check must see it for. A FENCE is enough on the
 * out-of-order core: the PVT bit is fetched through the ordinary memory
 * pipeline when a temporal capability is dereferenced, so the fence only has
 * to make the bitmap store globally visible before the next such access.
 */
static inline void pvt_sync(void)
{
    __asm__ volatile ("fence" ::: "memory");
}

static inline void pvt_mark_dead(uint32_t idx)
{
    /* Free path: the fence is mandatory for SECURITY. Without it the ObjId TLB
     * keeps the cached "live" bit and a use-after-free would not fault. */
    pvt_ptr[idx / 8] |= (uint8_t)(1U << (idx % 8));
    pvt_sync();
}

/* Clear the dead bit (mark live) WITHOUT fencing. Used only on paths that do
 * not need a fence: a fresh (never-used) high-water slot's bit has been 0 since
 * BBL zeroed the bitmap, and reclaimed slots have their bit cleared+fenced in
 * bulk by pvt_sweep. So the allocation hot path never fences. */
static inline void pvt_mark_live_nofence(uint32_t idx)
{
    pvt_ptr[idx / 8] &= (uint8_t)~(1U << (idx % 8));
}

static inline int pvt_is_dead(uint32_t idx)
{
    return (pvt_ptr[idx / 8] >> (idx % 8)) & 1;
}

/* ---- CHERI helpers ---- */

#if __has_feature(capabilities)

static inline uint32_t pvt_get_tee_id(void)
{
    /* PCC is sealed with the enclave's otype, so it is the authoritative
     * source of our tee_id (the top id_width bits of the 21-bit otype; see
     * pvt_tee_id_width for where the width comes from). */
    void *pcc;
    __asm__ volatile ("auipcc %0, 0" : "=C"(pcc));
    long otype = __builtin_cheri_type_get(pcc);
    uint32_t shift = pvt_tee_id_shift();
    uint32_t width = pvt_tee_id_width();
    uint64_t mask  = (1ULL << width) - 1;
    return (uint32_t)((otype >> shift) & mask);
}

static inline void *pvt_set_temporal_otype(void *cap, uint32_t pvt_idx)
{
    uint32_t tee_id = pvt_get_tee_id();
    uint32_t shift  = pvt_tee_id_shift();
    long otype = (long)(((uint64_t)tee_id << shift) | pvt_idx);
    return __builtin_cheri_cc_set_type(cap, otype);
}

/* Recover the raw allocation cap from a temporal cap by clearing the
 * pvt_idx field of its otype (i.e. re-typing back to the enclave base
 * otype tee_id<<shift, exactly the inverse of pvt_set_temporal_otype at
 * alloc). Address, bounds and permissions are preserved, so the result is
 * the same cap dlmalloc handed out and is safe to pass to free(). */
static inline void *pvt_clear_temporal_otype(void *cap)
{
    uint32_t tee_id = pvt_get_tee_id();
    uint32_t shift  = pvt_tee_id_shift();
    long otype = (long)((uint64_t)tee_id << shift);
    return __builtin_cheri_cc_set_type(cap, otype);
}

static inline long pvt_get_otype(void *cap)
{
    return __builtin_cheri_type_get(cap);
}

static inline uint32_t pvt_otype_to_idx(long otype)
{
    return (uint32_t)((uint64_t)otype & pvt_idx_mask());
}

static inline int pvt_is_our_temporal(long otype)
{
    uint32_t shift = pvt_tee_id_shift();
    uint32_t width = pvt_tee_id_width();
    uint64_t idmask = (1ULL << width) - 1;
    uint32_t tee_id = (uint32_t)(((uint64_t)otype >> shift) & idmask);
    uint32_t pvt_idx = (uint32_t)((uint64_t)otype & pvt_idx_mask());
    return tee_id == pvt_get_tee_id() && pvt_idx > 0;
}

#else
static inline uint32_t pvt_get_tee_id(void) { return 1; }
static inline void *pvt_set_temporal_otype(void *cap, uint32_t pvt_idx) { (void)pvt_idx; return cap; }
static inline void *pvt_clear_temporal_otype(void *cap) { return cap; }
static inline long pvt_get_otype(void *cap) { (void)cap; return 0; }
static inline uint32_t pvt_otype_to_idx(long otype) { (void)otype; return 0; }
static inline int pvt_is_our_temporal(long otype) { (void)otype; return 0; }
#endif

/* ---- Public API ---- */

/* SSA offset where the trampoline saves the enclave-wide data cap
 * (base=user_entry_va, length=enclave_size, otype=TEE). MUST match
 * SSA_OFF_ENCLAVE_CAP in tee_ecall_trampoline.S. */
#define SSA_OFF_ENCLAVE_CAP  (576 + 288)

/* SSA slot where the HMM publishes the PVT bitmap VA. MUST match
 * TEE_SSA_OFF_PVT_VA in the HMM's tee_color.h. See tee_pvt_init for why the
 * VA is not derived from the capability length. */
#define SSA_OFF_PVT_VA       (576 + 304)

/* Reference the hidden __ssa_base symbol so we can locate the SSA via
 * PCC-relative addressing without needing a live DDC. */
extern char __ssa_base[] __attribute__((visibility("hidden")));

void
tee_pvt_init(void)
{
#if __has_feature(capabilities)
    /* Pull the enclave-wide data cap from the SSA slot the trampoline
     * populated on cinvoke and derive the bitmap pointer from it, so the
     * hardware temporal check and this code use the same bitmap. */
    void **ssa_enclave_cap_slot =
        (void **)(&__ssa_base[SSA_OFF_ENCLAVE_CAP]);
    void *enc_cap = *ssa_enclave_cap_slot;
    pvt_enclave_cap = enc_cap;

    /* Bitmap VA: use the VA the HMM published in the SSA. It is not derived
     * from cheri_length_get(enc_cap) because a capability's bounds can be
     * rounded outward for representability, so base+len-SIZE could overshoot
     * the mapped region. The computation is kept only as a fallback if the
     * slot is 0. */
    unsigned long base    = __builtin_cheri_base_get(enc_cap);
    unsigned long len     = __builtin_cheri_length_get(enc_cap);
    unsigned long pvt_va  = *(volatile unsigned long *)(&__ssa_base[SSA_OFF_PVT_VA]);
    if (pvt_va == 0)
        pvt_va = base + len - PVT_BITMAP_SIZE;   /* fallback, see above */
    pvt_ptr = (volatile uint8_t *)__builtin_cheri_address_set(enc_cap, pvt_va);
#else
    static volatile uint8_t fallback[PVT_BITMAP_SIZE];
    pvt_ptr = fallback;
#endif

    /* The HMM zeroed the bitmap at enclave creation; it is not re-zeroed here.
     * Read the live slot count the HMM wrote into the 8-byte header just below
     * the bitmap. Clamp to [1, PVT_MAX_OTYPES]; fall back to max if unset. */
    uint32_t count = PVT_MAX_OTYPES;
#if __has_feature(capabilities)
    volatile uint64_t *pvt_hdr = (volatile uint64_t *)(pvt_ptr - PVT_HDR_SIZE);
    uint64_t n = *pvt_hdr;
    if (n != 0 && n <= PVT_MAX_OTYPES)
        count = (uint32_t)n;
#endif
    pvt_slot_count = count;
    pvt_high_water = 0;
    pvt_active = 0;
    pvt_free_n = 0;
    pvt_freed_since_sweep = 0;
    pvt_initialized = 1;
}

/* ---- Batch revocation sweep ----
 * Invalidates (clears the tag of) every stored capability that is one of our
 * temporal caps referencing a DEAD pvt_idx. After the sweep, no reachable cap
 * references any dead slot, so those slots can be safely recycled for new
 * allocations. This is the amortized reclamation that makes the monotonic tag
 * space reusable without per-free aliasing.
 *
 * The scan covers the three memory regions where a temporal cap can be stored,
 * each bounded to its USED extent (not the multi-MB enclave reservation):
 *   1. heap arena     [__heap_buf, __heap_brk)
 *   2. globals         [__globals_start, __globals_end)   (.data/.bss)
 *   3. used stack      [current sp, __stack_top)
 * The large unused middle of the enclave region is never scanned — it is zeroed
 * and cannot hold a cap. A cap live only in a CPU register (never spilled) is
 * not reachable by any memory scan; the hardware PVT check still traps a
 * dead-tag access until the slot is recycled. */
#if __has_feature(capabilities)
/* Materialize a hidden linker symbol's ADDRESS via PC-relative addressing,
 * without emitting a __cap_relocs entry. NOLOAD/size-less symbols (e.g.
 * __stack_top) have no valid cap_reloc, so taking their address as a C symbol
 * would produce an untagged/malformed capability that BBL then mis-processes.
 * We only need the integer address; the sweep dereferences through
 * pvt_enclave_cap, not through this. */
#define PVT_SYM_ADDR(sym) ({                             \
    unsigned long _a;                                    \
    void *_c;                                            \
    __asm__ ("1: auipcc %0, %%pcrel_hi(" #sym ")\n\t"    \
             "cincoffset %0, %0, %%pcrel_lo(1b)"         \
             : "=C"(_c));                                \
    _a = (unsigned long)__builtin_cheri_address_get(_c); \
    _a; })

/* Debug sink (weak hook, provided by the app; no-op otherwise). */
extern void __pvt_debug(const char *msg);

/* Count of caps revoked in the current scan pass (for debug reporting). */
static unsigned long pvt_dbg_revoked;

/* Scan [lo, hi) as capability-aligned slots (addresses relative to the
 * enclave-wide cap) and revoke any dead-slot temporal caps found. */
static void
pvt_scan_range(unsigned long lo, unsigned long hi)
{
    /* Round lo up to capability alignment; caps only live on aligned slots. */
    lo = (lo + (sizeof(void *) - 1)) & ~(unsigned long)(sizeof(void *) - 1);
    for (unsigned long a = lo; a + sizeof(void *) <= hi; a += sizeof(void *)) {
        void * volatile *slot = (void * volatile *)
            __builtin_cheri_address_set(pvt_enclave_cap, a);
        void *cap = *slot;
        if (!__builtin_cheri_tag_get(cap))
            continue;                       /* not a capability */
        long otype = __builtin_cheri_type_get(cap);
        if (!pvt_is_our_temporal(otype))
            continue;                       /* not our temporal cap */
        uint32_t idx = pvt_otype_to_idx(otype);
        if (idx == 0 || idx > pvt_slot_count)
            continue;
        if (pvt_is_dead(idx - 1)) {
            *slot = (void *)0;              /* revoke: clear the stale cap */
            pvt_dbg_revoked++;
            pvt_dbg_revoked_total++;
        }
    }
}
#endif

/* Append " <label>=<val>" (decimal) to buf, returning the new end pointer. */
static char *pvt_dbg_dec(char *o, const char *label, unsigned long v)
{
    while (*label) *o++ = *label++;
    char tmp[24];
    int n = 0;
    do { tmp[n++] = (char)('0' + (v % 10)); v /= 10; } while (v);
    while (n) *o++ = tmp[--n];
    return o;
}

static unsigned long pvt_dbg_sweeps;   /* how many times pvt_sweep ran */

static void
pvt_sweep(void)
{
#if __has_feature(capabilities)
    if (pvt_enclave_cap == NULL)
        return;

    pvt_dbg_sweeps++;
    pvt_dbg_revoked = 0;

    /* 1. Heap arena, bounded to the high-water brk. */
    void *heap_base_p, *heap_end_p;
    malloc_heap_extent(&heap_base_p, &heap_end_p);
    pvt_scan_range((unsigned long)__builtin_cheri_address_get(heap_base_p),
                   (unsigned long)__builtin_cheri_address_get(heap_end_p));

    /* 2. Globals (.data/.bss), excluding the separately-swept heap section. */
    pvt_scan_range(PVT_SYM_ADDR(__globals_start),
                   PVT_SYM_ADDR(__globals_end));

    /* 3. Used stack only: from the current stack pointer up to __stack_top. */
    unsigned long sp;
    __asm__ volatile ("cgetaddr %0, csp" : "=r"(sp));
    pvt_scan_range(sp, PVT_SYM_ADDR(__stack_top));

    /* Snapshot the now-safe dead slots into the reclaim free-list AND clear
     * their validity bits here (mark live). The scans above already cleared the
     * tag of every capability referencing a dead slot, so no cap can dereference
     * these pvt_idx values until pvt_alloc_slot hands out a fresh cap for one —
     * marking them live early is therefore safe. Clearing bits here lets the
     * allocation hot path stay fence-free: reuse finds the bit already 0. A
     * single pvt_sync() after the loop makes all the cleared bits visible to
     * the ObjId TLB at once, amortizing the fence over the whole reclaimed set
     * instead of one fence per reused allocation.
     *
     * Order matters: this runs AFTER the scans (which rely on bit=1 to find
     * stale caps) and clears bits only now. */
    pvt_free_n = 0;
    for (uint32_t i = 0; i < pvt_slot_count && pvt_free_n < pvt_slot_count; i++) {
        if (pvt_is_dead(i)) {
            pvt_free_list[pvt_free_n++] = (uint16_t)i;
            pvt_mark_live_nofence(i);       /* reclaim: clear dead bit now */
        }
    }
    if (pvt_free_n > 0)
        pvt_sync();                          /* one fence for the whole batch */
    /* This sweep has consumed all frees observed so far; a subsequent sweep is
     * pointless until another slot is freed. */
    pvt_freed_since_sweep = 0;

    /* Diagnostics: one "[pvt] SWEEP" line per sweep (caps revoked, slots
     * reclaimed, high-water mark); revoked>0 means a live-looking cap pointed
     * at a dead slot and was cleared. Emitted through the app's __pvt_debug. */
    char b[96];
    char *o = b;
    const char *hdr = "[pvt] SWEEP";
    while (*hdr) *o++ = *hdr++;
    o = pvt_dbg_dec(o, " #",        pvt_dbg_sweeps);
    o = pvt_dbg_dec(o, " revoked=", pvt_dbg_revoked);
    o = pvt_dbg_dec(o, " reclaimed=", pvt_free_n);
    o = pvt_dbg_dec(o, " hi=",      pvt_high_water);
    *o = '\0';
    __pvt_debug(b);
#endif
}

/* ---- Exported primitives (used by enclave_malloc.c) ---- */

uint32_t
pvt_alloc_slot(void *raw_ptr, size_t size)
{
    (void)raw_ptr;  /* no per-slot metadata: the raw cap is recovered on free */
    (void)size;

    if (!pvt_initialized)
        tee_pvt_init();

    uint32_t slot;

    if (pvt_high_water < pvt_slot_count) {
        /* Fresh, never-used tag: monotonic and always safe (bit already 0). */
        slot = pvt_high_water++;
    } else {
        /* Tag space exhausted → reuse a slot the last sweep proved safe. Only
         * sweep when the reclaim list is empty AND at least one slot has been
         * freed since the last sweep — otherwise the scan is guaranteed to find
         * nothing, and re-sweeping on every allocation (when the live set is
         * near capacity) would make each malloc O(heap+globals+stack). */
        if (pvt_free_n == 0 && pvt_freed_since_sweep > 0)
            pvt_sweep();

        if (pvt_free_n == 0) {
            pvt_untracked_allocs++;   /* caller degrades to a plain hue cap */
            if (pvt_untracked_allocs == 1)
                __pvt_debug("[pvt] SLOTS EXHAUSTED: further allocations are untracked (spatial safety only)");
            return 0;   /* nothing reclaimable — genuinely out of live tags */
        }

        slot = pvt_free_list[--pvt_free_n];
    }

    /* No fence on the allocation hot path. Both cases already have bit=0 and a
     * synchronized ObjId TLB: a fresh high-water slot has been 0 (and uncached)
     * since BBL zeroed the bitmap; a reclaimed slot had its bit cleared and
     * fenced in bulk by pvt_sweep. The redundant clear is cheap and keeps the
     * invariant explicit. */
    pvt_mark_live_nofence(slot);
    pvt_active++;
    pvt_total_allocs++;
    if (pvt_active > pvt_active_peak) {
        pvt_active_peak = pvt_active;
        if (pvt_active_peak >= pvt_peak_reported + 256) {
            pvt_peak_reported = pvt_active_peak;
            char b[64]; char *o = b;
            const char *h = "[pvt] PEAK"; while (*h) *o++ = *h++;
            o = pvt_dbg_dec(o, " live=", pvt_active_peak);
            o = pvt_dbg_dec(o, " slots=", pvt_slot_count);
            *o = '\0';
            __pvt_debug(b);
        }
    }

    return slot + 1;  /* pvt_idx (1-based) */
}

void *
pvt_free_slot(void *ptr)
{
    if (ptr == NULL || !pvt_initialized)
        return NULL;

    long otype = pvt_get_otype(ptr);
    if (!pvt_is_our_temporal(otype))
        return NULL;

    uint32_t pvt_idx = pvt_otype_to_idx(otype);
    if (pvt_idx == 0 || pvt_idx > pvt_slot_count)
        return NULL;

    uint32_t slot = pvt_idx - 1;

    if (pvt_is_dead(slot))
        return NULL;  /* Already freed */

    pvt_mark_dead(slot);
    pvt_active--;
    pvt_total_frees++;
    pvt_freed_since_sweep++;   /* a newly-dead slot the next sweep can reclaim */

    /* Recover the raw allocation cap by stripping pvt_idx from the otype. */
    return pvt_clear_temporal_otype(ptr);
}

/*
 * pvt_reset — restart the temporal-otype generation. Hands out fresh pvt_idx
 * values from 1 again over a cleared bitmap, so a prior run's dangling
 * temporal caps (e.g. left by a caught fault) can neither alias a new
 * allocation's otype nor confuse the reclamation sweep. Used by ecall_reset to
 * isolate independent runs (e.g. Juliet test cases) in one enclave instance.
 */
void
pvt_reset(void)
{
    if (!pvt_initialized) {
        tee_pvt_init();
        return;
    }
    pvt_high_water       = 0;
    pvt_free_n           = 0;
    pvt_active           = 0;
    pvt_freed_since_sweep = 0;
    for (uint32_t i = 0; i < pvt_slot_count; i++)
        pvt_mark_live_nofence(i);   /* clear every dead bit */
    pvt_sync();                     /* one fence so the ObjId TLB sees it */
}

int
pvt_is_temporal_cap(void *ptr)
{
    if (ptr == NULL)
        return 0;
    return pvt_is_our_temporal(pvt_get_otype(ptr));
}

void *
pvt_set_otype(void *cap, uint32_t pvt_idx)
{
    return pvt_set_temporal_otype(cap, pvt_idx);
}

/* Exported strip: re-type a cap back to the enclave base otype (pvt_idx=0)
 * using the runtime tee_id/shift, so callers outside this file (e.g. the
 * dlmalloc bound_ptr/unbound_ptr hooks) don't hardcode the pvt_idx width. */
void *
pvt_strip_otype(void *cap)
{
    return pvt_clear_temporal_otype(cap);
}

/* ---- Public convenience API (tee_malloc_temporal / tee_free_temporal) ---- */

void *
tee_malloc_temporal(size_t size)
{
    if (size == 0)
        return NULL;

    void *raw = malloc(size);
    if (!raw)
        return NULL;

    uint32_t pvt_idx = pvt_alloc_slot(raw, size);
    if (pvt_idx == 0) {
        free(raw);
        return NULL;
    }

    return pvt_set_otype(raw, pvt_idx);
}

void
tee_free_temporal(void *ptr)
{
    void *raw = pvt_free_slot(ptr);
    if (raw)
        free(raw);
}


void *
tee_deref(void *ptr)
{
    if (ptr == NULL || !pvt_initialized)
        return NULL;

    long otype = pvt_get_otype(ptr);
    if (!pvt_is_our_temporal(otype))
        return NULL;

    uint32_t pvt_idx = pvt_otype_to_idx(otype);
    if (pvt_idx == 0 || pvt_idx > pvt_slot_count)
        return NULL;

    uint32_t slot = pvt_idx - 1;

    if (pvt_is_dead(slot))
        return NULL;  /* USE-AFTER-FREE caught */

    return ptr;
}

int
tee_pvt_is_live(uint32_t temporal_idx)
{
    if (temporal_idx >= pvt_slot_count)
        return 0;
    return !pvt_is_dead(temporal_idx);
}

/* One-line measurement report through __pvt_debug (an app-provided OCALL):
 * peak live tracked allocations, allocations that fell back to untracked,
 * slots available, and the sweeps run. Call at the end of a main ECALL. */
void
tee_pvt_report(void)
{
    char b[192]; char *o = b;
    const char *h = "[pvt] REPORT"; while (*h) *o++ = *h++;
    o = pvt_dbg_dec(o, " peak_live=", pvt_active_peak);
    o = pvt_dbg_dec(o, " live_now=",  pvt_active);
    o = pvt_dbg_dec(o, " untracked=", pvt_untracked_allocs);
    o = pvt_dbg_dec(o, " total_alloc=", pvt_total_allocs);
    o = pvt_dbg_dec(o, " total_free=",  pvt_total_frees);
    o = pvt_dbg_dec(o, " swept_caps=",  (uint32_t)pvt_dbg_revoked_total);
    o = pvt_dbg_dec(o, " slots=",     pvt_slot_count);
    o = pvt_dbg_dec(o, " sweeps=",    pvt_dbg_sweeps);
    *o = '\0';
    __pvt_debug(b);
}

uint32_t
tee_pvt_peak_count(void)
{
    return pvt_active_peak;
}

uint32_t
tee_pvt_untracked_count(void)
{
    return pvt_untracked_allocs;
}

uint32_t
tee_pvt_total_alloc_count(void)
{
    return pvt_total_allocs;
}

uint32_t
tee_pvt_total_free_count(void)
{
    return pvt_total_frees;
}

uint32_t
tee_pvt_active_count(void)
{
    return pvt_active;
}
