#include <tinytest.h>
#include <cmeta_fs.h>
#include <stdint.h>
#include <string.h>
#include "vt_fuzz_oracle.h"
enum { VT_MUTATION_BYTES = GTY_TEST_VT_FUZZ_INPUT_BYTES, VT_MUTATIONS_PER_SEED = 1000 };
/* Deterministic mutation data, not a security RNG. Unsigned modulo arithmetic
 * is intentional. Source corpus is read-only; every mutation is disposable. */
static uint32_t next_value(uint32_t *state) {
    uint32_t value = *state; value ^= value << 13u; value ^= value >> 17u; value ^= value << 5u;
    *state = value; return value;
}
static size_t mutate(uint8_t *out,const uint8_t *seed,size_t length,uint32_t *state) {
    static const uint8_t alphabet[] = "\x1b[?<>;:0123456789umHJK@PSTrhlABCDEfn$\r\n\t\b\x07\\_G=,+/wAQ";
    memcpy(out,seed,length);
    size_t header = next_value(state)%3u;
    out[header] ^= (uint8_t)next_value(state);
    const unsigned edits = 1u+next_value(state)%8u;
    for (unsigned edit = 0u; edit < edits; ++edit) {
        size_t position = 3u+next_value(state)%(length-2u);
        unsigned operation = next_value(state)%5u;
        if (operation == 0u && position < length) out[position] = (uint8_t)next_value(state);
        else if (operation == 1u && position < length) {
            memmove(out+position,out+position+1u,length-position-1u); --length;
        } else if (operation == 2u && length < VT_MUTATION_BYTES) {
            memmove(out+position+1u,out+position,length-position);
            out[position] = alphabet[next_value(state)%(sizeof(alphabet)-1u)]; ++length;
        } else if (operation == 3u) length = position;
        else if (position < length && length < VT_MUTATION_BYTES) {
            size_t count = length-position;
            if (count > VT_MUTATION_BYTES-length) count = VT_MUTATION_BYTES-length;
            memmove(out+position+count,out+position,length-position);
            memcpy(out+position,out+position+count,count); length += count;
        }
    }
    return length;
}

suite("VT mutation and chunking equivalence") {
    static cmeta_fs_buf_t source;
    static uint8_t bytes[VT_MUTATION_BYTES];
    after_each() { cmeta_fs_buf_free(&source); }
    static const char *const names[] = {"sgr","scroll","osc-links","osc-title","reports",
        "charset","alternate","kitty-chunks","unicode","invalid-utf8","osc52","dynamic-colors","synchronized-output","keyboard-modes","shell-directory","shell-semantics"};
    static const char *const paths[] = {
        CLEARTTY_FUZZ_CORPUS_PATH "/sgr", CLEARTTY_FUZZ_CORPUS_PATH "/scroll",
        CLEARTTY_FUZZ_CORPUS_PATH "/osc-links", CLEARTTY_FUZZ_CORPUS_PATH "/osc-title",
        CLEARTTY_FUZZ_CORPUS_PATH "/reports", CLEARTTY_FUZZ_CORPUS_PATH "/charset",
        CLEARTTY_FUZZ_CORPUS_PATH "/alternate", CLEARTTY_FUZZ_CORPUS_PATH "/kitty-chunks",
        CLEARTTY_FUZZ_CORPUS_PATH "/unicode", CLEARTTY_FUZZ_CORPUS_PATH "/invalid-utf8",CLEARTTY_FUZZ_CORPUS_PATH "/osc52",CLEARTTY_FUZZ_CORPUS_PATH "/dynamic-colors",CLEARTTY_FUZZ_CORPUS_PATH "/synchronized-output",CLEARTTY_FUZZ_CORPUS_PATH "/keyboard-modes",CLEARTTY_FUZZ_CORPUS_PATH "/shell-directory",CLEARTTY_FUZZ_CORPUS_PATH "/shell-semantics"};
    for (size_t seed = 0u; seed < sizeof(names)/sizeof(*names); ++seed) {
    it("preserves complete-feed semantics for authored seed %s and1000 mutations",names[seed]) {
        check_equal(cmeta_fs_read_file(paths[seed],&source),0);
        check_true(source.len >= 3u && source.len <= VT_MUTATION_BYTES);
        check_equal(gty_test_vt_fuzz_case((const uint8_t *)source.base,source.len),0);
        uint32_t state = UINT32_C(0x6d2b79f5) ^ (uint32_t)seed;
        for (unsigned iteration = 0u; iteration < VT_MUTATIONS_PER_SEED; ++iteration) {
            size_t length = mutate(bytes,(const uint8_t *)source.base,source.len,&state);
            info("seed=%s iteration=%u generator=%u bytes=%zu",names[seed],iteration,state,length);
            check_equal(gty_test_vt_fuzz_case(bytes,length),0);
        }
    }
    }
}
