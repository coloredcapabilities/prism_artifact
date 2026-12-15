/*
 * enclave_dlmalloc.c - CHERI-aware dlmalloc for PRISM enclaves.
 * Compiled as C to avoid implicit conversion issues with C++.
 * Configures and includes CTSRD-CHERI/dlmalloc_nonreuse (dlmalloc 2.8.6).
 */

#include <stddef.h>
#include <stdint.h>

typedef long ssize_t;

/* Freestanding stubs for libc functions dlmalloc_nonreuse calls */
static inline char *getenv(const char *n) { (void)n; return (void*)0; }
static inline long strtol(const char *s, char **e, int b) {
    (void)s; (void)b; if (e) *e = (char*)s; return 0;
}
static inline unsigned getuid(void) { return 1; }
static inline unsigned geteuid(void) { return 1; }
static inline int open(const char *p, int f, ...) { (void)p; (void)f; return -1; }
static inline long read(int fd, void *b, unsigned long n) { (void)fd; (void)b; (void)n; return -1; }
static inline int close(int fd) { (void)fd; return -1; }
#define STDERR_FILENO 2
static inline long write(int fd, const void *b, unsigned long n) { (void)fd; (void)b; (void)n; return (long)n; }
static inline unsigned long strlen(const char *s) { unsigned long l=0; while(s[l]) l++; return l; }

/* errno constants */
#define EINVAL 22
#define ENOMEM 12
#define errno  (*__enclave_errno_loc())
static int __enclave_errno_val;
static inline int *__enclave_errno_loc(void) { return &__enclave_errno_val; }

/* ---- Static heap -------------------------------------------------------- */
#ifndef HEAP_SIZE
#define HEAP_SIZE 0xC00000
#endif
/* Heap buffer. With TEE_TEMPORAL_MALLOC it goes in its own .enclave_heap
 * section so the PVT sweep can scan it separately (bounded to __heap_brk)
 * instead of walking it as part of globals. Without temporal, it stays in
 * plain .bss exactly like the committed baseline — no layout change. */
#ifdef TEE_TEMPORAL_MALLOC
static char __heap_buf[HEAP_SIZE]
    __attribute__((aligned(32), section(".enclave_heap")));
#else
static char __heap_buf[HEAP_SIZE] __attribute__((aligned(32)));
#endif
static char *__heap_brk;

/* ---- Freestanding stubs ------------------------------------------------- */

/*
 * Capability-preserving memcpy: copy in cap-width (16-byte) chunks
 * where both src and dst are aligned, preserving hardware tags.
 */
static void *enclave_memcpy(void *dst, const void *src, size_t n) {
    char *d = (char *)dst;
    const char *s = (const char *)src;
    /* If both pointers are cap-aligned, copy cap-width to preserve tags */
    if (((uintptr_t)d % _Alignof(void *)) == 0 &&
        ((uintptr_t)s % _Alignof(void *)) == 0) {
        size_t caps = n / sizeof(void *);
        size_t rem  = n % sizeof(void *);
        void **dd = (void **)d;
        void *const *ss = (void *const *)s;
        for (size_t i = 0; i < caps; i++)
            dd[i] = ss[i];
        d += caps * sizeof(void *);
        s += caps * sizeof(void *);
        for (size_t i = 0; i < rem; i++)
            d[i] = s[i];
    } else {
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    }
    return dst;
}

static void *enclave_memset(void *s, int c, size_t n) {
    unsigned char *p = (unsigned char *)s;
    for (size_t i = 0; i < n; i++)
        p[i] = (unsigned char)c;
    return s;
}

/* ---- dlmalloc configuration --------------------------------------------- */
#define USE_DL_PREFIX
#define HAVE_MMAP           1
#define MMAP_CLEARS         1
#define USE_LOCKS           0
#define USE_SPIN_LOCKS      0
/* SAFE_FREEBUF (fd/bk freelist links kept in a separate buffer) and
   CHERI_SET_BOUNDS (every pointer malloc returns is CSetBounds'd to its
   allocation) are both ENABLED: the trts Makefile passes -DSAFE_FREEBUF
   -DCHERI_SET_BOUNDS. Do not #define/#undef them here; the Makefile is the
   single switch. With CHERI_SET_BOUNDS the cap handed to the application has
   base = allocation start, length = requested size, and additionally carries
   the temporal PVT otype (see the hooks below). */
