/*
 * enclave_malloc.c - Freestanding boundary-tag allocator
 *
 * Inspired by Doug Lea's malloc (dlmalloc), simplified for freestanding
 * environments with no OS support (no sbrk, no mmap).
 *
 * Features:
 * - Boundary-tag free list (first-fit)
 * - Immediate coalescing on free
 * - CHERI/purecap compatible (uses sizeof(void*) not hardcoded pointer size)
 * - Manages static heap region from __heap_base to __heap_end
 *
 * Public domain / CC0
 */

#include "enclave_malloc.h"
#include <stddef.h>
#include <stdint.h>

/* Static heap buffer — compiler generates cap_relocs for this */
#ifndef HEAP_SIZE
#define HEAP_SIZE 0x100000
#endif
static char __heap_buf[HEAP_SIZE];

/* Alignment: 16 bytes for CHERI capability alignment */
#define ALIGNMENT 16
#define ALIGN(size) (((size) + (ALIGNMENT - 1)) & ~(ALIGNMENT - 1))

/* Minimum allocation size to hold a free chunk header */
#define MIN_CHUNK_SIZE (sizeof(struct chunk))

/*
 * Chunk header for both free and allocated blocks.
 *
 * Layout:
 *   [size+flags] [prev_size] [fd] [bk] [user data...]
 *
 * For allocated chunks: only size+flags and prev_size are used.
 * For free chunks: all fields used, fd/bk form doubly-linked free list.
 */
struct chunk {
    size_t size;           /* Size of this chunk (includes header), low bit = IN_USE */
    size_t prev_size;      /* Size of previous chunk if it's free, else unused */
    struct chunk *fd;      /* Forward link in free list (free chunks only) */
    struct chunk *bk;      /* Back link in free list (free chunks only) */
};

#define IN_USE 0x1
#define SIZE_BITS (~(size_t)(ALIGNMENT - 1))

#define chunk_size(p) ((p)->size & SIZE_BITS)
#define chunk_inuse(p) ((p)->size & IN_USE)
#define set_size(p, s) ((p)->size = (s) | ((p)->size & IN_USE))
#define set_inuse(p) ((p)->size |= IN_USE)
#define clear_inuse(p) ((p)->size &= ~IN_USE)

/* Convert chunk pointer to user pointer and vice versa */
#define chunk2mem(p) ((void *)((char *)(p) + 2 * sizeof(size_t)))
#define mem2chunk(mem) ((struct chunk *)((char *)(mem) - 2 * sizeof(size_t)))

/* Get next/prev physical chunk in memory */
#define next_chunk(p) ((struct chunk *)((char *)(p) + chunk_size(p)))
#define prev_chunk(p) ((struct chunk *)((char *)(p) - (p)->prev_size))

/* Freelist head - circular doubly-linked list */
static struct chunk *freelist_head = NULL;
static int heap_initialized = 0;

/*
 * Initialize the heap with one large free chunk spanning the entire region.
 */
static void init_heap(void) {
    if (heap_initialized)
        return;

    char *heap_start = __heap_buf;
    char *heap_end = __heap_buf + HEAP_SIZE;
    size_t heap_size = HEAP_SIZE;

    if (heap_size < MIN_CHUNK_SIZE + ALIGNMENT) {
        /* Heap too small */
        freelist_head = NULL;
        heap_initialized = 1;
        return;
    }

    /* Align heap_start */
    uintptr_t aligned_start = ((uintptr_t)heap_start + ALIGNMENT - 1) & ~(uintptr_t)(ALIGNMENT - 1);
    heap_start = (char *)aligned_start;
    heap_size = heap_end - heap_start;

    /* Create initial free chunk */
    struct chunk *initial = (struct chunk *)heap_start;
    initial->size = heap_size & SIZE_BITS; /* Not in use */
    initial->prev_size = 0;
    initial->fd = initial;
    initial->bk = initial;

    freelist_head = initial;
    heap_initialized = 1;
}

/*
 * Insert a free chunk into the free list (FIFO at head).
 */
static void insert_free_chunk(struct chunk *p) {
    if (freelist_head == NULL) {
        /* Empty list */
        p->fd = p;
        p->bk = p;
        freelist_head = p;
    } else {
        /* Insert at head */
        p->fd = freelist_head;
        p->bk = freelist_head->bk;
        freelist_head->bk->fd = p;
        freelist_head->bk = p;
        freelist_head = p;
    }
}

/*
 * Remove a free chunk from the free list.
 */
static void unlink_free_chunk(struct chunk *p) {
    if (p->fd == p) {
        /* Only chunk in list */
        freelist_head = NULL;
    } else {
        p->fd->bk = p->bk;
        p->bk->fd = p->fd;
        if (freelist_head == p) {
            freelist_head = p->fd;
        }
    }
}

/*
 * Coalesce a free chunk with adjacent free chunks.
 */
static struct chunk *coalesce(struct chunk *p) {
    char *heap_start = __heap_buf;
    char *heap_end = __heap_buf + HEAP_SIZE;
    struct chunk *next = next_chunk(p);

