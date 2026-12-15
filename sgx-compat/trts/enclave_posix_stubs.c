/*
 * enclave_posix_stubs.c — POSIX function stubs for enclave code.
 *
 * Provides the standard POSIX symbols that libraries like SQLite's Unix VFS
 * reference. These are safe no-op or error-returning implementations suitable
 * for enclaves that don't have direct filesystem/OS access.
 *
 * Equivalent to Intel SGX's sgx_tstdc POSIX layer.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <stddef.h>
#include <stdint.h>

/* ---- File I/O stubs ---- */

int open(const char *path, int flags, ...) {
    (void)path; (void)flags;
    return -1;
}

off_t lseek(int fd, off_t offset, int whence) {
    (void)fd; (void)offset; (void)whence;
    return -1;
}

int stat(const char *path, struct stat *buf) {
    (void)path; (void)buf;
    return -1;
}

int lstat(const char *path, struct stat *buf) {
    (void)path; (void)buf;
    return -1;
}

int fstat(int fd, struct stat *buf) {
    (void)fd; (void)buf;
    return -1;
}

int ftruncate(int fd, off_t length) {
    (void)fd; (void)length;
    return -1;
}

/* ---- Memory mapping stubs ---- */

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    (void)addr; (void)len; (void)prot; (void)flags; (void)fd; (void)off;
    return (void *)(intptr_t)-1;
}

/* ---- Time stubs ---- */

struct timeval;
struct timezone;
struct timespec;

int gettimeofday(struct timeval *tv, struct timezone *tz) {
    (void)tv; (void)tz;
    return 0;
}

int nanosleep(const struct timespec *req, struct timespec *rem) {
    (void)req; (void)rem;
    return 0;
}

/* ---- String/env stubs ---- */

char *strerror(int errnum) {
    (void)errnum;
    return "error";
}