#define INSECURE            1
#define PROCEED_ON_ERROR    0
#define NO_MALLOC_STATS     1
#define NO_MALLINFO         1
#define REALLOC_ZERO_BYTES_FREES 1
#define DEFAULT_GRANULARITY ((size_t)64U * (size_t)1024U)
/* Never route an individual allocation through dlmalloc's mmap_alloc(): that
 * function is a hard ABORT under __CHERI_PURE_CAPABILITY__ (line ~2505), and it
 * would also leak here because enclave_munmap() is a no-op. HAVE_MMAP stays 1
 * so sys_alloc can grow the top chunk via enclave_mmap (our static-heap bump
 * allocator), but MAX_SIZE_T threshold means ALL sizes come from the top chunk,
 * never a per-chunk direct mmap. Fixes kmeans' 360KB calloc trapping in
 * mmap_alloc (SQLite never allocated >= the old 256KB threshold). */
#define DEFAULT_MMAP_THRESHOLD MAX_SIZE_T
#define LACKS_UNISTD_H
#define LACKS_FCNTL_H
#define LACKS_SYS_PARAM_H
#define LACKS_SYS_MMAN_H
#define LACKS_SYS_TYPES_H
#define LACKS_STRINGS_H
#define LACKS_STRING_H
#define LACKS_ERRNO_H
#define LACKS_SCHED_H
#define LACKS_TIME_H
#define LACKS_STDLIB_H
#define LACKS_STDIO_H
#undef  ABORT
/* Trap instead of spinning, AND record which source line aborted so we don't
 * have to reverse-engineer the fault PC. __tee_abort_line is a global the
 * debugger / a print can read; each ABORT site stamps its __LINE__ (in
 * dlmalloc_nonreuse.c) before trapping. */
volatile long __tee_abort_line = 0;
#define ABORT               do { __tee_abort_line = __LINE__; __builtin_trap(); } while(0)
#define MALLOC_FAILURE_ACTION
/* No-op integrity actions (original baseline). An OCALL here (e.g. __pvt_debug)
 * would re-enter the enclave from deep inside dlmalloc internals — unsafe. */
#define USAGE_ERROR_ACTION(m,p)
#define CORRUPTION_ERROR_ACTION(m)

#define HAVE_MEMCPY         0
#define memcpy              enclave_memcpy
#define memset              enclave_memset

/* Suppress dlmalloc debug printing */
#define malloc_printf(...)  ((void)0)
#define abort()             do { __tee_abort_line = 100000 + __LINE__; __builtin_trap(); } while(0)

/* mmap/munmap emulation: hand out pages from the static heap buffer */
#define MMAP_PROT   0
#define MMAP_FLAGS  0

void __pvt_debug(const char *msg);
static void *enclave_mmap(size_t size) {
    if (__heap_brk == NULL)
        __heap_brk = __heap_buf;
    /* Align up to 32 bytes using pointer arithmetic to preserve capability */
    size_t misalign = (uintptr_t)__heap_brk & 31;
    char *base = __heap_brk + (misalign ? (32 - misalign) : 0);
    char *end = base + size;
    if (end > __heap_buf + HEAP_SIZE) {
        __pvt_debug("[heap] enclave_mmap: static arena exhausted, returning MFAIL");
        return (void *)(uintptr_t)-1; /* MFAIL */
    }
    __heap_brk = end;
    enclave_memset(base, 0, size);
    return base;
}

static int enclave_munmap(void *ptr, size_t size) {
    (void)ptr; (void)size;
    return 0;
}

#define mmap(addr, size, prot, flags, fd, off)  enclave_mmap(size)
#define munmap(addr, size)                      enclave_munmap(addr, size)

/* Page size for dlmalloc internal bookkeeping */
#define malloc_getpagesize  ((size_t)4096)

