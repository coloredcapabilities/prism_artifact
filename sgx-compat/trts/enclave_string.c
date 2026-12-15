/*
 * enclave_string.c — freestanding memset/memcpy/memmove/memcmp/strlen for
 * enclaves built without libc (the template Makefiles link -nostdlib).
 *
 * The compiler emits calls to these for array initialisers, struct copies
 * and the like even when the source never names them. Without a definition
 * the shared object links with an undefined symbol that resolves to nothing
 * at run time, and the first such call jumps through a null capability: the
 * HMM then reports a CHERI fault (SGX_ERROR_ENCLAVE_LOST) at a line that
 * looks innocent. The template Makefiles now link with -Wl,-z,defs so a
 * missing definition fails at link time instead.
 *
 * memcpy/memmove copy capability-sized, aligned chunks as capabilities so
 * tags survive the copy (a byte copy would strip them).
 */

#include <stddef.h>
#include <stdint.h>

#define NO_BUILTIN __attribute__((no_builtin("memset", "memcpy", "memmove", "memcmp")))

NO_BUILTIN void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    while (n--)
        *d++ = (unsigned char)c;
    return dst;
}

NO_BUILTIN void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    const size_t cap = sizeof(void *);

    if ((((uintptr_t)d | (uintptr_t)s) & (cap - 1)) == 0) {
        while (n >= cap) {
            *(void **)d = *(void * const *)s;
            d += cap; s += cap; n -= cap;
        }
    }
    while (n--)
        *d++ = *s++;
    return dst;
}

NO_BUILTIN void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d == s || n == 0)
        return dst;
    if (d < s || d >= s + n)
        return memcpy(dst, src, n);
    /* overlapping, copy backwards */
    d += n; s += n;
    const size_t cap = sizeof(void *);
    if ((((uintptr_t)d | (uintptr_t)s) & (cap - 1)) == 0) {
        while (n >= cap) {
            d -= cap; s -= cap; n -= cap;
            *(void **)d = *(void * const *)s;
        }
    }
    while (n--)
        *--d = *--s;
    return dst;
}

NO_BUILTIN int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}
