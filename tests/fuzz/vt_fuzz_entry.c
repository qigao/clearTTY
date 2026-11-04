#include "vt_fuzz_oracle.h"

/* libFuzzer owns main, mutation, corpus publication and failure artifacts. */
int LLVMFuzzerTestOneInput(const uint8_t *data,size_t length) {
    return gty_test_vt_fuzz_case(data,length);
}
