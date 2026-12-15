/*
 * enclave_libc_stubs.c — Stubs for libc/libc++ internals needed by enclave code.
 * Single-threaded enclave, no locale, no stdio beyond snprintf.
 *
 * These satisfy link-time references pulled in by CheriBSD's libc.a objects
 * (vfprintf, strtol, etc.) and libc++ (unwind, locale).
 */
#include <stddef.h>
#include <stdint.h>

extern void *malloc(size_t);
extern void free(void *);
extern void *realloc(void *, size_t);
extern void abort(void);
extern void *memcpy(void *, const void *, size_t);
extern size_t strlen(const char *);

/* ---- Threading stubs ---- */
int __isthreaded = 0;
void _flockfile(void *fp) {}
void _funlockfile(void *fp) {}

/* ---- stdio internals (pulled by vfprintf.o / snprintf.o) ---- */
int __sdidinit = 1;
void __sinit(void) {}
void __smakebuf(void *fp) {}
int _swrite(void *cookie, const char *buf, int n) { return n; }
int __fflush(void *fp) { return 0; }
int __use_xprintf = 0;

/* ---- pthread cancel/cleanup stubs ---- */
void ___pthread_cleanup_push_imp(void *r, void (*f)(void*), void *a) {}
void ___pthread_cleanup_pop_imp(int e) {}
void __stdio_cancel_cleanup(void *a) {}

/* Locale stubs are in enclave_locale_stubs.cpp */

/* ---- printf internals (dtoa, xvprintf) ---- */
int __xvprintf(void *fp, const char *fmt, void *ap) { return 0; }
void *__find_arguments(const char *f, void *a, void **b) { return NULL; }
void __freedtoa(char *s) {}
char *__dtoa(double d, int mode, int ndigits, int *decpt, int *sign, char **rve) {
    static char z[] = "0";
    *decpt = 0; *sign = 0; if (rve) *rve = z + 1;
    return z;
}
char *__ldtoa(long double *ld, int mode, int ndigits, int *decpt, int *sign, char **rve) {
    return __dtoa((double)*ld, mode, ndigits, decpt, sign, rve);
}
char *__hdtoa(double d, const char *xdigs, int ndigits, int *decpt, int *sign, char **rve) {
    return __dtoa(d, 0, ndigits, decpt, sign, rve);
}
char *__hldtoa(long double d, const char *xdigs, int ndigits, int *decpt, int *sign, char **rve) {
    return __dtoa((double)d, 0, ndigits, decpt, sign, rve);
}

/* ---- strerror ---- */
char *__strerror_rl(int errnum, char *strerrbuf, size_t buflen, void *locale) {
    if (buflen > 0) strerrbuf[0] = '\0';
    return strerrbuf;
}

/* ---- wchar stubs ---- */
size_t wcrtomb(char *s, unsigned int wc, void *ps) {
    if (s) { *s = (char)wc; return 1; }
    return 1;
}
size_t wcsrtombs(char *dst, const unsigned int **src, size_t len, void *ps) {
    return 0;
}

/* ---- strdup / strndup ---- */
char *strdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *d = (char *)malloc(len);
    if (d) memcpy(d, s, len);
    return d;
}

char *strndup(const char *s, size_t maxlen) {
    size_t len = strlen(s);
    if (len > maxlen) len = maxlen;
    char *d = (char *)malloc(len + 1);
    if (d) { memcpy(d, s, len); d[len] = '\0'; }
    return d;
}

/* ---- reallocf ---- */
void *reallocf(void *ptr, size_t size) {
    void *r = realloc(ptr, size);
    if (r == NULL && size != 0) free(ptr);
    return r;
}

/* ---- strchrnul (libc internal) ---- */
char *__strchrnul(const char *s, int c) {
    while (*s && *s != (char)c)
        s++;
    return (char *)s;
}

/* ---- Unwind stubs (libc++.a references libunwind; we use -fno-exceptions) ---- */
void _Unwind_Resume(void *exc) { abort(); }
void _Unwind_Resume_or_Rethrow(void *exc) { abort(); }
void _Unwind_DeleteException(void *exc) {}
void *_Unwind_GetLanguageSpecificData(void *ctx) { return (void*)0; }
uintptr_t _Unwind_GetIP(void *ctx) { return 0; }
void _Unwind_SetIP(void *ctx, uintptr_t ip) {}
void _Unwind_SetGR(void *ctx, int reg, uintptr_t val) {}
uintptr_t _Unwind_GetRegionStart(void *ctx) { return 0; }
int _Unwind_RaiseException(void *exc) { abort(); return 0; }
int _Unwind_GetIPInfo(void *ctx, int *ip_before_insn) { if (ip_before_insn) *ip_before_insn = 0; return 0; }
int _Unwind_Backtrace(void *fn, void *arg) { return 0; }
uintptr_t _Unwind_GetDataRelBase(void *ctx) { return 0; }
uintptr_t _Unwind_GetTextRelBase(void *ctx) { return 0; }
