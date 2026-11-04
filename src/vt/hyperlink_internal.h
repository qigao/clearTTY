#ifndef CLEARTTY_HYPERLINK_INTERNAL_H
#define CLEARTTY_HYPERLINK_INTERNAL_H
#include <cleartty/hyperlink.h>
static inline bool gty_link_text_delimiter(uint32_t c) {
    return c <= 0x20u || c == 0x7fu || c == '"' || c == '\'' || c == '<' || c == '>' || c == '`';
}
static inline bool gty_link_text_wrapper(uint32_t c) { return c == '(' || c == '[' || c == '{'; }
void gty_hyperlinks_destroy(struct gty_hyperlinks *links);
/* Required output classifies protocol invalid/oversized/full-slot rejection,
 * not allocator refusal. Caller owns the one synchronous result; no state is
 * retained. Public set_hyperlink returns the same status without this policy. */
gty_status gty_screen_admit_hyperlink(gty_screen *screen,vstr uri,bool *out_rejected);
gty_status gty_hyperlinks_clone(stl_allocator allocator, const struct gty_hyperlinks *source,
                                struct gty_hyperlinks **out);
/* Caller validated viewport coordinates. Walks soft continuations in retained
 * history/live data. Writes <=GTY_LINK_MAX_BYTES+1 scratch bytes; valid absent
 * target sets length0. Invalid stored data returns an error, not an empty URI. */
gty_status gty_screen_plain_hyperlink(const gty_screen *screen, uint32_t row, uint32_t col,
    char *destination, size_t *out_length);
#endif