/* Satisfy mmap constant checks */
#define MAP_ANONYMOUS   0x20
#define MAP_PRIVATE     0x02
#define MAP_ALIGNED(x)  0
#define PROT_READ       0x01
#define PROT_WRITE      0x02

/* Disable quarantine/revocation features */
#define CONSOLIDATE_ON_FREE 1
#define SUPPORT_UNMAP       0
#define ZERO_MEMORY         0
#define SWEEP_STATS         0

#ifndef CHERICAP_SIZE
#define CHERICAP_SIZE       16
#endif

/*
 * CHERI permission constants — keep all permissions, bounds are the isolation.
 */
#define CHERI_PERM_GLOBAL            (1U << 0)
#define CHERI_PERM_LOAD              (1U << 1)
#define CHERI_PERM_LOAD_CAP          (1U << 2)
#define CHERI_PERM_STORE             (1U << 3)
#define CHERI_PERM_STORE_CAP         (1U << 4)
#define CHERI_PERM_STORE_LOCAL_CAP   (1U << 5)
#define CHERI_PERM_INVOKE            (1U << 6)
#define CHERI_PERM_EXECUTE           (1U << 7)
#define CHERI_PERM_SEAL              (1U << 8)
#define CHERI_PERM_UNSEAL            (1U << 9)
#define CHERI_PERM_SYSTEM_REGS       (1U << 10)
#define CHERI_PERM_SW_VMEM           (1U << 16)
#define CHERI_PERM_CHERIABI_VMMAP    CHERI_PERM_SW_VMEM
#define CHERI_PERMS_SWALL            0xFFFFU
#define CHERI_PERMS_USERSPACE        (~0U)
#define CHERI_PERMS_USERSPACE_DATA   (~0U)

/* Prevent system cheri/cherireg.h from being included */
#define __SYS_CHERIREG_H__
#define _MACHINE_CHERIREG_H_
#define _PTHREAD_H_

/* ---- Temporal-otype hooks for dlmalloc's bound_ptr/unbound_ptr ----------
 *
 * When built with -DTEE_TEMPORAL_MALLOC, dlmalloc stamps every returned cap
 * with a temporal PVT otype AT THE POINT it produces the user pointer
 * (bound_ptr), and strips/revokes it where it takes one back (unbound_ptr).
 * chunk->pad keeps the PLAIN (base-otype) cap with the allocation's bounds;
 * only the copy returned to the application is stamped. Default OFF → the
 * baseline allocator is unaffected.
 *
 * Works with CHERI_SET_BOUNDS on (the configuration we build) or off.
 *
 * These call PVT primitives defined in enclave_pvt.c (forward-declared to
 * avoid header-order issues with the dlmalloc include below). */
#ifdef TEE_TEMPORAL_MALLOC
/* bound_ptr stores the plain cap in chunk->pad (with CHERI_SET_BOUNDS on it
 * is the CSetBounds'd allocation cap; off, the segment-wide cap) and returns
 * the stamped copy. unbound_ptr compares the incoming pointer against ->pad
 * with C pointer equality, which on CHERI compares ADDRESSES only, so the
 * otype and bounds of the incoming cap do not matter for that check.
 * cc_set_type only changes the otype, not the bounds, so tight bounds and
 * the temporal otype coexist on the cap the application holds. */
#include <stdint.h>
uint32_t pvt_alloc_slot(void *raw_ptr, size_t size);
void    *pvt_free_slot(void *ptr);
void    *pvt_set_otype(void *cap, uint32_t pvt_idx);
void    *pvt_strip_otype(void *cap);
int      pvt_is_temporal_cap(void *ptr);

/* Strip any temporal otype back to the enclave base otype (pvt_idx=0), so
 * dlmalloc's internal chunk/freelist arithmetic runs on non-temporal caps.
 * Delegates to pvt_strip_otype (enclave_pvt.c), which uses the runtime
 * pvt_tee_id_shift() rather than a hardcoded 15-bit mask — so it stays correct
 * if the CSR-configured tee_id width is not the default 6. */
static inline void *tee_strip_otype(void *cap)
{
#if __has_feature(capabilities)
    return pvt_strip_otype(cap);
#else
    return cap;
#endif
}