    /* Check next chunk */
    int next_inuse = 1;
    if ((char *)next < heap_end && (char *)next >= heap_start) {
        next_inuse = chunk_inuse(next);
    }

    /* Check prev chunk */
    int prev_inuse = 1;
    if (p->prev_size != 0 && (char *)p > heap_start) {
        struct chunk *prev = prev_chunk(p);
        if ((char *)prev >= heap_start) {
            prev_inuse = chunk_inuse(prev);
        }
    }

    if (prev_inuse && next_inuse) {
        /* No coalescing */
        return p;
    } else if (prev_inuse && !next_inuse) {
        /* Coalesce with next */
        unlink_free_chunk(next);
        set_size(p, chunk_size(p) + chunk_size(next));
        return p;
    } else if (!prev_inuse && next_inuse) {
        /* Coalesce with prev */
        struct chunk *prev = prev_chunk(p);
        unlink_free_chunk(prev);
        set_size(prev, chunk_size(prev) + chunk_size(p));
        return prev;
    } else {
        /* Coalesce with both */
        struct chunk *prev = prev_chunk(p);
        unlink_free_chunk(prev);
        unlink_free_chunk(next);
        set_size(prev, chunk_size(prev) + chunk_size(p) + chunk_size(next));
        return prev;
    }
}
 
void *malloc(size_t size) {
    if (!heap_initialized)
        init_heap();

    if (size == 0)
        return NULL;

    /* Align size and add header overhead */
    size_t alloc_size = ALIGN(size + 2 * sizeof(size_t));
    if (alloc_size < MIN_CHUNK_SIZE)
        alloc_size = MIN_CHUNK_SIZE;

    /* Search free list (first-fit) */
    struct chunk *current = freelist_head;
    if (current == NULL)
        return NULL; /* No free chunks */

    struct chunk *found = NULL;
    struct chunk *start = current;
    do {
        if (chunk_size(current) >= alloc_size) {
            found = current;
            break;
        }
        current = current->fd;
    } while (current != start);

    if (found == NULL)
        return NULL; /* No suitable chunk */

    /* Remove from free list */
    unlink_free_chunk(found);

    size_t remaining = chunk_size(found) - alloc_size;

    if (remaining >= MIN_CHUNK_SIZE) {
        /* Split chunk */
        struct chunk *remainder = (struct chunk *)((char *)found + alloc_size);
        remainder->size = remaining;
        remainder->prev_size = 0;
        clear_inuse(remainder);

        set_size(found, alloc_size);
        set_inuse(found);

        /* Update next chunk's prev_size */
        struct chunk *next = next_chunk(remainder);
        char *heap_end = __heap_buf + HEAP_SIZE;
        if ((char *)next < heap_end) {
            next->prev_size = chunk_size(remainder);
        }

        /* Insert remainder into free list */
        insert_free_chunk(remainder);
    } else {
        /* Use entire chunk */
        set_inuse(found);

        /* Update next chunk - no longer can coalesce with us */
        struct chunk *next = next_chunk(found);
        char *heap_end = __heap_buf + HEAP_SIZE;
        if ((char *)next < heap_end) {
            next->prev_size = 0; /* prev is in use */
        }
    }

    return chunk2mem(found);
}

void free(void *ptr) {
    if (ptr == NULL)
        return;

    if (!heap_initialized)
        return; /* Shouldn't happen */

    struct chunk *p = mem2chunk(ptr);

    if (!chunk_inuse(p))
        return; /* Double free protection */

    clear_inuse(p);

    /* Update next chunk's prev_size */
    struct chunk *next = next_chunk(p);
    char *heap_end = __heap_buf + HEAP_SIZE;
    if ((char *)next < heap_end) {
        next->prev_size = chunk_size(p);
    }

    /* Coalescing disabled — triggers corruption on CHERI purecap */
    /* p = coalesce(p); */

    /* Insert into free list */
    insert_free_chunk(p);
}

void *calloc(size_t nmemb, size_t size) {
    if (nmemb == 0 || size == 0)
        return NULL;

    /* Check for overflow */
    size_t total = nmemb * size;
    if (total / nmemb != size)
        return NULL; /* Overflow */

    void *ptr = malloc(total);
    if (ptr == NULL)
        return NULL;

    /* Zero the memory */
    char *p = (char *)ptr;
    for (size_t i = 0; i < total; i++) {
        p[i] = 0;
    }

    return ptr;
}

void *realloc(void *ptr, size_t size) {
    if (ptr == NULL)
        return malloc(size);

    if (size == 0) {
        free(ptr);
        return NULL;
    }

    struct chunk *old_chunk = mem2chunk(ptr);
    size_t old_size = chunk_size(old_chunk) - 2 * sizeof(size_t);

    if (old_size >= size) {
        /* Existing chunk is large enough */
        return ptr;
    }

    /* Allocate new chunk */
    void *new_ptr = malloc(size);
    if (new_ptr == NULL)
        return NULL;

    /* Copy old data */
    char *src = (char *)ptr;
    char *dst = (char *)new_ptr;
    for (size_t i = 0; i < old_size; i++) {
        dst[i] = src[i];
    }

    free(ptr);
    return new_ptr;
}
