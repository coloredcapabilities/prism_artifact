/*
 * Minimal stubs for libc/libm dependencies in freestanding enclave environment.
 *
 * These provide the absolute minimum implementation needed for libc.a and libm.a
 * objects to link in enclave context. Full implementations are not needed because:
 * - Enclaves run in userspace but without syscall access
 * - No file I/O or complex error handling
 * - Math operations use hardware FPU (no FP exception raising needed)
 */

#include <stddef.h>
#include <stdint.h>

/* errno support - libc functions set errno on error */
static int __enclave_errno = 0;

int *__error(void) {
    return &__enclave_errno;
}

/* Floating-point environment stubs - libm uses these */

/* Return current rounding mode (always round-to-nearest for simplicity) */
int __fe_getround(void) {
    return 0;  /* FE_TONEAREST */
}

/* Raise inexact exception - no-op in enclave (no FP traps) */
void __fe_raise_inexact(void) {
    /* No-op: enclaves don't handle FP exceptions */
}

/* Abort - texit with the immediate caller's address in a0.
 * __tee_abort_exit_with_caller (trampoline) returns to the host with
 * a0 = (0xDEAD << 48) | (caller & 0xFFFFFFFFFFFF); the urts maps that to
 * SGX_ERROR_ENCLAVE_CRASHED. Only the direct return address is reported
 * (no stack walk), so for an assert() it is the address inside __assert. */
void abort(void) {
    extern void __tee_abort_exit_with_caller(unsigned long caller) __attribute__((noreturn));
    unsigned long caller = __builtin_cheri_address_get(__builtin_return_address(0));
    __tee_abort_exit_with_caller(caller);
    __builtin_unreachable();
}

/* Assert failure */
void __assert(const char *func, const char *file, int line, const char *expr) {
    extern int printf(const char *, ...);
    printf("[Enclave]: ASSERT FAILED: %s (%s:%d) %s\n", expr, file, line, func);
    abort();
}

/* C++ pure virtual call handler (weak — overridden by enclave_cxx.cpp) */
__attribute__((weak)) void __cxa_pure_virtual(void) {
    abort();
}

/* Thread-local storage (TLS) stubs - not used in single-threaded enclaves */
void *__tls_get_addr(size_t *ti) {
    static char dummy[64];
    return dummy;
}

/* Stack protector stubs - enclaves may have stack canaries from compiler */
#ifdef __LP64__
uintptr_t __stack_chk_guard = 0xdeadbeefcafebabeUL;
#else
uintptr_t __stack_chk_guard = 0xcafebabeUL;
#endif

void __stack_chk_fail(void) {
    abort();
}

/* _init/_fini intentionally NOT provided — CheriBSD dlopen rejects .so with these */

/* getpagesize - return fixed page size for RISC-V */
int getpagesize(void) {
    return 4096;
}

/* isspace - used by strtol family */
int isspace(int c) {
    return (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v');
}

/* isdigit - used by strtol family */
int isdigit(int c) {
    return (c >= '0' && c <= '9');
}

/* isalpha - used by strtol family */
int isalpha(int c) {
    return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
}

/* isalnum - used by strtol family */
int isalnum(int c) {
    return isalpha(c) || isdigit(c);
}

/* isupper - used by strtol family */
int isupper(int c) {
    return (c >= 'A' && c <= 'Z');
}

/* islower - used by strtol family */
int islower(int c) {
    return (c >= 'a' && c <= 'z');
}

/* tolower - used by case-insensitive string functions */
int tolower(int c) {
    if (isupper(c)) {
        return c + ('a' - 'A');
    }
    return c;
}

/* toupper - used by case-insensitive string functions */
int toupper(int c) {
    if (islower(c)) {
        return c - ('a' - 'A');
    }
    return c;
}

/* explicit_bzero - used by libmd sha256c.o */
void explicit_bzero(void *buf, size_t len) {
    volatile unsigned char *p = (volatile unsigned char *)buf;
    while (len--) *p++ = 0;
}
