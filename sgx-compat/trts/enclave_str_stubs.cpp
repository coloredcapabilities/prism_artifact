/*
 * enclave_str_stubs.cpp — C++ runtime stubs, TLS-free strto and printf,
 * and enclave-specific I/O for PRISM enclaves.
 *
 * The real libc strtol/snprintf/vfprintf use TLS (__thread_locale) which
 * cannot link in -nostdlib shared enclaves. We provide TLS-free versions here.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdlib.h>

extern "C" {

/* ---- C++ exception redirects to abort with caller info ---- */
extern "C" void __tee_abort_exit_with_caller(unsigned long) __attribute__((noreturn));

void __cxa_throw(void*, void*, void(*)(void*)) {
    unsigned long caller = __builtin_cheri_address_get(__builtin_return_address(0));
    __tee_abort_exit_with_caller(caller);
}
void __cxa_rethrow(void) { abort(); }
void *__cxa_allocate_exception(size_t) {
    unsigned long caller = __builtin_cheri_address_get(__builtin_return_address(0));
    __tee_abort_exit_with_caller(caller);
    return nullptr;
}
void __cxa_free_exception(void*) { abort(); }
void __cxa_begin_catch(void*) { abort(); }
void __cxa_end_catch(void) { abort(); }
int __gxx_personality_v0() { abort(); return 0; }

} /* end extern "C" for C++ stubs below */

/* ---- C++ runtime stubs (must use C++ linkage for mangling) ---- */
namespace std {
    void terminate() { abort(); }
    typedef void (*new_handler)();
    new_handler get_new_handler() noexcept { return nullptr; }
    class bad_alloc { public: bad_alloc() {} ~bad_alloc() {} };
    class logic_error { public: logic_error(const char*); ~logic_error(); };
    class length_error : public logic_error { public: length_error(const char* s); ~length_error(); };
    class out_of_range : public logic_error { public: out_of_range(const char* s); ~out_of_range(); };
    class runtime_error { public: runtime_error(const char*); ~runtime_error(); };
    class overflow_error : public runtime_error { public: overflow_error(const char* s); ~overflow_error(); };
    class invalid_argument : public logic_error { public: invalid_argument(const char* s); ~invalid_argument(); };
    class bad_array_new_length : public bad_alloc { public: bad_array_new_length(); ~bad_array_new_length(); };

    __attribute__((noinline)) logic_error::logic_error(const char*) {}
    __attribute__((noinline)) logic_error::~logic_error() {}
    __attribute__((noinline)) length_error::length_error(const char* s) : logic_error(s) {}
    __attribute__((noinline)) length_error::~length_error() {}
    __attribute__((noinline)) out_of_range::out_of_range(const char* s) : logic_error(s) {}
    __attribute__((noinline)) out_of_range::~out_of_range() {}
    __attribute__((noinline)) runtime_error::runtime_error(const char*) {}
    __attribute__((noinline)) runtime_error::~runtime_error() {}
    __attribute__((noinline)) overflow_error::overflow_error(const char* s) : runtime_error(s) {}
    __attribute__((noinline)) overflow_error::~overflow_error() {}
    __attribute__((noinline)) invalid_argument::invalid_argument(const char* s) : logic_error(s) {}
    __attribute__((noinline)) invalid_argument::~invalid_argument() {}
    __attribute__((noinline)) bad_array_new_length::bad_array_new_length() {}
    __attribute__((noinline)) bad_array_new_length::~bad_array_new_length() {}
}

/* ---- std::__next_prime ----
 * Normally in libc++.so but the enclave cannot use dynamic relocations. */
namespace std {
inline namespace __1 {

size_t __next_prime(size_t n) {
    if (n <= 2) return 2;
    if (n <= 3) return 3;
    if (!(n & 1)) n++;
    for (;; n += 2) {
        bool is_prime = true;
        for (size_t d = 3; d * d <= n; d += 2)
            if (n % d == 0) { is_prime = false; break; }
        if (is_prime) return n;
    }
}

} // inline namespace __1
} // namespace std

extern "C" {
void *aligned_alloc(size_t align, size_t size) { (void)align; return malloc(size); }

/* ---- wchar stubs (unused but referenced by libc++) ---- */
size_t wcslen(const wchar_t *s) { size_t n = 0; while (s[n]) n++; return n; }
const wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{ for (size_t i = 0; i < n; i++) if (s[i] == c) return &s[i]; return nullptr; }
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n)
{ for (size_t i = 0; i < n; i++) { if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1; } return 0; }
int swprintf(wchar_t*, size_t, const wchar_t*, ...) { return 0; }

/* ---- strtof/strtod/strtold ---- */
float strtof(const char *s, char **end) { (void)s; if(end) *end=(char*)s; return 0.0f; }
double strtod(const char *s, char **end) { (void)s; if(end) *end=(char*)s; return 0.0; }
long double strtold(const char *s, char **end) { (void)s; if(end) *end=(char*)s; return 0.0L; }

