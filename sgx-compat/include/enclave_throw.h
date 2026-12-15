#pragma once
/*
 * enclave_throw.h — Redirect C++ exceptions to abort() in enclave
 * Include this in enclave builds where -fno-exceptions is set
 */
#ifdef __cplusplus
#include <stdlib.h>

/* Redirect throw to abort — exceptions not supported in enclave */
#define throw(...) abort()

/* Suppress noexcept specifiers */
//#define noexcept
//#define noexcept(x)

#endif
