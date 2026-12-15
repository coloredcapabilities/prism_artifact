/*
 * Enclave.c — PVT fuzz test enclave: temporal heap allocator fuzzing.
 *
 * Tests the PRISM dlmalloc temporal-safe allocator (non-reuse + PVT colour
 * stamping) with seeded random malloc/free/realloc sequences and deliberate
 * use-after-free probes that must fault.
 */

#include <stdint.h>
#include <stddef.h>
#include <cheriintrin.h>
#include "Enclave_t.h"
#include "enclave_malloc.h"

/* Forward the runtime's allocator diagnostics ("heap OOM", "SLOTS EXHAUSTED")
 * to the host so a failing check explains itself. */
void __pvt_debug(const char *msg) { print_message(msg); }

/* xorshift64 PRNG */
static uint64_t xorshift64(uint64_t *state) {
    uint64_t x = *state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *state = x;
    return x;
}

/* Slot tracker: up to 64 live allocations */
#define MAX_SLOTS 64
static struct {
    void *ptr;
    size_t size;
    uint32_t generation;
} slots[MAX_SLOTS];
static uint32_t next_gen = 0;
static unsigned long g_malloc_nulls = 0;

/* Saved pointer for UAF probes */
static volatile void *uaf_ptr = NULL;

/* Write pattern derived from slot index and generation */
static void write_pattern(volatile uint8_t *p, size_t sz, uint32_t slot, uint32_t gen) {
    for (size_t i = 0; i < sz; i++)
        p[i] = (uint8_t)((slot + gen + i) & 0xFF);
}

/* Verify pattern */
static int check_pattern(volatile uint8_t *p, size_t sz, uint32_t slot, uint32_t gen) {
    for (size_t i = 0; i < sz; i++)
        if (p[i] != (uint8_t)((slot + gen + i) & 0xFF))
            return 0;
    return 1;
}

/* Log-distributed size: 90% small (1..1024), 5% medium (1024..8192), 5% large (8K..64K) */
static size_t random_size(uint64_t *rng) {
    uint64_t r = xorshift64(rng);
    uint64_t sel = r % 100;
    if (sel < 90) {
        /* 1..1024 */
        return 1 + (xorshift64(rng) % 1024);
    } else if (sel < 95) {
        /* 1024..8192 */
        return 1024 + (xorshift64(rng) % (8192 - 1024));
    } else {
        /* 8192..65536 */
        return 8192 + (xorshift64(rng) % (65536 - 8192));
    }
}

/* Check for overlap with live slots */
static int check_overlap(void *p, size_t sz) {
    uintptr_t base = (uintptr_t)__builtin_cheri_base_get(p);
    uintptr_t end  = base + sz;
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!slots[i].ptr) continue;
        uintptr_t sbase = (uintptr_t)__builtin_cheri_base_get(slots[i].ptr);
        uintptr_t send  = sbase + slots[i].size;
        /* Check if [base, end) overlaps [sbase, send) */
        if (base < send && end > sbase)
            return 1;
    }
    return 0;
}

