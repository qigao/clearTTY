#include <cleartty/workspace.h>
#include <cleartty/transcript.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "workspace_storage.h"

enum { HEADER_BYTES = 24, FORMAT_VERSION = 4 };
#define TRY(expression) do { cleartty_status result_ = (expression); if (result_ != CLEARTTY_OK) return result_; } while (0)

typedef struct wire {
    unsigned char *output;
    const unsigned char *input;
    size_t offset, length;
    stl_allocator allocator;
} wire;
struct cleartty_workspace_storage { workspace_memory memory; vec_alloc_t *windows; };
typedef struct workspace_owner { cleartty_workspace graph; struct cleartty_workspace_storage storage; } workspace_owner;
static size_t storage_count(const vec_alloc_t *storage) {
    return storage != NULL ? vec_size(vec_alloc_view(storage)) : 0u;
}
static cleartty_status payload_put(wire *out, const cleartty_workspace *s);

static cleartty_status put(wire *w, const void *data, size_t length) {
    if (length > w->length-w->offset) return CLEARTTY_CAPACITY_EXCEEDED;
    if (w->output != NULL && length != 0u) memcpy(w->output+w->offset, data, length);
    w->offset += length; return CLEARTTY_OK;
}
static cleartty_status u32_put(wire *w, uint32_t n) {
    unsigned char bytes[4];
    for (unsigned i = 0u; i < 4u; ++i) bytes[i] = (unsigned char)(n >> (8u*i));
    return put(w, bytes, sizeof(bytes));
}
static cleartty_status u64_put(wire *w, uint64_t n) {
    TRY(u32_put(w, (uint32_t)n)); return u32_put(w, (uint32_t)(n >> 32u));
}
static cleartty_status view_put(wire *w, vstr text) {
    size_t length = text.len;
    if (length > UINT32_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    TRY(u32_put(w, (uint32_t)length)); return put(w, text.data, length);
}
static cleartty_status text_put(wire *w,cleartty_owned_bytes text) { return view_put(w,text.bytes); }
static cleartty_status u32_get(wire *w, uint32_t *out) {
    if (w->length-w->offset < 4u) return CLEARTTY_INVALID_DATA;
    uint32_t n = 0u;
    for (unsigned i = 0u; i < 4u; ++i) n |= (uint32_t)w->input[w->offset+i] << (8u*i);
    w->offset += 4u; *out = n; return CLEARTTY_OK;
}
static cleartty_status limited_get(wire *w, uint32_t maximum, uint32_t *out) {
    uint32_t n = 0u; TRY(u32_get(w, &n));
    if (n > maximum) return CLEARTTY_INVALID_DATA;
    *out = n; return CLEARTTY_OK;
}
static cleartty_status u64_get(wire *w, uint64_t *out) {
    uint32_t low = 0u, high = 0u; TRY(u32_get(w, &low)); TRY(u32_get(w, &high));
    *out = low | ((uint64_t)high << 32u); return CLEARTTY_OK;
}
static cleartty_status flag_get(wire *w, bool *out) {
    uint32_t flag = 0u; TRY(limited_get(w, 1u, &flag)); *out = flag != 0u; return CLEARTTY_OK;
}
static cleartty_status view_get(wire *w,uint32_t maximum,vstr *out) {
    uint32_t length = 0u; TRY(limited_get(w, maximum, &length));
    if (length > w->length-w->offset) return CLEARTTY_INVALID_DATA;
    vstr view = vstr_from_buf((const char *)w->input+w->offset, length);
    if (!vstr_utf8_valid(view) || (length != 0u && memchr(view.data, 0, length) != NULL)) return CLEARTTY_INVALID_DATA;
    w->offset += length; *out = view; return CLEARTTY_OK;
}
static cleartty_status text_get(wire *w, uint32_t maximum, cleartty_owned_bytes *out) {
    wire next = *w; vstr view;
    TRY(view_get(&next,maximum,&view));
    TRY(cleartty_owned_bytes_copy(w->allocator,view,CLEARTTY_WORKSPACE_MAX_BYTES,out));
    *w = next; return CLEARTTY_OK;
}
static cleartty_status plain(cleartty_owned_bytes text, size_t bytes, size_t units, bool required) {
    vstr value = text.bytes; size_t count = 0u;
    if (!vstr_is_valid(value)) return CLEARTTY_INVALID_DATA;
    if ((required && value.len == 0u) || value.len > bytes) return CLEARTTY_INVALID_DATA;
    while (value.len != 0u) {
        uint32_t scalar = 0u;
        if (!vstr_utf8_next(&value, &scalar) || scalar < 0x20u ||
            (scalar >= 0x7fu && scalar <= 0x9fu)) return CLEARTTY_INVALID_DATA;
        count += scalar >= 0x10000u ? 2u : 1u;
        if (count > units) return CLEARTTY_CAPACITY_EXCEEDED;
    }
    return CLEARTTY_OK;
}
/* Reject aliasing/cycles/unreachable nodes before the existing layout evaluator
 * runs. Leaf IDs must identify exactly one owned pane, including sparse slots. */
cleartty_status cleartty_workspace_validate(const cleartty_workspace *s) {
    if (s == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (s->_storage == NULL || s->window_count == 0u ||
        s->window_count != storage_count(s->_storage->windows) ||
        s->windows != vec_alloc_at(s->_storage->windows, 0u) || s->active_window >= s->window_count) return CLEARTTY_INVALID_DATA;
    for (uint32_t i = 0u; i < s->window_count; ++i) {
        const cleartty_workspace_window *w = &s->windows[i];
        if (w->rows == 0u || w->rows > CLEARTTY_MAX_SCREEN_ROWS || w->cols == 0u || w->cols > CLEARTTY_MAX_SCREEN_COLS ||
            w->width == 0u || w->height == 0u || w->width > INT32_MAX || w->height > INT32_MAX ||
            (int64_t)w->x+w->width > INT32_MAX || (int64_t)w->y+w->height > INT32_MAX ||
            w->tab_count == 0u || w->tab_count != storage_count(w->_tabs_storage) ||
            w->tabs != vec_alloc_at(w->_tabs_storage, 0u) || w->active_tab >= w->tab_count ||
            w->source == NULL || w->config.generation < 0) return CLEARTTY_INVALID_DATA;
        TRY(plain(w->command, CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES, 32766u, true));
        TRY(plain(w->config_path, CLEARTTY_CONFIG_MAX_PATH_BYTES, 32766u, true));
        TRY(plain(w->keybind_path, CLEARTTY_CONFIG_MAX_PATH_BYTES, 32766u, false));
        if (w->keybinds_explicit && w->keybind_path.bytes.len == 0u) return CLEARTTY_INVALID_DATA;
        cleartty_keybind_table keys;
        if (w->keys.count > CLEARTTY_KEYBIND_MAX_ENTRIES) return CLEARTTY_INVALID_DATA;
        TRY(cleartty_keybind_table_init(&keys, w->keys.entries, w->keys.count));
        for (uint32_t j = 0u; j < w->tab_count; ++j) {
            const cleartty_workspace_tab *t = &w->tabs[j];
            TRY(plain(t->name, CLEARTTY_WORKSPACE_MAX_NAME_BYTES, CLEARTTY_WORKSPACE_MAX_NAME_UNITS, false));
            TRY(plain(t->title, CLEARTTY_WORKSPACE_MAX_NAME_BYTES, CLEARTTY_WORKSPACE_MAX_NAME_UNITS, false));
            TRY(plain(t->profile, CLEARTTY_PROFILE_MAX_ID_BYTES, CLEARTTY_PROFILE_MAX_ID_BYTES, false));
            for (size_t p = 0u; p < t->profile.bytes.len; ++p) {
                unsigned char c = (unsigned char)t->profile.bytes.data[p];
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-')) return CLEARTTY_INVALID_DATA;
            }
            TRY(plain(t->command, CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES, 32766u, true));
            TRY(plain(t->directory, CLEARTTY_CONFIG_MAX_PATH_BYTES, 32766u, true));
            uint32_t panes = 0u;
            TRY(cleartty_split_validate(&t->split, &panes));
            if (t->focused_pane >= CLEARTTY_SPLIT_MAX_PANES || (panes & (1u << t->focused_pane)) == 0u) return CLEARTTY_INVALID_DATA;
            cleartty_pane_rect rects[CLEARTTY_SPLIT_MAX_PANES]; uint32_t count = 0u;
            TRY(cleartty_split_arrange(&t->split, w->cols, w->rows, rects, &count));
            if (t->zoomed && count <= 1u) return CLEARTTY_INVALID_DATA;
            for (unsigned p = 0u; p < CLEARTTY_SPLIT_MAX_PANES; ++p) {
                const cleartty_workspace_pane *pane = &t->panes[p];
                if (pane->present != ((panes & (1u << p)) != 0u)) return CLEARTTY_INVALID_DATA;
                if (!pane->present) {
                    if (pane->rows != 0u || pane->cols != 0u || !owned_bytes_empty(&pane->transcript) || !owned_bytes_empty(&pane->directory))
                        return CLEARTTY_INVALID_DATA;
                    continue;
                }
                TRY(plain(pane->directory, CLEARTTY_CONFIG_MAX_PATH_BYTES, 32766u, true));
                if (pane->rows == 0u || pane->rows > CLEARTTY_MAX_SCREEN_ROWS) return CLEARTTY_INVALID_DATA;
                uint32_t rows = 0u;
                TRY(cleartty_transcript_measure(workspace_metadata_upstream(s), pane->transcript.bytes, pane->cols, &rows));
                if (w->config.surface.scrollback_lines < 0 || w->config.surface.scrollback_lines > CLEARTTY_HISTORY_MAX_ROWS) return CLEARTTY_INVALID_DATA;
                uint32_t capacity = (uint32_t)w->config.surface.scrollback_lines;
                if (capacity < rows) capacity = rows;
                if ((uint64_t)capacity * pane->cols * sizeof(cleartty_cell) > CLEARTTY_HISTORY_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
            }
        }
    }
    wire encoded = {.length = CLEARTTY_WORKSPACE_MAX_BYTES, .offset = HEADER_BYTES};
    return payload_put(&encoded, s);
}

stl_allocator workspace_metadata_upstream(const cleartty_workspace *workspace) {
    return workspace->_storage->memory.upstream;
}
cleartty_status cleartty_workspace_create(stl_allocator allocator, cleartty_workspace **out) {
    if (out == NULL || !allocator_valid(allocator))
        return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    void *block = NULL;
    stl_status status = allocator.allocate(allocator.context, sizeof(workspace_owner), &block);
    if (status != STL_OK) return workspace_storage_status(status);
    if (block == NULL) return CLEARTTY_INVALID_DATA;
    workspace_owner *owner = block; memset(owner, 0, sizeof(*owner));
    owner->storage.memory = (workspace_memory){allocator, sizeof(*owner)};
    owner->graph._storage = &owner->storage; *out = &owner->graph; return CLEARTTY_OK;
}
cleartty_status cleartty_workspace_grow_windows(cleartty_workspace *s, uint32_t count) {
    if (s == NULL || count == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (s->_storage == NULL || s->window_count != storage_count(s->_storage->windows) ||
        s->windows != vec_alloc_at(s->_storage->windows, 0u) || count < s->window_count)
        return CLEARTTY_INVALID_STATE;
    cleartty_status status;
    if (s->_storage->windows == NULL)
        status = workspace_vec_new(&s->_storage->memory, sizeof(cleartty_workspace_window), _Alignof(cleartty_workspace_window),
            count, &s->_storage->windows);
    else status = workspace_storage_status(vec_alloc_resize(s->_storage->windows, count));
    if (status != CLEARTTY_OK) return status;
    s->windows = vec_alloc_at(s->_storage->windows, 0u); s->window_count = count; return CLEARTTY_OK;
}
cleartty_status cleartty_workspace_grow_tabs(cleartty_workspace *s, uint32_t window, uint32_t count) {
    if (s == NULL || count == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (s->_storage == NULL || s->window_count != storage_count(s->_storage->windows) ||
        s->windows != vec_alloc_at(s->_storage->windows, 0u) || window >= s->window_count)
        return CLEARTTY_INVALID_STATE;
    cleartty_workspace_window *w = &s->windows[window];
    if (w->tab_count != storage_count(w->_tabs_storage) || w->tabs != vec_alloc_at(w->_tabs_storage, 0u) ||
        count < w->tab_count) return CLEARTTY_INVALID_STATE;
    cleartty_status status;
    if (w->_tabs_storage == NULL)
        status = workspace_vec_new(&s->_storage->memory, sizeof(cleartty_workspace_tab), _Alignof(cleartty_workspace_tab),
            count, &w->_tabs_storage);
    else status = workspace_storage_status(vec_alloc_resize(w->_tabs_storage, count));
    if (status != CLEARTTY_OK) return status;
    w->tabs = vec_alloc_at(w->_tabs_storage, 0u); w->tab_count = count; return CLEARTTY_OK;
}
void cleartty_workspace_destroy(cleartty_workspace *s) {
    if (s == NULL) return;
    /* Allocated extents also cover partial graphs with malformed public counts. */
    for (size_t i = 0u; i < storage_count(s->_storage->windows); ++i) {
        cleartty_workspace_window *w = vec_alloc_at(s->_storage->windows, i);
        cleartty_config_source_destroy(w->source);
        cleartty_owned_bytes_destroy(&w->command); cleartty_owned_bytes_destroy(&w->config_path); cleartty_owned_bytes_destroy(&w->keybind_path);
        for (size_t j = 0u; j < storage_count(w->_tabs_storage); ++j) {
            cleartty_workspace_tab *t = vec_alloc_at(w->_tabs_storage, j);
            cleartty_owned_bytes_destroy(&t->name); cleartty_owned_bytes_destroy(&t->profile); cleartty_owned_bytes_destroy(&t->command);
            cleartty_owned_bytes_destroy(&t->directory); cleartty_owned_bytes_destroy(&t->title);
            for (unsigned p = 0u; p < CLEARTTY_SPLIT_MAX_PANES; ++p) {
                cleartty_owned_bytes_destroy(&t->panes[p].transcript); cleartty_owned_bytes_destroy(&t->panes[p].directory);
            }
        }
        vec_alloc_destroy(w->_tabs_storage);
    }
    vec_alloc_destroy(s->_storage->windows);
    if (s->_storage->memory.bytes != sizeof(workspace_owner)) abort();
    stl_allocator allocator = s->_storage->memory.upstream;
    allocator.deallocate(allocator.context, s, sizeof(workspace_owner));
}
static cleartty_status source_put(wire *out, const cleartty_config_source *source, int generation) {
    TRY(u32_put(out, (uint32_t)generation));
    size_t count = cleartty_config_source_file_count(source);
    TRY(u32_put(out, (uint32_t)count));
    for (size_t i = 0u; i < count; ++i) {
        const cleartty_config_file *f = NULL; TRY(cleartty_config_source_file_at(source, i, &f));
        TRY(view_put(out, f->path)); TRY(view_put(out, f->text));
        TRY(u64_put(out, f->device)); TRY(u64_put(out, f->object)); TRY(u64_put(out, f->object_high));
    }
    return CLEARTTY_OK;
}
cleartty_status workspace_source_wire_size(const cleartty_config_source *source, int generation, size_t *out) {
    wire measure = {.length = CLEARTTY_WORKSPACE_MAX_BYTES};
    TRY(source_put(&measure, source, generation)); *out = measure.offset; return CLEARTTY_OK;
}
static cleartty_status source_get(wire *in,stl_allocator allocator,cleartty_workspace_window *w) {
    uint32_t generation = 0u, count = 0u;
    TRY(limited_get(in, INT_MAX, &generation)); TRY(limited_get(in, CLEARTTY_CONFIG_MAX_FILES, &count));
    if (count == 0u) return CLEARTTY_INVALID_DATA;
    cleartty_config_file files[CLEARTTY_CONFIG_MAX_FILES] = {0};
    cleartty_status status = CLEARTTY_OK; size_t bytes = 0u;
    for (uint32_t i = 0u; i < count && status == CLEARTTY_OK; ++i) {
        cleartty_config_file *f = &files[i];
        status = view_get(in, CLEARTTY_CONFIG_MAX_PATH_BYTES, &f->path);
        if (status == CLEARTTY_OK) status = view_get(in, CLEARTTY_CONFIG_MAX_SOURCE_BYTES, &f->text);
        if (status == CLEARTTY_OK && f->text.len > CLEARTTY_CONFIG_MAX_SOURCE_BYTES-bytes) status = CLEARTTY_CAPACITY_EXCEEDED;
        if (status == CLEARTTY_OK) { bytes += f->text.len; status = u64_get(in, &f->device); }
        if (status == CLEARTTY_OK) status = u64_get(in, &f->object);
        if (status == CLEARTTY_OK) status = u64_get(in, &f->object_high);
    }
    if (status == CLEARTTY_OK) status = cleartty_config_source_replay(allocator,files, count, (int)generation, &w->config, &w->source);
    return status;
}
static cleartty_status tab_put(wire *out, const cleartty_workspace_tab *t) {
    TRY(u32_put(out, t->focused_pane)); TRY(u32_put(out, t->zoomed));
    TRY(text_put(out, t->name)); TRY(text_put(out, t->profile)); TRY(text_put(out, t->command));
    TRY(text_put(out, t->directory)); TRY(text_put(out, t->title));
    for (unsigned i = 0u; i < CLEARTTY_SPLIT_MAX_NODES; ++i) {
        const cleartty_split_node *n = &t->split.nodes[i];
        uint32_t flags = n->used ? 1u | (n->branch ? 2u | (n->vertical ? 4u : 0u) : 0u) : 0u;
        TRY(u32_put(out, flags)); TRY(u32_put(out, n->used && n->branch ? n->first : 0u));
        TRY(u32_put(out, n->used && n->branch ? n->second : 0u));
        TRY(u32_put(out, n->used && !n->branch ? n->pane : 0u));
        TRY(u32_put(out, n->used && n->branch ? n->ratio : 0u));
    }
    for (unsigned i = 0u; i < CLEARTTY_SPLIT_MAX_PANES; ++i) {
        const cleartty_workspace_pane *p = &t->panes[i]; TRY(u32_put(out, p->present));
        if (p->present) { TRY(u32_put(out, p->rows)); TRY(u32_put(out, p->cols)); TRY(text_put(out, p->directory)); TRY(text_put(out, p->transcript)); }
    }
    return CLEARTTY_OK;
}
static cleartty_status tab_get(wire *in, cleartty_workspace_tab *t) {
    TRY(limited_get(in, CLEARTTY_SPLIT_MAX_PANES-1u, &t->focused_pane)); TRY(flag_get(in, &t->zoomed));
    TRY(text_get(in, CLEARTTY_WORKSPACE_MAX_NAME_BYTES, &t->name)); TRY(text_get(in, CLEARTTY_PROFILE_MAX_ID_BYTES, &t->profile));
    TRY(text_get(in, CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES, &t->command)); TRY(text_get(in, CLEARTTY_CONFIG_MAX_PATH_BYTES, &t->directory));
    TRY(text_get(in, CLEARTTY_WORKSPACE_MAX_NAME_BYTES, &t->title));
    for (unsigned i = 0u; i < CLEARTTY_SPLIT_MAX_NODES; ++i) {
        uint32_t flags = 0u, first = 0u, second = 0u, pane = 0u, ratio = 0u;
        TRY(limited_get(in, 7u, &flags)); TRY(limited_get(in, CLEARTTY_SPLIT_MAX_NODES-1u, &first));
        TRY(limited_get(in, CLEARTTY_SPLIT_MAX_NODES-1u, &second)); TRY(limited_get(in, CLEARTTY_SPLIT_MAX_PANES-1u, &pane));
        TRY(limited_get(in, CLEARTTY_SPLIT_RATIO_SCALE-1u, &ratio));
        if ((flags != 0u && flags != 1u && flags != 3u && flags != 7u) ||
            ((flags & 2u) == 0u && (first != 0u || second != 0u || ratio != 0u)) ||
            ((flags & 2u) != 0u && pane != 0u) || (flags == 0u && pane != 0u)) return CLEARTTY_INVALID_DATA;
        t->split.nodes[i] = (cleartty_split_node){(uint8_t)first, (uint8_t)second, (uint8_t)pane,
            (flags & 2u) != 0u, (flags & 4u) != 0u, (flags & 1u) != 0u, (uint16_t)ratio};
    }
    for (unsigned i = 0u; i < CLEARTTY_SPLIT_MAX_PANES; ++i) {
        cleartty_workspace_pane *p = &t->panes[i]; TRY(flag_get(in, &p->present));
        if (p->present) { TRY(limited_get(in, CLEARTTY_MAX_SCREEN_ROWS, &p->rows)); TRY(limited_get(in, CLEARTTY_MAX_SCREEN_COLS, &p->cols)); TRY(text_get(in, CLEARTTY_CONFIG_MAX_PATH_BYTES, &p->directory)); TRY(text_get(in, CLEARTTY_TRANSCRIPT_MAX_BYTES, &p->transcript)); }
    }
    return CLEARTTY_OK;
}
static cleartty_status payload_put(wire *out, const cleartty_workspace *s) {
    TRY(u32_put(out, s->window_count)); TRY(u32_put(out, s->active_window));
    for (uint32_t i = 0u; i < s->window_count; ++i) {
        const cleartty_workspace_window *w = &s->windows[i];
        TRY(u32_put(out, w->rows)); TRY(u32_put(out, w->cols)); TRY(u32_put(out, w->active_tab)); TRY(u32_put(out, w->tab_count));
        TRY(u32_put(out, (uint32_t)w->x)); TRY(u32_put(out, (uint32_t)w->y));
        TRY(u32_put(out, w->width)); TRY(u32_put(out, w->height)); TRY(u32_put(out, w->maximized));
        TRY(u32_put(out, w->keybinds_explicit));
        TRY(text_put(out, w->command)); TRY(text_put(out, w->config_path)); TRY(text_put(out, w->keybind_path));
        TRY(source_put(out, w->source, w->config.generation));
        cleartty_keybind_table keys; TRY(cleartty_keybind_table_init(&keys, w->keys.entries, w->keys.count));
        TRY(u32_put(out, (uint32_t)keys.count));
        for (size_t k = 0u; k < keys.count; ++k) {
            TRY(u32_put(out, keys.entries[k].key)); TRY(u32_put(out, keys.entries[k].mods)); TRY(u32_put(out, (uint32_t)keys.entries[k].action));
        }
        for (uint32_t t = 0u; t < w->tab_count; ++t) TRY(tab_put(out, &w->tabs[t]));
    }
    return CLEARTTY_OK;
}
static cleartty_status payload_get(wire *in, cleartty_workspace *s) {
    uint32_t windows = 0u, active = 0u;
    TRY(u32_get(in, &windows)); TRY(u32_get(in, &active));
    if (windows == 0u || active >= windows || windows > (in->length-in->offset)/WORKSPACE_WINDOW_MIN_BYTES)
        return CLEARTTY_INVALID_DATA;
    TRY(cleartty_workspace_grow_windows(s, windows)); s->active_window = active;
    for (uint32_t i = 0u; i < s->window_count; ++i) {
        cleartty_workspace_window *w = &s->windows[i]; uint32_t x = 0u, y = 0u;
        TRY(limited_get(in, CLEARTTY_MAX_SCREEN_ROWS, &w->rows)); TRY(limited_get(in, CLEARTTY_MAX_SCREEN_COLS, &w->cols));
        uint32_t tabs = 0u;
        TRY(u32_get(in, &w->active_tab)); TRY(u32_get(in, &tabs));
        if (tabs == 0u || w->active_tab >= tabs || tabs > (in->length-in->offset)/WORKSPACE_TAB_MIN_BYTES)
            return CLEARTTY_INVALID_DATA;
        TRY(cleartty_workspace_grow_tabs(s, i, tabs));
        TRY(u32_get(in, &x)); TRY(u32_get(in, &y));
        /* Preserve signed coordinates without implementation-defined uint casts. */
        w->x = x <= INT32_MAX ? (int32_t)x : -1-(int32_t)(UINT32_MAX-x);
        w->y = y <= INT32_MAX ? (int32_t)y : -1-(int32_t)(UINT32_MAX-y);
        TRY(limited_get(in, INT32_MAX, &w->width)); TRY(limited_get(in, INT32_MAX, &w->height)); TRY(flag_get(in, &w->maximized));
        TRY(flag_get(in, &w->keybinds_explicit));
        TRY(text_get(in, CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES, &w->command)); TRY(text_get(in, CLEARTTY_CONFIG_MAX_PATH_BYTES, &w->config_path));
        TRY(text_get(in, CLEARTTY_CONFIG_MAX_PATH_BYTES, &w->keybind_path)); TRY(source_get(in,workspace_metadata_upstream(s),w));
        uint32_t count = 0u; cleartty_keybind entries[CLEARTTY_KEYBIND_MAX_ENTRIES];
        TRY(limited_get(in, CLEARTTY_KEYBIND_MAX_ENTRIES, &count));
        for (uint32_t k = 0u; k < count; ++k) {
            uint32_t action = 0u; TRY(u32_get(in, &entries[k].key)); TRY(u32_get(in, &entries[k].mods));
            TRY(limited_get(in, INT_MAX, &action)); entries[k].action = (cleartty_action)action;
        }
        TRY(cleartty_keybind_table_init(&w->keys, entries, count));
        for (uint32_t t = 0u; t < w->tab_count; ++t) TRY(tab_get(in, &w->tabs[t]));
    }
    return CLEARTTY_OK;
}
cleartty_status cleartty_workspace_encode(stl_allocator allocator,const cleartty_workspace *s,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || s == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    TRY(cleartty_workspace_validate(s));
    wire measure = {.length = CLEARTTY_WORKSPACE_MAX_BYTES, .offset = HEADER_BYTES};
    TRY(payload_put(&measure, s));
    cleartty_owned_bytes bytes={0}; TRY(owned_bytes_allocate(allocator,measure.offset,CLEARTTY_WORKSPACE_MAX_BYTES,&bytes));
    wire output = {.output = (unsigned char *)bytes.bytes.data, .length = measure.offset, .offset = HEADER_BYTES};
    cleartty_status status = payload_put(&output, s);
    if (status == CLEARTTY_OK && output.offset != measure.offset) status = CLEARTTY_INVALID_STATE;
    if (status == CLEARTTY_OK) {
        uint32_t crc = (uint32_t)crc32(0u, (const Bytef *)bytes.bytes.data+HEADER_BYTES, (uInt)(measure.offset-HEADER_BYTES));
        output.offset = 0u;
        status = put(&output, "CTTYSESS", 8u);
        if (status == CLEARTTY_OK) status = u32_put(&output, FORMAT_VERSION);
        if (status == CLEARTTY_OK) status = u32_put(&output, (uint32_t)measure.offset);
        if (status == CLEARTTY_OK) status = u32_put(&output, crc);
        if (status == CLEARTTY_OK) status = u32_put(&output, 0u);
    }
    if (status == CLEARTTY_OK) *out = bytes; else cleartty_owned_bytes_destroy(&bytes);
    return status;
}
cleartty_status cleartty_workspace_decode(stl_allocator allocator, vstr bytes, cleartty_workspace **out) {
    if (!allocator_valid(allocator) || !vstr_is_valid(bytes) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    if (bytes.len > CLEARTTY_WORKSPACE_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (bytes.len < HEADER_BYTES || memcmp(bytes.data, "CTTYSESS", 8u) != 0) return CLEARTTY_INVALID_DATA;
    wire input = {.input = (const unsigned char *)bytes.data, .length = bytes.len, .offset = 8u, .allocator=allocator};
    uint32_t version = 0u, length = 0u, crc = 0u, reserved = 0u;
    TRY(u32_get(&input, &version)); TRY(u32_get(&input, &length)); TRY(u32_get(&input, &crc)); TRY(u32_get(&input, &reserved));
    if (version != FORMAT_VERSION || length != bytes.len || reserved != 0u ||
        crc != (uint32_t)crc32(0u, (const Bytef *)bytes.data+HEADER_BYTES, (uInt)(bytes.len-HEADER_BYTES))) return CLEARTTY_INVALID_DATA;
    cleartty_workspace *s = NULL; TRY(cleartty_workspace_create(allocator, &s));
    cleartty_status status = payload_get(&input, s);
    if (status == CLEARTTY_OK && input.offset != input.length) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) status = cleartty_workspace_validate(s);
    if (status == CLEARTTY_OK) *out = s; else cleartty_workspace_destroy(s);
    return status;
}
#undef TRY
