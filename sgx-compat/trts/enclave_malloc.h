/*
 * enclave_malloc.h - Freestanding allocator for TEE enclaves
 * Public domain / CC0
 */

#ifndef ENCLAVE_MALLOC_H
#define ENCLAVE_MALLOC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

void *malloc_temporal(size_t size);
void  free_temporal(void *ptr);

/* Allocation statistics: how many times each heap primitive was called and
 * the total user-requested bytes. Each of malloc/calloc/realloc is counted
 * separately (they are independent entry points into dlmalloc), so the total
 * number of allocation calls is n_malloc + n_calloc + n_realloc. */
struct malloc_stats {
    size_t n_malloc;         /* calls to malloc() */
    size_t n_calloc;         /* calls to calloc() */
    size_t n_realloc;        /* calls to realloc() */
    size_t n_free;           /* calls to free() */
    size_t bytes_requested;  /* sum of requested bytes (malloc+calloc+realloc) */
};

void malloc_get_stats(struct malloc_stats *out);
void malloc_reset_stats(void);

/* Heap-arena extent [*out_base, *out_end): the only region that can hold
 * temporal caps. Used to bound the PVT revocation sweep. */
void malloc_heap_extent(void **out_base, void **out_end);

#ifdef __cplusplus
}
#endif

#endif /* ENCLAVE_MALLOC_H */
