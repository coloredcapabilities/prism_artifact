#ifndef ENCLAVE_MATH_H
#define ENCLAVE_MATH_H

/* Minimal math library for freestanding enclaves (no libc) */

__attribute__((visibility("hidden"))) double fabs(double x);
__attribute__((visibility("hidden"))) double sqrt(double x);
__attribute__((visibility("hidden"))) double pow(double x, double y);

#endif /* ENCLAVE_MATH_H */