/* Stamp a fresh temporal slot onto a just-allocated user cap. Returns the
 * stamped cap, or the plain cap if slots are exhausted (fail-safe: still
 * usable, just not temporally tracked). */
static inline void *tee_bound_hook(void *mem, size_t bytes)
{
#if __has_feature(capabilities)
    uint32_t idx = pvt_alloc_slot(mem, bytes);
    if (idx == 0)
        return mem;                     /* exhausted → plain cap */
    return pvt_set_otype(mem, idx);
#else
    (void)bytes; return mem;
#endif
}

/* Called once per free at the dlfree boundary: revoke the temporal slot (mark
 * the PVT bitmap bit dead) so any later use-after-free traps. Does NOT strip —
 * unbound_ptr handles stripping for internal use. */
static inline void tee_revoke_hook(void *mem)
{
#if __has_feature(capabilities)
    if (pvt_is_temporal_cap(mem))
        pvt_free_slot(mem);
#else
    (void)mem;
#endif
}
#endif /* TEE_TEMPORAL_MALLOC */

/* Include the CHERI dlmalloc source */
#include "dlmalloc_nonreuse.c"

/* ---- Allocation statistics ---------------------------------------------- */
#include "enclave_malloc.h"   /* struct malloc_stats, malloc_get_stats/reset */
#include "enclave_pvt.h"      /* pvt_is_temporal_cap, malloc_temporal, ... */

static struct malloc_stats g_stats;

/* heap_reset — return the bump arena and dlmalloc's global state to pristine.
 * Zeroing _gm_ makes the next allocation lazily re-init dlmalloc over a fresh
 * heap (mparams stays initialized); resetting __heap_brk reclaims the whole
 * static arena. Pairs with pvt_reset() so ecall_reset() gives each run a clean
 * heap + a fresh temporal-otype generation, isolating runs in one enclave. */
void heap_reset(void)
{
    __builtin_memset(&_gm_, 0, sizeof(_gm_));
    __heap_brk = __heap_buf;
}

/* ---- Debug hook --------------------------------------------------------
 * Weak, app-provided sink so the runtime can emit a line without depending on
 * any specific OCALL. The SQLite enclave implements __pvt_debug() via
 * ocall_print_string; if nothing provides it, this no-op is used. */
__attribute__((weak)) void __pvt_debug(const char *msg) { (void)msg; }

/* ---- Raw (non-temporal) allocator layer --------------------------------
 * These call dlmalloc directly. The temporal layer (malloc_temporal etc.)
 * builds on top of these; the PUBLIC malloc/free/calloc/realloc below are
 * temporal wrappers, so the whole enclave gets temporal safety by default.
 * The raw layer must NOT call the public API (that would recurse). */

static void *_raw_malloc(size_t size) {
    g_stats.n_malloc++;
    g_stats.bytes_requested += size;
    return dlmalloc(size);
}

static void _raw_free(void *ptr) {
    g_stats.n_free++;
    if (ptr == NULL) return;
    dlfree(ptr);
}

/* Recover the plain capability dlmalloc stored for the allocation at address
 * `mem` by reading it back from the chunk's ->pad field (written by
 * bound_ptr at allocation time). This hands dlfree/dlrealloc a cap with the
 * base otype and the allocation's bounds regardless of what the application
 * passed in (a stamped copy, possibly already revoked), so the allocator
 * never has to dereference an application-derived capability. Note that
 * unbound_ptr's ->pad comparison is address-only C pointer equality; the
 * recovery is about handing the allocator a known-good cap, not about
 * bit-exact matching.
 *
 * ->pad lives 16 bytes below `mem` (CHUNK_HEADER_OFFSET), outside the
 * application cap's bounds, so we address it through the wide __heap_buf
 * capability. */
