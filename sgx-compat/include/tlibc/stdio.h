/* PRISM SGX-compatible runtime: the SGX SDK's view of <stdio.h> for enclave code.
 *
 * Intel's trusted libc (tlibc) has no printf, puts or FILE I/O, which is why
 * SGX sample enclaves define their own printf on top of a print OCALL.
 * Enclaves built against this runtime normally see CheriBSD's <stdio.h>, whose
 * `int printf(...)` prototype rejects such a definition when its return type
 * differs. Putting this directory on the include path before the sysroot
 * (-I$(SGX_COMPAT)/include/tlibc) gives the enclave the tlibc contract instead:
 * only the formatting functions tlibc provides. Opt-in per enclave; the
 * runtime's own weak printf/puts stay available to enclaves that do not use it.
 */
#ifndef PRISM_TLIBC_STDIO_H
#define PRISM_TLIBC_STDIO_H

#include <stddef.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EOF (-1)
#ifndef BUFSIZ
#define BUFSIZ 1024
#endif

int snprintf(char *str, size_t size, const char *format, ...);
int vsnprintf(char *str, size_t size, const char *format, va_list ap);
int sprintf(char *str, const char *format, ...);
int vsprintf(char *str, const char *format, va_list ap);
int sscanf(const char *str, const char *format, ...);
int vsscanf(const char *str, const char *format, va_list ap);

#ifdef __cplusplus
}
#endif

#endif /* PRISM_TLIBC_STDIO_H */