/* ---- wcsto* stubs ---- */
long wcstol(const wchar_t*, wchar_t**, int) { return 0; }
unsigned long wcstoul(const wchar_t*, wchar_t**, int) { return 0; }
long long wcstoll(const wchar_t*, wchar_t**, int) { return 0; }
unsigned long long wcstoull(const wchar_t*, wchar_t**, int) { return 0; }
float wcstof(const wchar_t*, wchar_t**) { return 0.0f; }
double wcstod(const wchar_t*, wchar_t**) { return 0.0; }
long double wcstold(const wchar_t*, wchar_t**) { return 0.0L; }

/* ---- strtoul family (TLS-free) ---- */
unsigned long strtoul(const char *s, char **end, int base)
{
    unsigned long val = 0;
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    const char *start = s;
    while (*s) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        else break;
        if (d >= base) break;
        val = val * base + d;
        s++;
    }
    if (s == start) s = (const char*)s;
    if (end) *end = (char *)s;
    return neg ? (unsigned long)(-(long)val) : val;
}

long strtol(const char *s, char **end, int base)
{
    return (long)strtoul(s, end, base);
}

unsigned long long strtoull(const char *s, char **end, int base)
{
    unsigned long long val = 0;
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    const char *start = s;
    while (*s) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        else break;
        if (d >= base) break;
        val = val * base + d;
        s++;
    }
    (void)start;
    if (end) *end = (char *)s;
    return neg ? (unsigned long long)(-(long long)val) : val;
}

long long strtoll(const char *s, char **end, int base)
{
    return (long long)strtoull(s, end, base);
}

uintmax_t strtoumax(const char *s, char **end, int base)
{
    return (uintmax_t)strtoull(s, end, base);
}

intmax_t strtoimax(const char *s, char **end, int base)
{
    return (intmax_t)strtoll(s, end, base);
}