#if __has_feature(capabilities)
static void *_recover_raw_cap(void *mem) {
    unsigned long a = (unsigned long)__builtin_cheri_address_get(mem);
    /* &chunk->pad = mem - CHUNK_HEADER_OFFSET + offsetof(chunk,pad).
     * mem2chunk(mem) = mem - CHUNK_HEADER_OFFSET; pad is at struct offset
     * 2*sizeof(size_t) (prev_foot, head, then pad). */
    unsigned long chunk_a = a - CHUNK_HEADER_OFFSET;
    unsigned long pad_a   = chunk_a + 2 * sizeof(size_t);
    void * volatile *padp = (void * volatile *)
        __builtin_cheri_address_set((void *)__heap_buf, pad_a);
    return *padp;   /* the exact cap bound_ptr stored */
}

#endif

/* ---- Public malloc/free/calloc/realloc (C linkage) ----------------------
 * Temporal by default: every allocation gets a live PVT slot and is revoked
 * on free, so use-after-free of any enclave allocation traps in hardware.
 */

void *malloc(size_t size) {
#if __has_feature(capabilities)
    /* malloc_temporal gives the block a live PVT slot (pvt_alloc_slot clears
     * the slot's bitmap bit; the hardware denies any access through a temporal
     * cap whose bit is set). With TEE_TEMPORAL_MALLOC dlmalloc's bound_ptr
     * hook has already done so and malloc_temporal returns the cap as is. */
    return malloc_temporal(size);
#else
    return _raw_malloc(size);
#endif
}

void free(void *ptr) {
    if (!ptr)
        return;
#if __has_feature(capabilities)
    /* Temporal cap: revoke its PVT slot (marks the bitmap bit dead so a later
     * use-after-free traps in hardware), then un-stamp to the exact original
     * cap (from ->pad) before dlfree — dlmalloc compares against ->pad with
     * capability equality, so the reconstructed/re-typed cap would fail it. */
    if (pvt_is_temporal_cap(ptr)) {
        /* Guard against double-free: pvt_free_slot returns NULL if the slot is
         * already dead. Without this, a second free of the same temporal cap
         * would fall through to _raw_free(_recover_raw_cap(ptr)) and free a
         * chunk that may have been re-handed-out — heap corruption. */
        if (pvt_free_slot(ptr) == (void *)0)
            return;
        _raw_free(_recover_raw_cap(ptr));   /* free with the original cap */
        return;
    }
#endif
    _raw_free(ptr);
}

void *calloc(size_t nmemb, size_t size) {
    g_stats.n_calloc++;                    /* per-primitive call count */
    if (nmemb == 0 || size == 0)
        return (void *)0;
    if (size > (size_t)-1 / nmemb)
        return (void *)0;                 /* overflow */
    size_t total = nmemb * size;
    /* Do NOT add to bytes_requested here: malloc()->_raw_malloc already counts
     * these bytes. Adding again would double-count. */
    void *p = malloc(total);              /* inherits the current stage */
    if (p) {
        unsigned char *b = (unsigned char *)p;
        for (size_t i = 0; i < total; i++) b[i] = 0;
    }
    return p;
}

void *realloc(void *ptr, size_t size) {
    g_stats.n_realloc++;                    /* per-primitive call count */
    /* bytes_requested is accumulated by the underlying _raw_malloc/dlrealloc
     * path, so do not add it here — that would double-count. */
    if (ptr == (void *)0)
        return malloc(size);
    if (size == 0) {
        free(ptr);
        return (void *)0;
    }

    /* Un-stamp the incoming cap to the exact original (->pad) so dlrealloc's
     * pad-equality check passes; dlrealloc copies the true chunk size,
     * cap-preserving. Revoke the old slot, then assign a FRESH slot to the
     * resized block (marks its bitmap bit live). */
    void *raw_old;
#if __has_feature(capabilities)
    if (pvt_is_temporal_cap(ptr)) {
        /* Guard against realloc of an already-freed temporal cap (double-free
         * semantics): if the slot is already dead, do not touch ->pad / dlfree
         * an unrelated live chunk. */
        if (pvt_free_slot(ptr) == (void *)0)
            return (void *)0;
        raw_old = _recover_raw_cap(ptr);    /* exact ->pad cap for dlrealloc */
    } else {
        raw_old = ptr;
    }
#else
    raw_old = ptr;
#endif

    void *raw_new = dlrealloc(raw_old, size);
    if (raw_new == (void *)0)
        return (void *)0;

#if __has_feature(capabilities)
    if (pvt_is_temporal_cap(raw_new))
        return raw_new;                 /* dlrealloc's bound_ptr hook stamped it */
    uint32_t idx = pvt_alloc_slot(raw_new, size);  /* fresh live slot */
    if (idx == 0)
        /* Slots exhausted: the resize already succeeded and the old block is
         * gone, so returning NULL would leak raw_new and lose the caller's
         * data. Return the resized block as a plain cap (same fail-safe as
         * tee_bound_hook: usable, just not temporally tracked). */
        return raw_new;
    return pvt_set_otype(raw_new, idx);
#else
    return raw_new;
#endif
}

