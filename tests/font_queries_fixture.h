#ifndef CLEARTTY_TEST_FONT_QUERIES_FIXTURE_H
#define CLEARTTY_TEST_FONT_QUERIES_FIXTURE_H

#include <cleartty/font.h>
#include <tinytest.h>

/* Positive-fixture queries fail the current case instead of supplying defaults. */
static inline cleartty_font_metrics test_font_metrics(const cleartty_font *font) {
    cleartty_font_metrics value;
    check_equal(cleartty_font_get_metrics(font, &value), CLEARTTY_OK);
    return value;
}
static inline cleartty_font_atlas test_font_atlas(const cleartty_font *font) {
    cleartty_font_atlas value;
    check_equal(cleartty_font_get_atlas(font, &value), CLEARTTY_OK);
    return value;
}
static inline bool test_font_has_codepoint(const cleartty_font *font, uint32_t scalar) {
    bool value;
    check_equal(cleartty_font_has_codepoint(font, scalar, &value), CLEARTTY_OK);
    return value;
}

#endif