/* [1] fuzz_round: random malloc/free/realloc sequence */
int fuzz_round(unsigned long seed, unsigned long n_ops,
               unsigned long *max_live_bytes, unsigned long *ops_completed) {
    uint64_t rng = seed;
    unsigned long live_bytes = 0, max_bytes = 0;
    unsigned long ops = 0;
    
    /* Clear slots */
    for (int i = 0; i < MAX_SLOTS; i++)
        slots[i].ptr = NULL;
    
    for (unsigned long op = 0; op < n_ops; op++) {
        uint64_t action = xorshift64(&rng) % 10;
        
        if (action < 5) {
            /* malloc */
            int slot = -1;
            for (int i = 0; i < MAX_SLOTS; i++) {
                if (!slots[i].ptr) { slot = i; break; }
            }
            if (slot < 0) {
                /* All slots full — free oldest to make room */
                unsigned long oldest_gen = next_gen;
                int oldest_slot = 0;
                for (int i = 0; i < MAX_SLOTS; i++) {
                    if (slots[i].ptr && slots[i].generation < oldest_gen) {
                        oldest_gen = slots[i].generation;
                        oldest_slot = i;
                    }
                }
                if (slots[oldest_slot].ptr) {
                    live_bytes -= slots[oldest_slot].size;
                    free(slots[oldest_slot].ptr);
                    slots[oldest_slot].ptr = NULL;
                }
                slot = oldest_slot;
            }
            
            size_t sz = random_size(&rng);
            /* Cap live bytes to 512 KB */
            if (live_bytes + sz > 512*1024) {
                ops++;
                continue;
            }
            
            void *p = malloc(sz);
            if (!p) {
                g_malloc_nulls++;
                ops++;
                continue;
            }
            
            /* [2] Check CHERI properties and overlap */
            if (!__builtin_cheri_tag_get(p)) {
                return -1000 - (int)op;  /* untagged cap */
            }
            size_t cap_len = __builtin_cheri_length_get(p);
            if (cap_len < sz) {
                return -2000 - (int)op;  /* bounds too small */
            }
            if (check_overlap(p, sz)) {
                return -3000 - (int)op;  /* overlapping allocation */
            }
            
            slots[slot].ptr = p;
            slots[slot].size = sz;
            slots[slot].generation = next_gen++;
            write_pattern((volatile uint8_t *)p, sz, (uint32_t)slot, slots[slot].generation);
            live_bytes += sz;
            if (live_bytes > max_bytes)
                max_bytes = live_bytes;
        } else if (action < 7 && slots[0].ptr) {
            /* free a random live slot */
            int slot = -1;
            for (int tries = 0; tries < 10; tries++) {
                int s = (int)(xorshift64(&rng) % MAX_SLOTS);
                if (slots[s].ptr) { slot = s; break; }
            }
            if (slot >= 0) {
                /* Verify pattern before free */
                if (!check_pattern((volatile uint8_t *)slots[slot].ptr, slots[slot].size,
                                   (uint32_t)slot, slots[slot].generation)) {
                    return -4000 - (int)op;  /* pattern corruption */
                }
                live_bytes -= slots[slot].size;
                free(slots[slot].ptr);
                slots[slot].ptr = NULL;
            }
        } else if (action < 10 && slots[0].ptr) {
            /* realloc a random live slot */
            int slot = -1;
            for (int tries = 0; tries < 10; tries++) {
                int s = (int)(xorshift64(&rng) % MAX_SLOTS);
                if (slots[s].ptr) { slot = s; break; }
            }
            if (slot >= 0) {
                /* Verify pattern before realloc */
                if (!check_pattern((volatile uint8_t *)slots[slot].ptr, slots[slot].size,
                                   (uint32_t)slot, slots[slot].generation)) {
                    return -5000 - (int)op;  /* pattern corruption */
                }
                size_t new_sz = random_size(&rng);
                if (live_bytes - slots[slot].size + new_sz > 512*1024) {
                    ops++;
                    continue;
                }
                void *new_p = realloc(slots[slot].ptr, new_sz);
                if (new_p) {
                    if (!__builtin_cheri_tag_get(new_p)) {
                        return -6000 - (int)op;  /* realloc untagged cap */
                    }
                    size_t new_cap_len = __builtin_cheri_length_get(new_p);
                    if (new_cap_len < new_sz) {
                        return -7000 - (int)op;  /* realloc bounds too small */
                    }
                    live_bytes = live_bytes - slots[slot].size + new_sz;
                    slots[slot].ptr = new_p;
                    slots[slot].size = new_sz;
                    slots[slot].generation = next_gen++;
                    write_pattern((volatile uint8_t *)new_p, new_sz, (uint32_t)slot, slots[slot].generation);
                    if (live_bytes > max_bytes)
                        max_bytes = live_bytes;
                }
            }
        }
        ops++;
    }
    
    /* Clean up */
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (slots[i].ptr) {
            free(slots[i].ptr);
            slots[i].ptr = NULL;
        }
    }
    
    *max_live_bytes = max_bytes;
    *ops_completed = ops;
    return 0;
}

/* [3] UAF probes: setup allocates, writes, saves pointer, frees */
int uaf_setup(size_t size) {
    void *p = malloc(size);
    if (!p)
        return -1;
    
    /* Write pattern */
    volatile uint8_t *q = (volatile uint8_t *)p;
    for (size_t i = 0; i < size; i++)
        q[i] = (uint8_t)(i & 0xFF);
    
    /* Save for later probe */
    uaf_ptr = (volatile void *)p;
    
    /* Free it */
    free(p);
    
    return 0;
}

/* UAF read probe: load through saved pointer (must fault) */
int uaf_read(void) {
    if (!uaf_ptr)
        return -1;
    volatile uint8_t *p = (volatile uint8_t *)uaf_ptr;
    /* This load must fault (temporal safety violation) */
    volatile uint8_t val = p[0];
    (void)val;
    return 0;  /* Should not reach here */
}

/* UAF write probe: store through saved pointer (must fault) */
int uaf_write(void) {
    if (!uaf_ptr)
        return -1;
    volatile uint8_t *p = (volatile uint8_t *)uaf_ptr;
    /* This store must fault */
    p[0] = 0xAB;
    return 0;  /* Should not reach here */
}

