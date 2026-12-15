#pragma once
#include <stdint.h>
#include <stddef.h>
#include "sgx_error.h"

#ifdef __cplusplus
extern "C" {
#endif

sgx_status_t sgx_read_rand(uint8_t *buf, size_t size);

#ifdef __cplusplus
}
#endif
