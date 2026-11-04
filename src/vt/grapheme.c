#include "grapheme_internal.h"
#include "../common/allocation_internal.h"
#include <salts_unicode.h>
#include <string.h>
#include <assert.h>

typedef struct gty_grapheme_entry {
    uint32_t scalars[GTY_GRAPHEME_MAX_SCALARS];
    gty_grapheme_metadata metadata;
    uint8_t length;
} gty_grapheme_entry;
struct gty_grapheme_store {
    stl_allocator allocator;
    gty_grapheme_entry entries[GTY_GRAPHEME_MAX_ENTRIES];
    size_t slots;
};
static const struct { uint32_t first, last; } gty_grapheme_wide_ranges[] = {
#include "width_generated.inc"
};

gty_status gty_grapheme_store_create(stl_allocator allocator, gty_grapheme_store **out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    *out = NULL;
    if (!gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    void *storage = NULL; size_t bytes;
    gty_status status = gty_array_allocate(allocator, 1u, sizeof(gty_grapheme_store), &storage, &bytes);
    if (status != GTY_OK) return status;
    gty_grapheme_store *store = storage;
    store->allocator = allocator; *out = store;
    return GTY_OK;
}
void gty_grapheme_store_destroy(gty_grapheme_store *store) {
    if (store == NULL) return;
    stl_allocator allocator = store->allocator;
    allocator.deallocate(allocator.context, store, sizeof(*store));
}
void gty_grapheme_store_clear(gty_grapheme_store *store) {
    if (store != NULL) { memset(store->entries, 0, sizeof(store->entries)); store->slots = 0u; }
}
gty_status gty_grapheme_store_copy(gty_grapheme_store *destination, const gty_grapheme_store *source) {
    if (destination == NULL || destination == source) return GTY_INVALID_ARGUMENT;
    if (source == NULL) gty_grapheme_store_clear(destination);
    else {
        if (source->slots > GTY_GRAPHEME_MAX_ENTRIES) return GTY_INVALID_DATA;
        if (source->slots != 0u) memcpy(destination->entries, source->entries,
            source->slots * sizeof(source->entries[0]));
        destination->slots = source->slots;
    }
    return GTY_OK;
}

gty_status gty_grapheme_resolve_colors(gty_grapheme_store *store, const gty_dynamic_colors *colors) {
    if (store == NULL || colors == NULL) return GTY_INVALID_ARGUMENT;
    if (store->slots > GTY_GRAPHEME_MAX_ENTRIES) return GTY_INVALID_DATA;
    for (size_t i = 0u; i < store->slots; ++i)
        if (store->entries[i].length != 0u && store->entries[i].metadata.underline_index > GTY_COLOR_DIRECT)
            return GTY_INVALID_DATA;
    for (size_t i = 0u; i < store->slots; ++i) {
        gty_grapheme_metadata *metadata = &store->entries[i].metadata;
        if (store->entries[i].length != 0u && metadata->underline_index < GTY_PALETTE_SIZE) {
            metadata->underline_color = colors->palette[metadata->underline_index];
        }
    }
    return GTY_OK;
}
gty_status gty_grapheme_decode(const gty_grapheme_store *store,
    const uint32_t *codepoint, gty_grapheme_view *out) {
    uint32_t slot;
    if (codepoint == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (*codepoint <= 0x10ffffu) {
        if (*codepoint >= 0xd800u && *codepoint <= 0xdfffu) return GTY_INVALID_DATA;
        *out = (gty_grapheme_view){codepoint, 1u}; return GTY_OK;
    }
    slot = *codepoint - GTY_GRAPHEME_HANDLE_BASE;
    if (store == NULL || slot >= store->slots || store->entries[slot].length < 1u ||
        store->entries[slot].length > GTY_GRAPHEME_MAX_SCALARS) return GTY_INVALID_DATA;
    *out = (gty_grapheme_view){store->entries[slot].scalars, store->entries[slot].length};
    return GTY_OK;
}
gty_status gty_grapheme_get_metadata(const gty_grapheme_store *store,
    const uint32_t *codepoint, gty_grapheme_metadata *out) {
    gty_grapheme_view text;
    gty_status status;
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    status = gty_grapheme_decode(store, codepoint, &text);
    if (status != GTY_OK) return status;
    *out = *codepoint <= 0x10ffffu ? (gty_grapheme_metadata){GTY_COLOR_DIRECT, 0u, GTY_COLOR_DIRECT, 0u} :
        store->entries[*codepoint - GTY_GRAPHEME_HANDLE_BASE].metadata;
    return GTY_OK;
}
static void gty_grapheme_mark(const gty_cell *cells, size_t count, bool *used) {
    size_t index;
    for (index = 0u; index < count; ++index) {
        uint32_t slot = cells[index].codepoint - GTY_GRAPHEME_HANDLE_BASE;
        if (slot < GTY_GRAPHEME_MAX_ENTRIES) used[slot] = true;
    }
}
bool gty_grapheme_is_plain_space(const gty_grapheme_store *store, const uint32_t *codepoint) {
    gty_grapheme_view text;
    if (*codepoint == ' ' || *codepoint == 0u) return true;
    return gty_grapheme_decode(store, codepoint, &text) == GTY_OK && text.length == 1u && text.scalars[0] == ' ';
}
static gty_status gty_grapheme_insert(gty_grapheme_store *store, const uint32_t *scalars,
    size_t length, const gty_grapheme_metadata *metadata, uint32_t *out_handle) {
    size_t index, free_slot = GTY_GRAPHEME_MAX_ENTRIES;
    if (store == NULL || scalars == NULL || out_handle == NULL || metadata == NULL || length == 0u)
        return GTY_INVALID_ARGUMENT;
    if ((metadata->attributes & ~(uint32_t)GTY_TEXT_ATTRIBUTE_MASK) != 0u ||
        ((metadata->attributes & GTY_TEXT_UNDERLINE_MASK) >> GTY_TEXT_UNDERLINE_SHIFT) > 4u)
        return GTY_INVALID_DATA;
    if (length > GTY_GRAPHEME_MAX_SCALARS) return GTY_CAPACITY_EXCEEDED;
    if (length == 1u && metadata->foreground_index == GTY_COLOR_DIRECT &&
        metadata->underline_color == 0u && metadata->underline_index == GTY_COLOR_DIRECT && metadata->attributes == 0u) {
        *out_handle = scalars[0]; return GTY_OK;
    }
    for (index = 0u; index < store->slots; ++index) {
        if (store->entries[index].length == length &&
            memcmp(&store->entries[index].metadata, metadata, sizeof(*metadata)) == 0 &&
            memcmp(store->entries[index].scalars, scalars, length * sizeof(uint32_t)) == 0) {
            *out_handle = GTY_GRAPHEME_HANDLE_BASE + (uint32_t)index; return GTY_OK;
        }
        if (store->entries[index].length == 0u && free_slot == GTY_GRAPHEME_MAX_ENTRIES) free_slot = index;
    }
    if (free_slot == GTY_GRAPHEME_MAX_ENTRIES && store->slots < GTY_GRAPHEME_MAX_ENTRIES)
        free_slot = store->slots++;
    if (free_slot == GTY_GRAPHEME_MAX_ENTRIES) return GTY_CAPACITY_EXCEEDED;
    memcpy(store->entries[free_slot].scalars, scalars, length * sizeof(uint32_t));
    store->entries[free_slot].length = (uint8_t)length;
    store->entries[free_slot].metadata = *metadata;
    *out_handle = GTY_GRAPHEME_HANDLE_BASE + (uint32_t)free_slot;
    return GTY_OK;
}
static void gty_grapheme_sweep(gty_grapheme_store *store, const bool *used) {
    size_t index;
    for (index = 0u; index < store->slots; ++index)
        if (!used[index]) store->entries[index].length = 0u;
}
gty_status gty_grapheme_intern(gty_screen *screen, const uint32_t *scalars,
    size_t length, uint32_t *out_handle) {
    const gty_grapheme_metadata metadata = {GTY_COLOR_DIRECT, 0u, GTY_COLOR_DIRECT, 0u};
    return gty_grapheme_intern_metadata(screen, scalars, length, &metadata, out_handle);
}
gty_status gty_grapheme_intern_metadata(gty_screen *screen, const uint32_t *scalars,
    size_t length, const gty_grapheme_metadata *metadata, uint32_t *out_handle) {
    gty_grapheme_store *store = screen->graphemes;
    gty_status status = gty_grapheme_insert(store, scalars, length, metadata, out_handle);
    if (status == GTY_CAPACITY_EXCEEDED && length <= GTY_GRAPHEME_MAX_SCALARS) {
        size_t index;
        bool used[GTY_GRAPHEME_MAX_ENTRIES] = {false};
        gty_grapheme_mark(screen->cells, (size_t)screen->rows * screen->cols, used);
        gty_grapheme_mark(screen->other_cells, (size_t)screen->rows * screen->cols, used);
        gty_grapheme_mark(&screen->current, 1u, used);
        gty_grapheme_mark(&screen->saved_cursor[0].rendition, 1u, used);
        gty_grapheme_mark(&screen->saved_cursor[1].rendition, 1u, used);
        for (index = 0u; index < screen->history_count; ++index) {
            uint32_t slot = (screen->history_start + (uint32_t)index) % screen->history_capacity;
            gty_grapheme_mark(screen->history_cells + (size_t)slot * screen->cols, screen->cols, used);
        }
        gty_grapheme_sweep(store, used);
        status = gty_grapheme_insert(store, scalars, length, metadata, out_handle);
    }
    return status;
}
gty_status gty_grapheme_store_import(gty_grapheme_store *destination,
    const gty_cell *live_cells, size_t count, const gty_grapheme_store *source,
    uint32_t codepoint, uint32_t *out) {
    gty_grapheme_view text;
    gty_grapheme_metadata metadata;
    gty_status status;
    if (out == NULL || (count != 0u && live_cells == NULL)) return GTY_INVALID_ARGUMENT;
    status = gty_grapheme_decode(source, &codepoint, &text);
    if (status != GTY_OK) return status;
    if (codepoint <= 0x10ffffu) { *out = codepoint; return GTY_OK; }
    if (destination == NULL || destination == source) return GTY_INVALID_ARGUMENT;
    status = gty_grapheme_get_metadata(source, &codepoint, &metadata);
    if (status != GTY_OK) return status;
    status = gty_grapheme_insert(destination, text.scalars, text.length, &metadata, out);
    if (status == GTY_CAPACITY_EXCEEDED) {
        bool used[GTY_GRAPHEME_MAX_ENTRIES] = {false};
        gty_grapheme_mark(live_cells, count, used);
        gty_grapheme_sweep(destination, used);
        status = gty_grapheme_insert(destination, text.scalars, text.length, &metadata, out);
    }
    return status;
}

size_t gty_grapheme_utf8(uint32_t value, char *bytes) {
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
gty_status gty_grapheme_extends(gty_grapheme_view existing, uint32_t scalar, bool *out) {
    char bytes[(GTY_GRAPHEME_MAX_SCALARS + 1u) * 4u];
    size_t index, length = 0u, cursor = 0u;
    vstr cluster;
    if (existing.length == 0u || existing.length > GTY_GRAPHEME_MAX_SCALARS || out == NULL) return GTY_INVALID_ARGUMENT;
    if (scalar < 0x80u) { *out = false; return GTY_OK; }
    for (index = 0u; index < existing.length; ++index) length += gty_grapheme_utf8(existing.scalars[index], bytes + length);
    length += gty_grapheme_utf8(scalar, bytes + length);
    if (salts_unicode_grapheme_next(vstr_from_buf(bytes, length), &cursor, &cluster) != SALTS_UNICODE_OK)
        return GTY_INVALID_DATA;
    *out = cursor == length;
    return GTY_OK;
}
uint8_t gty_grapheme_width(gty_grapheme_view text) {
    size_t index;
    uint8_t width = 1u;
    bool emoji = false, presentation = false;
    if (text.length == 1u && text.scalars[0] < 0x7fu) return 1u;
    for (index = 0u; index < text.length; ++index) {
        uint32_t cp = text.scalars[index], properties = 0u;
        size_t left = 0u, right = sizeof(gty_grapheme_wide_ranges) / sizeof(gty_grapheme_wide_ranges[0]);
        while (left < right) {
            size_t middle = left + (right - left) / 2u;
            if (cp < gty_grapheme_wide_ranges[middle].first) right = middle;
            else if (cp > gty_grapheme_wide_ranges[middle].last) left = middle + 1u;
            else { width = 2u; break; }
        }
        (void)salts_unicode_scalar_properties(cp, &properties);
        if ((properties & SALTS_UNICODE_PROPERTY_EMOJI) != 0u) emoji = true;
        if ((properties & SALTS_UNICODE_PROPERTY_EMOJI_PRESENTATION) != 0u) presentation = true;
        if (cp == 0xfe0eu) presentation = false;
        if ((cp == 0xfe0fu || cp == 0x20e3u) && emoji) presentation = true;
    }
    return presentation ? 2u : width;
}

void gty_screen_restore_grapheme_anchor(const gty_screen *source, gty_screen *destination) {
    uint32_t col;
    const gty_cell *old, *cell;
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
    if (gty_cell_is_continuation(cell) && col != 0u) { --col; --cell; }
    if (cell->codepoint != old->codepoint) return;
    destination->grapheme_row = destination->cursor_row; destination->grapheme_col = col;
    destination->grapheme_row_token = destination->row_tokens[destination->cursor_row];
    destination->grapheme_pending = true;
}
