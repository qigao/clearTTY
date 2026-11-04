#ifndef CLEARTTY_TEST_FONT_QUERIES_FIXTURE_H
#define CLEARTTY_TEST_FONT_QUERIES_FIXTURE_H

#include <cleartty/font.h>
#include <tinytest.h>

/* Positive-fixture queries fail the current case instead of supplying defaults. */
static inline gty_font_metrics test_font_metrics(const gty_font *font) {
    gty_font_metrics value;
    check_equal(gty_font_get_metrics(font, &value), GTY_OK);
    return value;
}
static inline gty_font_atlas test_font_atlas(const gty_font *font) {
    gty_font_atlas value;
    check_equal(gty_font_get_atlas(font, &value), GTY_OK);
    return value;
}
static inline bool test_font_has_codepoint(const gty_font *font, uint32_t scalar) {
    bool value;
    check_equal(gty_font_has_codepoint(font, scalar, &value), GTY_OK);
    return value;
}

#endif