void malloc_get_stats(struct malloc_stats *out) {
    if (out == NULL)
        return;
    *out = g_stats;
}

void malloc_reset_stats(void) {
    g_stats.n_malloc = 0;
    g_stats.n_calloc = 0;
    g_stats.n_realloc = 0;
    g_stats.n_free = 0;
    g_stats.bytes_requested = 0;
}

/* Heap-arena bounds, so the PVT revocation sweep can scan only the region that
 * can actually hold temporal caps (the dlmalloc arena) instead of the entire
 * multi-MB enclave region. *out_base = arena start, *out_end = current brk
 * high-water mark (0-length until the first allocation). */
void malloc_heap_extent(void **out_base, void **out_end) {
    if (out_base) *out_base = (void *)__heap_buf;
    if (out_end)  *out_end  = (void *)(__heap_brk ? __heap_brk
                                                  : __heap_buf);
}

/* ---- Temporal malloc/free (PVT-integrated) ------------------------------ */


void *malloc_temporal(size_t size) {
    if (size == 0)
        return (void *)0;

    void *raw = _raw_malloc(size);
    if (!raw) {
        __pvt_debug("[pvt] malloc_temporal: _raw_malloc returned NULL (heap OOM)");
        return (void *)0;
    }

#if __has_feature(capabilities)
    /* When the in-dlmalloc hook (TEE_TEMPORAL_MALLOC) is active, _raw_malloc →
     * dlmalloc → bound_ptr already stamped `raw` with a fresh live slot. Stamping
     * again here would allocate a SECOND slot and leak the first (free revokes
     * only the outer otype). Detect that case and return `raw` as-is. */
    if (pvt_is_temporal_cap(raw))
        return raw;
#endif

    uint32_t pvt_idx = pvt_alloc_slot(raw, size);
    if (pvt_idx == 0) {
        _raw_free(raw);
        return (void *)0;
    }

#if __has_feature(capabilities)
    /* Re-seal `raw` (already carries enclave otype from dlmalloc) with the
     * temporal-inclusive otype (tee_id<<shift | pvt_idx). Preserves
     * address/bounds/perms; only changes the otype so the hardware PVT lookup
     * fires on load/store through this cap.
     *
     * NB: Toooba's cc_set_type requires soft-perms bit 1 (SW1). If SW1 has been
     * stripped from `raw`, this silently no-ops and the returned cap won't have
     * temporal enforcement. dlmalloc-provided caps preserve SW1 unless a
     * perms_and along the way clears it. */
    return pvt_set_otype(raw, pvt_idx);
#else
    return raw;
#endif
}

void free_temporal(void *ptr) {
    if (!ptr)
        return;

    /* Non-temporal cap (plain allocation, or one whose sealing was a no-op):
     * free it directly so it isn't leaked. */
    if (!pvt_is_temporal_cap(ptr)) {
        _raw_free(ptr);
        return;
    }

    /* Mark the temporal slot dead (revocation). pvt_free_slot returns a
     * reconstructed raw cap, but we must NOT pass that to dlfree: it fails
     * dlmalloc's ->pad equality check. Instead hand dlfree the ORIGINAL cap
     * read back from the chunk's ->pad field. */
    void *revoked = pvt_free_slot(ptr);
    if (!revoked)
        return;   /* double-free of an already-revoked temporal cap */
#if __has_feature(capabilities)
    _raw_free(_recover_raw_cap(ptr));
#else
    _raw_free(revoked);
#endif
}
