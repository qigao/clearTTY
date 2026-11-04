#ifndef CLEARTTY_TEST_VT_FUZZ_ORACLE_H
#define CLEARTTY_TEST_VT_FUZZ_ORACLE_H
#include <stddef.h>
#include <stdint.h>

enum { GTY_TEST_VT_FUZZ_INPUT_BYTES = 4096 };
/* Borrow data synchronously. Each admitted case destroys both independent
 * terminal owners before returning; invariant failures terminate with evidence.
 * Inputs outside [3, GTY_TEST_VT_FUZZ_INPUT_BYTES] are not admitted. */
int gty_test_vt_fuzz_case(const uint8_t *data,size_t length);
#endif
