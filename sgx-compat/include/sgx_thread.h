#pragma once

typedef unsigned int sgx_thread_mutex_t;
typedef unsigned int sgx_thread_cond_t;
#define SGX_THREAD_MUTEX_INITIALIZER 0
#define sgx_thread_mutex_lock(m)   (0)
#define sgx_thread_mutex_unlock(m) (0)
