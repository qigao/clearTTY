#include "grapheme_internal.h"
#include "../common/allocation_internal.h"
#include <unicode.h>
#include <string.h>
#include <assert.h>

typedef struct grapheme_entry {
    uint32_t scalars[CLEARTTY_GRAPHEME_MAX_SCALARS];
    cleartty_grapheme_metadata metadata;
    uint8_t length;
} grapheme_entry;
struct cleartty_grapheme_store {
    stl_allocator allocator;
    grapheme_entry entries[CLEARTTY_GRAPHEME_MAX_ENTRIES];
    size_t slots;
};
static const struct { uint32_t first, last; } grapheme_wide_ranges[] = {
#include "width_generated.inc"
};

cleartty_status cleartty_grapheme_store_create(stl_allocator allocator, cleartty_grapheme_store **out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = NULL;
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(cleartty_grapheme_store), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_grapheme_store *store = storage;
    store->allocator = allocator; *out = store;
    return CLEARTTY_OK;
}
void cleartty_grapheme_store_destroy(cleartty_grapheme_store *store) {
    if (store == NULL) return;
    stl_allocator allocator = store->allocator;
    allocator.deallocate(allocator.context, store, sizeof(*store));
}
void cleartty_grapheme_store_clear(cleartty_grapheme_store *store) {
    if (store != NULL) { memset(store->entries, 0, sizeof(store->entries)); store->slots = 0u; }
}
cleartty_status cleartty_grapheme_store_copy(cleartty_grapheme_store *destination, const cleartty_grapheme_store *source) {
    if (destination == NULL || destination == source) return CLEARTTY_INVALID_ARGUMENT;
    if (source == NULL) cleartty_grapheme_store_clear(destination);
    else {
        if (source->slots > CLEARTTY_GRAPHEME_MAX_ENTRIES) return CLEARTTY_INVALID_DATA;
        if (source->slots != 0u) memcpy(destination->entries, source->entries,
            source->slots * sizeof(source->entries[0]));
        destination->slots = source->slots;
    }
    return CLEARTTY_OK;
}