/* UAF after realloc: old pointer must fault after realloc moved it */
int uaf_realloc_probe(void) {
    /* Allocate 64 bytes */
    void *p = malloc(64);
    if (!p)
        return -1;
    volatile uint8_t *old_p = (volatile uint8_t *)p;
    old_p[0] = 0xCD;
    
    /* Realloc to 8192 bytes (forces move) */
    void *new_p = realloc(p, 8192);
    if (!new_p)
        return -2;
    
    /* old_p is now stale; this load must fault */
    volatile uint8_t val = old_p[0];
    (void)val;
    
    free(new_p);
    return 0;  /* Should not reach here */
}

/* [4] Double free: malloc, free, free again */
int double_free(size_t size) {
    void *p = malloc(size);
    if (!p)
        return -1;
    free(p);
    /* Second free: should be a safe no-op per pvt_free_slot */
    free(p);
    
    /* Enclave should still be usable: allocate and free something else */
    void *q = malloc(32);
    if (!q)
        return -2;
    free(q);
    
    return 0;
}

/* [5] Heap exhaustion: loop malloc(64 KB) until NULL */
int heap_exhaustion(int *iters_to_null, int *realloc_ok) {
    void *ptrs[50];
    int n = 0;
    
    /* Allocate 64 KB chunks until NULL; touch both ends of each block so a
     * bogus block faults instead of passing silently. */
    n = 50;
    for (int i = 0; i < 50; i++) {
        ptrs[i] = malloc(64 * 1024);
        if (!ptrs[i]) {
            n = i;
            break;
        }
        volatile uint8_t *b = (volatile uint8_t *)ptrs[i];
        b[0] = 1;
        b[64 * 1024 - 1] = 2;
    }
    
    *iters_to_null = n;
    
    /* Free all */
    for (int i = 0; i < n; i++)
        free(ptrs[i]);
    
    /* Try a 64 KB malloc again */
    void *test = malloc(64 * 1024);
    *realloc_ok = (test != NULL);
    if (test)
        free(test);
    
    return 0;
}

/* [6] Ping: trivial ECALL to verify enclave is still usable */
int ping(void) {
    return 42;
}

/* Diagnostics for the host: the largest power-of-two block malloc still
 * returns right now, and the malloc NULL count accumulated by fuzz rounds. */
int heap_probe(unsigned long *largest_ok, unsigned long *malloc_nulls) {
    unsigned long best = 0;
    for (unsigned long sz = 16; sz <= (1UL << 22); sz <<= 1) {
        void *p = malloc(sz);
        if (!p)
            break;
        if (!__builtin_cheri_tag_get(p) || __builtin_cheri_length_get(p) < sz) {
            print_message("[heap] probe: malloc returned an untagged or short cap");
            break;
        }
        volatile uint8_t *b = (volatile uint8_t *)p;
        b[0] = 1;
        b[sz - 1] = 2;
        free(p);
        best = sz;
    }
    *largest_ok = best;
    *malloc_nulls = g_malloc_nulls;
    return 0;
}

static void dbg_hex(const char *tag, int i, unsigned long a) {
    char line[80]; int k = 0; const char *hx = "0123456789abcdef";
    while (*tag) line[k++] = *tag++;
    line[k++] = ' '; line[k++] = '0' + (i / 10); line[k++] = '0' + (i % 10);
    line[k++] = ' '; line[k++] = '0'; line[k++] = 'x';
    for (int sh = 60; sh >= 0; sh -= 4) line[k++] = hx[(a >> sh) & 15];
    line[k] = 0;
    print_message(line);
}

/* Diagnostic: allocate `count` blocks of `size` bytes, touching each; the
 * host sees how far it got before a fault or NULL. */
int big_blocks(unsigned long size, int count, int *n_ok) {
    static void *keep[64];
    *n_ok = 0;
    for (int i = 0; i < count && i < 64; i++) {
        dbg_hex("[big] malloc", i, size);
        void *p = malloc(size);
        if (!p) { dbg_hex("[big] NULL at", i, 0); break; }
        dbg_hex("[big] got", i, __builtin_cheri_address_get(p));
        volatile uint8_t *b = (volatile uint8_t *)p;
        b[0] = 1;
        b[size - 1] = 2;
        dbg_hex("[big] touched", i, __builtin_cheri_length_get(p));
        keep[i] = p;
        *n_ok = i + 1;
    }
    for (int i = 0; i < *n_ok; i++) { free(keep[i]); keep[i] = 0; }
    return 0;
}
