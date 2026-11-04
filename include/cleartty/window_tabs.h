#ifndef CLEARTTY_WINDOW_TABS_H
#define CLEARTTY_WINDOW_TABS_H
#include <cleartty/status.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* Sole GUI/controller value; no allocations, native handles or tab limit.
 * Ordered owner storage is separate and must follow the same committed order.
 * Initialize before use. Empty means count0/selected0; next_id is positive.
 * Every error preserves state/output. Output scalars must not alias model storage. */
typedef struct gty_window_tabs { size_t count, selected; uint32_t next_id; } gty_window_tabs;
gty_status gty_window_tabs_validate(const gty_window_tabs *state);
/* next_id exceeds the number of live tabs and every ID in the owner's binding.
 * The caller validates actual bound IDs; MAX is a valid exhausted allocator.
 * Example: init(&state,1,0,2) seeds the first tab with ID1. */
gty_status gty_window_tabs_init(gty_window_tabs *out, size_t count, size_t selected, uint32_t next_id);
/* Explicit owner capacity, not a product default. Appends/selects a new tab and
 * emits next_id, then advances it. Full capacity or exhausted ID rejects. */
gty_status gty_window_tabs_append(gty_window_tabs *state, size_t capacity, uint32_t *id);
gty_status gty_window_tabs_select(gty_window_tabs *state, size_t index);
/* Removes an ordered position, choosing the next/previous survivor if selected.
 * The owner chooses whether an empty result closes its window. No ID recycling. */
gty_status gty_window_tabs_remove(gty_window_tabs *state, size_t index);
gty_status gty_window_tabs_reorder(gty_window_tabs *state, size_t from, size_t to);
/* Empty is INVALID_STATE. Otherwise returns the wrapped next/previous index. */
gty_status gty_window_tabs_neighbor(const gty_window_tabs *state, bool backwards, size_t *index);
#endif