cleartty_status grapheme_resolve_colors(cleartty_grapheme_store *store, const cleartty_dynamic_colors *colors) {
    if (store == NULL || colors == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (store->slots > CLEARTTY_GRAPHEME_MAX_ENTRIES) return CLEARTTY_INVALID_DATA;
    for (size_t i = 0u; i < store->slots; ++i)
        if (store->entries[i].length != 0u && store->entries[i].metadata.underline_index > CLEARTTY_COLOR_DIRECT)
            return CLEARTTY_INVALID_DATA;
    for (size_t i = 0u; i < store->slots; ++i) {
        cleartty_grapheme_metadata *metadata = &store->entries[i].metadata;
        if (store->entries[i].length != 0u && metadata->underline_index < CLEARTTY_PALETTE_SIZE) {
            metadata->underline_color = colors->palette[metadata->underline_index];
        }
    }
    return CLEARTTY_OK;
}
cleartty_status cleartty_grapheme_decode(const cleartty_grapheme_store *store,
    const uint32_t *codepoint, cleartty_grapheme_view *out) {
    uint32_t slot;
    if (codepoint == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (*codepoint <= 0x10ffffu) {
        if (*codepoint >= 0xd800u && *codepoint <= 0xdfffu) return CLEARTTY_INVALID_DATA;
        *out = (cleartty_grapheme_view){codepoint, 1u}; return CLEARTTY_OK;
    }
    slot = *codepoint - CLEARTTY_GRAPHEME_HANDLE_BASE;
    if (store == NULL || slot >= store->slots || store->entries[slot].length < 1u ||
        store->entries[slot].length > CLEARTTY_GRAPHEME_MAX_SCALARS) return CLEARTTY_INVALID_DATA;
    *out = (cleartty_grapheme_view){store->entries[slot].scalars, store->entries[slot].length};
    return CLEARTTY_OK;
}
cleartty_status cleartty_grapheme_get_metadata(const cleartty_grapheme_store *store,
    const uint32_t *codepoint, cleartty_grapheme_metadata *out) {
    cleartty_grapheme_view text;
    cleartty_status status;
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    status = cleartty_grapheme_decode(store, codepoint, &text);
    if (status != CLEARTTY_OK) return status;
    *out = *codepoint <= 0x10ffffu ? (cleartty_grapheme_metadata){CLEARTTY_COLOR_DIRECT, 0u, CLEARTTY_COLOR_DIRECT, 0u} :
        store->entries[*codepoint - CLEARTTY_GRAPHEME_HANDLE_BASE].metadata;
    return CLEARTTY_OK;
}
static void grapheme_mark(const cleartty_cell *cells, size_t count, bool *used) {
    size_t index;
    for (index = 0u; index < count; ++index) {
        uint32_t slot = cells[index].codepoint - CLEARTTY_GRAPHEME_HANDLE_BASE;
        if (slot < CLEARTTY_GRAPHEME_MAX_ENTRIES) used[slot] = true;
    }
}
bool grapheme_is_plain_space(const cleartty_grapheme_store *store, const uint32_t *codepoint) {
    cleartty_grapheme_view text;
    if (*codepoint == ' ' || *codepoint == 0u) return true;
    return cleartty_grapheme_decode(store, codepoint, &text) == CLEARTTY_OK && text.length == 1u && text.scalars[0] == ' ';
}
static cleartty_status grapheme_insert(cleartty_grapheme_store *store, const uint32_t *scalars,
    size_t length, const cleartty_grapheme_metadata *metadata, uint32_t *out_handle) {
    size_t index, free_slot = CLEARTTY_GRAPHEME_MAX_ENTRIES;
    if (store == NULL || scalars == NULL || out_handle == NULL || metadata == NULL || length == 0u)
        return CLEARTTY_INVALID_ARGUMENT;
    if ((metadata->attributes & ~(uint32_t)CLEARTTY_TEXT_ATTRIBUTE_MASK) != 0u ||
        ((metadata->attributes & CLEARTTY_TEXT_UNDERLINE_MASK) >> CLEARTTY_TEXT_UNDERLINE_SHIFT) > 4u)
        return CLEARTTY_INVALID_DATA;
    if (length > CLEARTTY_GRAPHEME_MAX_SCALARS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (length == 1u && metadata->foreground_index == CLEARTTY_COLOR_DIRECT &&
        metadata->underline_color == 0u && metadata->underline_index == CLEARTTY_COLOR_DIRECT && metadata->attributes == 0u) {
        *out_handle = scalars[0]; return CLEARTTY_OK;
    }
    for (index = 0u; index < store->slots; ++index) {
        if (store->entries[index].length == length &&
            memcmp(&store->entries[index].metadata, metadata, sizeof(*metadata)) == 0 &&
            memcmp(store->entries[index].scalars, scalars, length * sizeof(uint32_t)) == 0) {
            *out_handle = CLEARTTY_GRAPHEME_HANDLE_BASE + (uint32_t)index; return CLEARTTY_OK;
        }
        if (store->entries[index].length == 0u && free_slot == CLEARTTY_GRAPHEME_MAX_ENTRIES) free_slot = index;
    }
    if (free_slot == CLEARTTY_GRAPHEME_MAX_ENTRIES && store->slots < CLEARTTY_GRAPHEME_MAX_ENTRIES)
        free_slot = store->slots++;
    if (free_slot == CLEARTTY_GRAPHEME_MAX_ENTRIES) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(store->entries[free_slot].scalars, scalars, length * sizeof(uint32_t));
    store->entries[free_slot].length = (uint8_t)length;
    store->entries[free_slot].metadata = *metadata;
    *out_handle = CLEARTTY_GRAPHEME_HANDLE_BASE + (uint32_t)free_slot;
    return CLEARTTY_OK;
}
static void grapheme_sweep(cleartty_grapheme_store *store, const bool *used) {
    size_t index;
    for (index = 0u; index < store->slots; ++index)
        if (!used[index]) store->entries[index].length = 0u;
}
cleartty_status grapheme_intern(cleartty_screen *screen, const uint32_t *scalars,
    size_t length, uint32_t *out_handle) {
    const cleartty_grapheme_metadata metadata = {CLEARTTY_COLOR_DIRECT, 0u, CLEARTTY_COLOR_DIRECT, 0u};
    return grapheme_intern_metadata(screen, scalars, length, &metadata, out_handle);
}
cleartty_status grapheme_intern_metadata(cleartty_screen *screen, const uint32_t *scalars,
    size_t length, const cleartty_grapheme_metadata *metadata, uint32_t *out_handle) {
    cleartty_grapheme_store *store = screen->graphemes;
    cleartty_status status = grapheme_insert(store, scalars, length, metadata, out_handle);
    if (status == CLEARTTY_CAPACITY_EXCEEDED && length <= CLEARTTY_GRAPHEME_MAX_SCALARS) {
        size_t index;
        bool used[CLEARTTY_GRAPHEME_MAX_ENTRIES] = {false};
        grapheme_mark(screen->cells, (size_t)screen->rows * screen->cols, used);
        grapheme_mark(screen->other_cells, (size_t)screen->rows * screen->cols, used);
        grapheme_mark(&screen->current, 1u, used);
        grapheme_mark(&screen->saved_cursor[0].rendition, 1u, used);
        grapheme_mark(&screen->saved_cursor[1].rendition, 1u, used);
        for (index = 0u; index < screen->history_count; ++index) {
            uint32_t slot = (screen->history_start + (uint32_t)index) % screen->history_capacity;
            grapheme_mark(screen->history_cells + (size_t)slot * screen->cols, screen->cols, used);
        }
        grapheme_sweep(store, used);
        status = grapheme_insert(store, scalars, length, metadata, out_handle);
    }
    return status;
}
cleartty_status cleartty_grapheme_store_import(cleartty_grapheme_store *destination,
    const cleartty_cell *live_cells, size_t count, const cleartty_grapheme_store *source,
    uint32_t codepoint, uint32_t *out) {
    cleartty_grapheme_view text;
    cleartty_grapheme_metadata metadata;
    cleartty_status status;
    if (out == NULL || (count != 0u && live_cells == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    status = cleartty_grapheme_decode(source, &codepoint, &text);
    if (status != CLEARTTY_OK) return status;
    if (codepoint <= 0x10ffffu) { *out = codepoint; return CLEARTTY_OK; }
    if (destination == NULL || destination == source) return CLEARTTY_INVALID_ARGUMENT;
    status = cleartty_grapheme_get_metadata(source, &codepoint, &metadata);
    if (status != CLEARTTY_OK) return status;
    status = grapheme_insert(destination, text.scalars, text.length, &metadata, out);
    if (status == CLEARTTY_CAPACITY_EXCEEDED) {
        bool used[CLEARTTY_GRAPHEME_MAX_ENTRIES] = {false};
        grapheme_mark(live_cells, count, used);
        grapheme_sweep(destination, used);
        status = grapheme_insert(destination, text.scalars, text.length, &metadata, out);
    }
    return status;
}

size_t grapheme_utf8(uint32_t value, char *bytes) {
    size_t length, index;
    assert(value <= 0x10ffffu && (value < 0xd800u || value > 0xdfffu));
    length = value < 0x80u ? 1u : value < 0x800u ? 2u : value < 0x10000u ? 3u : 4u;
    if (bytes != NULL) {
        uint32_t remainder = value;
        for (index = length - 1u; index > 0u; --index) {
            bytes[index] = (char)(0x80u | (remainder & 0x3fu)); remainder >>= 6u;
        }
        bytes[0] = (char)(length == 1u ? value :
            (length == 2u ? 0xc0u : length == 3u ? 0xe0u : 0xf0u) | remainder);
    }
    return length;
}
cleartty_status grapheme_extends(cleartty_grapheme_view existing, uint32_t scalar, bool *out) {
    char bytes[(CLEARTTY_GRAPHEME_MAX_SCALARS + 1u) * 4u];
    size_t index, length = 0u, cursor = 0u;
    vstr cluster;
    if (existing.length == 0u || existing.length > CLEARTTY_GRAPHEME_MAX_SCALARS || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (scalar < 0x80u) { *out = false; return CLEARTTY_OK; }
    for (index = 0u; index < existing.length; ++index) length += grapheme_utf8(existing.scalars[index], bytes + length);
    length += grapheme_utf8(scalar, bytes + length);
    if (unicode_grapheme_next(vstr_from_buf(bytes, length), &cursor, &cluster) != SALTS_UNICODE_OK)
        return CLEARTTY_INVALID_DATA;
    *out = cursor == length;
    return CLEARTTY_OK;
}
uint8_t grapheme_width(cleartty_grapheme_view text) {
    size_t index;
    uint8_t width = 1u;
    bool emoji = false, presentation = false;
    if (text.length == 1u && text.scalars[0] < 0x7fu) return 1u;
    for (index = 0u; index < text.length; ++index) {
        uint32_t cp = text.scalars[index], properties = 0u;
        size_t left = 0u, right = sizeof(grapheme_wide_ranges) / sizeof(grapheme_wide_ranges[0]);
        while (left < right) {
            size_t middle = left + (right - left) / 2u;
            if (cp < grapheme_wide_ranges[middle].first) right = middle;
            else if (cp > grapheme_wide_ranges[middle].last) left = middle + 1u;
            else { width = 2u; break; }
        }
        (void)unicode_scalar_properties(cp, &properties);
        if ((properties & SALTS_UNICODE_PROPERTY_EMOJI) != 0u) emoji = true;
        if ((properties & SALTS_UNICODE_PROPERTY_EMOJI_PRESENTATION) != 0u) presentation = true;
        if (cp == 0xfe0eu) presentation = false;
        if ((cp == 0xfe0fu || cp == 0x20e3u) && emoji) presentation = true;
    }
    return presentation ? 2u : width;
}

void screen_restore_grapheme_anchor(const cleartty_screen *source, cleartty_screen *destination) {
    uint32_t col;
    const cleartty_cell *old, *cell;
    destination->grapheme_pending = false;
    if (!source->grapheme_pending || source->grapheme_row >= source->rows ||
        source->grapheme_col >= source->cols || destination->cursor_col == 0u) return;
    if (source->grapheme_row_token != source->row_tokens[source->grapheme_row]) return;
    old = source->cells + (size_t)source->grapheme_row * source->cols + source->grapheme_col;
    col = destination->cursor_col - 1u;
    if (!destination->auto_wrap && destination->cursor_col + 1u == destination->cols &&
        destination->cells[(size_t)destination->cursor_row * destination->cols + destination->cursor_col].codepoint == old->codepoint)
        col = destination->cursor_col;
    cell = destination->cells + (size_t)destination->cursor_row * destination->cols + col;
    if (cleartty_cell_is_continuation(cell) && col != 0u) { --col; --cell; }
    if (cell->codepoint != old->codepoint) return;
    destination->grapheme_row = destination->cursor_row; destination->grapheme_col = col;
    destination->grapheme_row_token = destination->row_tokens[destination->cursor_row];
    destination->grapheme_pending = true;
}
