#ifndef CLEARTTY_GRAPHEME_INTERNAL_H
#define CLEARTTY_GRAPHEME_INTERNAL_H
#include <cleartty/screen.h>

/* Resolve RGBA in the independent snapshot store; preserve indices as protocol
 * provenance (Kitty placement IDs). GL consumes only resolved underline RGBA.
 * No allocation. Invalid origin leaves the entire store unchanged. */
cleartty_status grapheme_resolve_colors(cleartty_grapheme_store *store, const cleartty_dynamic_colors *colors);

cleartty_status grapheme_intern(cleartty_screen *screen, const uint32_t *scalars,
    size_t length, uint32_t *out_handle);
cleartty_status grapheme_intern_metadata(cleartty_screen *screen, const uint32_t *scalars,
    size_t length, const cleartty_grapheme_metadata *metadata, uint32_t *out_handle);
size_t grapheme_utf8(uint32_t scalar, char *bytes);
cleartty_status grapheme_extends(cleartty_grapheme_view existing, uint32_t scalar, bool *out);
uint8_t grapheme_width(cleartty_grapheme_view text);
/* Extent predicate only: malformed handles are never trimmed as whitespace and
 * remain in the extent for the caller's subsequent checked text decode. */
bool grapheme_is_plain_space(const cleartty_grapheme_store *store, const uint32_t *codepoint);
void screen_restore_grapheme_anchor(const cleartty_screen *source, cleartty_screen *destination);
#endif
