/*
 * enclave_cxx.cpp — C++ runtime for PRISM enclaves.
 */
#include <stddef.h>
#include <stdlib.h>

extern "C" {
void *malloc(size_t size);
void free(void *ptr);
size_t strlen(const char *s);
void *memmove(void *dst, const void *src, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *s, int c, size_t n);
int memcmp(const void *s1, const void *s2, size_t n);
void *memchr(const void *s, int c, size_t n);
}

/* operator new/delete backed by enclave malloc — abort on OOM */
void *operator new(size_t size) {
    void *p = malloc(size);
    if (!p) abort();
    return p;
}
void *operator new[](size_t size) {
    void *p = malloc(size);
    if (!p) abort();
    return p;
}
void  operator delete(void *p) noexcept { free(p); }
void  operator delete[](void *p) noexcept { free(p); }
void  operator delete(void *p, size_t) noexcept { free(p); }
void  operator delete[](void *p, size_t) noexcept { free(p); }

/* __libcpp_verbose_abort — bounds check failures */
extern "C" int printf(const char *, ...);
_LIBCPP_BEGIN_NAMESPACE_STD
[[noreturn]] void __libcpp_verbose_abort(const char *fmt, ...) {
    printf("[Enclave]: libcpp_verbose_abort called\n");
    abort();
}
_LIBCPP_END_NAMESPACE_STD

/* Pure virtual / static guard / atexit stubs */
extern "C" void __cxa_pure_virtual(void) { abort(); }
extern "C" int __cxa_guard_acquire(long long *g) { return !*((char *)g); }
extern "C" void __cxa_guard_release(long long *g) { *((char *)g) = 1; }
extern "C" void __cxa_guard_abort(long long *) {}
extern "C" int __cxa_atexit(void (*)(void *), void *, void *) { return 0; }

/* Explicit template instantiation for std::string */
#include <string>
template class std::basic_string<char>;

/* std::to_string — normally in libc++.so, unavailable via dynamic relocation */
_LIBCPP_BEGIN_NAMESPACE_STD
string to_string(int val) {
    char buf[16];
    bool neg = val < 0;
    if (neg) val = -val;
    int i = 0;
    do { buf[i++] = '0' + (val % 10); val /= 10; } while (val);
    if (neg) buf[i++] = '-';
    string s(i, '\0');
    for (int j = 0; j < i; j++) s[j] = buf[i - 1 - j];
    return s;
}
_LIBCPP_END_NAMESPACE_STD
