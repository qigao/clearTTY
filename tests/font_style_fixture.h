#ifndef CLEARTTY_TEST_FONT_STYLE_FIXTURE_H
#define CLEARTTY_TEST_FONT_STYLE_FIXTURE_H
#include "bdf_font_fixture.h"
#include <string.h>
#include <stdbool.h>

/* Authored fixed-strike faces with real BDF weight/slant declarations. Their
 * Latin bitmaps deliberately match: tests identify exact selected atlas slots,
 * rather than inferring style selection from a conveniently changed picture. */
static hb_blob_t *test_style_font(unsigned style, bool missing_m) {
    hb_blob_t *base = test_bdf_font((style & 1u) ? TEST_BDF_BOLD : TEST_BDF_REGULAR);
    unsigned length; const char *bytes = hb_blob_get_data(base,&length);
    tstr source = tstr_new_len(bytes,length), styled = NULL;
    if (source == NULL) goto cleanup;
    char *count = strstr(source,"STARTPROPERTIES 13\n");
    char *insertion = strstr(source,"SPACING ");
    char *wide = strstr(source,"ENCODING 19968");
    char *m = strstr(source,"ENCODING 77\n");
    if (count == NULL || insertion == NULL || wide == NULL || m == NULL) goto cleanup;
    count[17] = '4'; wide[13] = '9';
    if (missing_m) m[10] = '8';
    size_t prefix = (size_t)(insertion-source);
    styled = tstr_format("{}SLANT \"{}\"\n{}",vstr_from_buf(source,prefix),
        (style & 2u) ? "I" : "R",vstr_from_buf(insertion,tstr_len(source)-prefix));
cleanup:
    hb_blob_destroy(base); tstr_free(source);
    if (styled == NULL) return NULL;
    hb_blob_t *result = hb_blob_create(styled,(unsigned)tstr_len(styled),HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
    tstr_free(styled);
    if (hb_blob_get_length(result) == 0u) { hb_blob_destroy(result); return NULL; }
    return result;
}
#endif