/* ---- snprintf/vsnprintf (TLS-free) ---- */
static int fmt_uint(char *buf, int size, unsigned long long val, int base, int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[64];
    int i = 0;
    if (val == 0) { tmp[i++] = '0'; }
    while (val) { tmp[i++] = digits[val % base]; val /= base; }
    int len = i;
    for (int j = 0; j < len && size > 0; j++, size--)
        buf[j] = tmp[len - 1 - j];
    return len;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    size_t pos = 0;
    while (*fmt) {
        if (*fmt != '%') {
            if (pos + 1 < size) buf[pos] = *fmt;
            pos++; fmt++;
            continue;
        }
        fmt++;
        int zero_pad = 0, width = 0, longflag = 0;
        if (*fmt == '0') { zero_pad = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt++ - '0'); }
        if (*fmt == 'l') { longflag = 1; fmt++; if (*fmt == 'l') { longflag = 2; fmt++; } }
        else if (*fmt == 'z') { longflag = 1; fmt++; }
        char tmp[64];
        int len = 0;
        char pad = zero_pad ? '0' : ' ';
        switch (*fmt++) {
        case 'd': case 'i': {
            long long v = longflag >= 2 ? va_arg(ap, long long) : longflag == 1 ? (long long)va_arg(ap, long) : (long long)va_arg(ap, int);
            if (v < 0) {
                if (pos + 1 < size) buf[pos] = '-';
                pos++; v = -v;
            }
            len = fmt_uint(tmp, 64, (unsigned long long)v, 10, 0);
            for (int i = len; i < width; i++) { if (pos + 1 < size) buf[pos] = pad; pos++; }
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            break; }
        case 'u': {
            unsigned long long uv = longflag >= 2 ? va_arg(ap, unsigned long long) : longflag == 1 ? (unsigned long long)va_arg(ap, unsigned long) : (unsigned long long)va_arg(ap, unsigned);
            len = fmt_uint(tmp, 64, uv, 10, 0);
            for (int i = len; i < width; i++) { if (pos + 1 < size) buf[pos] = pad; pos++; }
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            break; }
        case 'x': {
            unsigned long long xv = longflag >= 2 ? va_arg(ap, unsigned long long) : longflag == 1 ? (unsigned long long)va_arg(ap, unsigned long) : (unsigned long long)va_arg(ap, unsigned);
            len = fmt_uint(tmp, 64, xv, 16, 0);
            for (int i = len; i < width; i++) { if (pos + 1 < size) buf[pos] = pad; pos++; }
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            break; }
        case 'X': {
            unsigned long long Xv = longflag >= 2 ? va_arg(ap, unsigned long long) : longflag == 1 ? (unsigned long long)va_arg(ap, unsigned long) : (unsigned long long)va_arg(ap, unsigned);
            len = fmt_uint(tmp, 64, Xv, 16, 1);
            for (int i = len; i < width; i++) { if (pos + 1 < size) buf[pos] = pad; pos++; }
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            break; }
        case 'p': {
            if (pos + 1 < size) buf[pos] = '0'; pos++;
            if (pos + 1 < size) buf[pos] = 'x'; pos++;
            len = fmt_uint(tmp, 64, (unsigned long long)(uintptr_t)va_arg(ap, void*), 16, 0);
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            break; }
        case 's': {
            const char *sv = va_arg(ap, const char *);
            if (!sv) sv = "(null)";
            while (*sv) { if (pos + 1 < size) buf[pos] = *sv; pos++; sv++; }
            break; }
        case 'f': case 'F': {
            double fv = va_arg(ap, double);
            if (fv < 0) { if (pos + 1 < size) buf[pos] = '-'; pos++; fv = -fv; }
            unsigned long long ipart = (unsigned long long)fv;
            double frac = fv - (double)ipart;
            len = fmt_uint(tmp, 64, ipart, 10, 0);
            for (int i = len; i < width; i++) { if (pos + 1 < size) buf[pos] = pad; pos++; }
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            if (pos + 1 < size) buf[pos] = '.'; pos++;
            for (int d = 0; d < 6; d++) {
                frac *= 10.0;
                int digit = (int)frac;
                frac -= digit;
                if (pos + 1 < size) buf[pos] = '0' + digit;
                pos++;
            }
            break; }
        case 'e': case 'E': case 'g': case 'G': {
            double fv = va_arg(ap, double);
            if (fv < 0) { if (pos + 1 < size) buf[pos] = '-'; pos++; fv = -fv; }
            int exp = 0;
            if (fv != 0.0) {
                while (fv >= 10.0) { fv /= 10.0; exp++; }
                while (fv < 1.0) { fv *= 10.0; exp--; }
            }
            unsigned long long ipart = (unsigned long long)fv;
            double frac = fv - (double)ipart;
            len = fmt_uint(tmp, 64, ipart, 10, 0);
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            if (pos + 1 < size) buf[pos] = '.'; pos++;
            for (int d = 0; d < 5; d++) {
                frac *= 10.0;
                int digit = (int)frac;
                frac -= digit;
                if (pos + 1 < size) buf[pos] = '0' + digit;
                pos++;
            }
            if (pos + 1 < size) buf[pos] = 'e'; pos++;
            if (exp < 0) { if (pos + 1 < size) buf[pos] = '-'; pos++; exp = -exp; }
            else { if (pos + 1 < size) buf[pos] = '+'; pos++; }
            len = fmt_uint(tmp, 64, (unsigned long long)exp, 10, 0);
            if (len < 2) { if (pos + 1 < size) buf[pos] = '0'; pos++; }
            for (int i = 0; i < len; i++) { if (pos + 1 < size) buf[pos] = tmp[i]; pos++; }
            break; }
        case 'c':
            if (pos + 1 < size) buf[pos] = (char)va_arg(ap, int);
            pos++;
            break;
        case '%':
            if (pos + 1 < size) buf[pos] = '%';
            pos++;
            break;
        default:
            if (pos + 1 < size) buf[pos] = '?';
            pos++;
            break;
        }
    }
    if (size > 0) buf[pos < size ? pos : size - 1] = '\0';
    return (int)pos;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}

/* vfprintf and vfscanf — stub, enclave has no FILE* I/O */
typedef struct _iobuf FILE;
int vfprintf(FILE *f, const char *fmt, va_list ap)
{
    (void)f; (void)fmt; (void)ap;
    return 0;
}
int vfscanf(FILE *f, const char *fmt, va_list ap)
{
    (void)f; (void)fmt; (void)ap;
    return 0;
}

/* ---- printf/puts via OCALL trampoline ---- */
extern void *__tee_get_ocall_buf(void);
extern void __tee_ocall_exit(void);

static void __do_ocall_print(const char *str)
{
    uint8_t *buf = (uint8_t *)__tee_get_ocall_buf();
    if (!buf) return;
    *(uint64_t *)(buf + 0) = 0; /* OCALL_OCALL_PRINT_STRING */
    size_t len = 0;
    while (str[len]) len++;
    len++;
    char *dst = (char *)(buf + 16);
    for (size_t i = 0; i < len; i++) dst[i] = str[i];
    __tee_ocall_exit();
}

/* Weak, like the rest of the libc subset an enclave may override: Intel's
 * tlibc has no printf and SGX sample enclaves define their own (int printf
 * routed to a print OCALL); such a definition must win over this default. */
__attribute__((weak)) int printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    __do_ocall_print(buf);
    return r;
}

__attribute__((weak)) int puts(const char *s)
{
    char buf[512];
    size_t i = 0;
    while (s[i] && i < 510) { buf[i] = s[i]; i++; }
    buf[i++] = '\n';
    buf[i] = '\0';
    __do_ocall_print(buf);
    return 0;
}

} /* extern "C" */
