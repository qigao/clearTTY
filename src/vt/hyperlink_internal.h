#ifndef CLEARTTY_HYPERLINK_INTERNAL_H
#define CLEARTTY_HYPERLINK_INTERNAL_H
#include <cleartty/hyperlink.h>
static inline bool link_text_delimiter(uint32_t c) {
    return c <= 0x20u || c == 0x7fu || c == '"' || c == '\'' || c == '<' || c == '>' || c == '`';
}
static inline bool link_text_wrapper(uint32_t c) { return c == '(' || c == '[' || c == '{'; }
void hyperlinks_destroy(struct cleartty_hyperlinks *links);
/* Required output classifies protocol invalid/oversized/full-slot rejection,
 * not allocator refusal. Caller owns the one synchronous result; no state is
 * retained. Public set_hyperlink returns the same status without this policy. */
cleartty_status screen_admit_hyperlink(cleartty_screen *screen,vstr uri,bool *out_rejected);
cleartty_status hyperlinks_clone(stl_allocator allocator, const struct cleartty_hyperlinks *source,
                                struct cleartty_hyperlinks **out);
/* Caller validated viewport coordinates. Walks soft continuations in retained
 * history/live data. Writes <=CLEARTTY_LINK_MAX_BYTES+1 scratch bytes; valid absent
 * target sets length0. Invalid stored data returns an error, not an empty URI. */
cleartty_status screen_plain_hyperlink(const cleartty_screen *screen, uint32_t row, uint32_t col,
    char *destination, size_t *out_length);
#endif
