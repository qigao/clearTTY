#ifndef CLEARTTY_GRAPHEME_INTERNAL_H
#define CLEARTTY_GRAPHEME_INTERNAL_H
#include <cleartty/screen.h>

/* Resolve RGBA in the independent snapshot store; preserve indices as protocol
 * provenance (Kitty placement IDs). GL consumes only resolved underline RGBA.
 * No allocation. Invalid origin leaves the entire store unchanged. */
gty_status gty_grapheme_resolve_colors(gty_grapheme_store *store, const gty_dynamic_colors *colors);

gty_status gty_grapheme_intern(gty_screen *screen, const uint32_t *scalars,
    size_t length, uint32_t *out_handle);
gty_status gty_grapheme_intern_metadata(gty_screen *screen, const uint32_t *scalars,
    size_t length, const gty_grapheme_metadata *metadata, uint32_t *out_handle);
size_t gty_grapheme_utf8(uint32_t scalar, char *bytes);
gty_status gty_grapheme_extends(gty_grapheme_view existing, uint32_t scalar, bool *out);
uint8_t gty_grapheme_width(gty_grapheme_view text);
/* Extent predicate only: malformed handles are never trimmed as whitespace and
 * remain in the extent for the caller's subsequent checked text decode. */
bool gty_grapheme_is_plain_space(const gty_grapheme_store *store, const uint32_t *codepoint);
void gty_screen_restore_grapheme_anchor(const gty_screen *source, gty_screen *destination);
#endif
