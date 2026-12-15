/*
 * regleak_test enclave. All ECALLs are implemented in Enclave/canary.S
 * (purecap assembly) because the test is about the exact register file at
 * the moment of exit; this file only exists so the Makefile has a C unit and
 * the EDL-generated dispatcher has a translation unit to link against.
 */
#include "Enclave_t.h"
