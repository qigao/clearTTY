#include "screen_internal.h"
#include "hyperlink_internal.h"
#include "../common/allocation_internal.h"
#include <cstl/vec_alloc.h>

enum { GTY_LINK_SNAPSHOT_BYTES = GTY_LINK_MAX_VISIBLE_TARGETS*(GTY_LINK_MAX_BYTES+1) };
typedef struct gty_link_snapshot_owner {
    gty_link_snapshot value; /* Public immutable first member; one owner. */
    stl_allocator allocator;
    vec_alloc_t *bytes;
} gty_link_snapshot_owner;

void gty_link_snapshot_destroy(gty_link_snapshot *snapshot) {
    if (snapshot == NULL) return;
    gty_link_snapshot_owner *owner=(gty_link_snapshot_owner *)snapshot;
    stl_allocator allocator=owner->allocator;
    vec_alloc_destroy(owner->bytes);
    allocator.deallocate(allocator.context,owner,sizeof(*owner));
}

static gty_status gty_link_snapshot_allocate(stl_allocator allocator,gty_link_snapshot_owner **out) {
    void *storage=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(allocator,1u,sizeof(gty_link_snapshot_owner),&storage,&bytes);
    if (status!=GTY_OK) return status;
    gty_link_snapshot_owner *owner=storage; owner->allocator=allocator; *out=owner;
    return GTY_OK;
}

static gty_status gty_link_snapshot_add(gty_link_snapshot *snapshot, vstr uri, uint32_t row, uint32_t col) {
    if (!gty_hyperlink_uri_allowed(uri)) return GTY_OK;
    for (size_t i = 0u; i < snapshot->count; ++i)
        if (vstr_eq(uri, snapshot->targets[i].uri)) return GTY_OK;
    if (snapshot->count == GTY_LINK_MAX_VISIBLE_TARGETS) return GTY_CAPACITY_EXCEEDED;
    gty_link_snapshot_owner *owner=(gty_link_snapshot_owner *)snapshot;
    if (owner->bytes==NULL) {
        stl_status created=vec_alloc_new_bytes(1u,1u,GTY_LINK_SNAPSHOT_BYTES,&owner->allocator,&owner->bytes);
        if (created!=STL_OK) return gty_allocation_status(created);
    }
    const vec_t *view=vec_alloc_view(owner->bytes);
    size_t used=vec_size(view),offsets[GTY_LINK_MAX_VISIBLE_TARGETS];
    if (uri.len>GTY_LINK_MAX_BYTES || used>GTY_LINK_SNAPSHOT_BYTES-(uri.len+1u)) return GTY_CAPACITY_EXCEEDED;
    const char *old=vec_data_const(view);
    for (size_t i=0u;i<snapshot->count;++i) offsets[i]=(size_t)(snapshot->targets[i].uri.data-old);
    stl_status resized=vec_alloc_resize(owner->bytes,used+uri.len+1u);
    if (resized!=STL_OK) return gty_allocation_status(resized);
    char *data=vec_alloc_at(owner->bytes,0u);
    for (size_t i=0u;i<snapshot->count;++i) snapshot->targets[i].uri.data=data+offsets[i];
    memcpy(data+used,uri.data,uri.len); data[used+uri.len]='\0';
    snapshot->targets[snapshot->count++] = (gty_link_target){vstr_from_buf(data+used,uri.len), row, col};
    return GTY_OK;
}

gty_status gty_link_snapshot_create(stl_allocator allocator,const gty_link_target *targets,
    size_t count,uint64_t generation,gty_link_snapshot **out) {
    if (!gty_allocator_valid(allocator) || out==NULL || (count!=0u && targets==NULL)) return GTY_INVALID_ARGUMENT;
    if (count>GTY_LINK_MAX_VISIBLE_TARGETS) return GTY_CAPACITY_EXCEEDED;
    for (size_t i=0u;i<count;++i) {
        if (!vstr_is_valid(targets[i].uri)) return GTY_INVALID_ARGUMENT;
        if (targets[i].uri.len>GTY_LINK_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
        if (!gty_hyperlink_uri_allowed(targets[i].uri)) return GTY_INVALID_DATA;
    }
    gty_link_snapshot_owner *owner=NULL;
    gty_status status=gty_link_snapshot_allocate(allocator,&owner);
    if (status!=GTY_OK) return status;
    for (size_t i=0u;i<count && status==GTY_OK;++i)
        status=gty_link_snapshot_add(&owner->value,targets[i].uri,targets[i].row,targets[i].col);
    if (status!=GTY_OK) { gty_link_snapshot_destroy(&owner->value); return status; }
    owner->value.generation=generation; *out=&owner->value;
    return GTY_OK;
}

gty_status gty_screen_links_snapshot(const gty_screen *screen, gty_link_snapshot **out) {
    if (screen == NULL || screen->cells == NULL || out == NULL || screen->rows == 0u || screen->cols == 0u)
        return GTY_INVALID_ARGUMENT;
    if (screen->rows > GTY_MAX_SCREEN_ROWS || screen->cols > GTY_MAX_SCREEN_COLS ||
        screen->history_count > screen->history_capacity || screen->history_capacity > GTY_HISTORY_MAX_ROWS ||
        screen->view_offset > screen->history_count) return GTY_INVALID_STATE;
    if (!gty_allocator_valid(screen->_allocator)) return GTY_INVALID_ARGUMENT;
    gty_link_snapshot_owner *owner=NULL;
    gty_status allocated=gty_link_snapshot_allocate(screen->_allocator,&owner);
    if (allocated!=GTY_OK) return allocated;
    gty_link_snapshot *snapshot=&owner->value;
    uint32_t top = screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
    unsigned previous_id = 0u;
    bool plain_start = true, tried_wrapper = false;
    gty_status status = GTY_OK;
    for (uint32_t row = 0u; row < screen->rows; ++row) {
        const gty_cell *cells; gty_row_state state;
        status = gty_screen_text_row(screen, top + row, &cells, &state);
        if (status != GTY_OK) break;
        uint32_t end = state.wrap_at != 0u ? state.wrap_at : state.used;
        for (uint32_t col = 0u; col < end;) {
            const gty_cell *cell = &cells[col];
            if (gty_cell_is_continuation(cell) || (cell->width != 1u && cell->width != 2u) ||
                cell->width > end - col || (cell->width == 2u && !gty_cell_is_continuation(&cells[col + 1u]))) {
                status = GTY_INVALID_DATA; break;
            }
            gty_grapheme_view text;
            status = gty_grapheme_decode(screen->graphemes, &cell->codepoint, &text);
            if (status != GTY_OK) break;
            unsigned id = cell->attrs >> GTY_ATTR_LINK_SHIFT;
            uint32_t scalar = text.scalars[0];
            bool lookup = id != 0u ? id != previous_id : plain_start && !gty_link_text_delimiter(scalar) &&
                (!gty_link_text_wrapper(scalar) || !tried_wrapper);
            if (lookup) {
                char uri[GTY_LINK_MAX_BYTES + 1u]; size_t length;
                status = gty_screen_copy_hyperlink(screen, row, col, uri, sizeof(uri), &length);
                if (status != GTY_OK) break;
                status = gty_link_snapshot_add(snapshot, vstr_from_buf(uri, length), row, col);
                if (status != GTY_OK) break;
                if (id == 0u && gty_link_text_wrapper(scalar)) tried_wrapper = true;
                if (id == 0u && (length != 0u || !gty_link_text_wrapper(scalar))) plain_start = false;
            }
            if (id != 0u || gty_link_text_delimiter(scalar)) { plain_start = true; tried_wrapper = false; }
            previous_id = id;
            col += cell->width;
        }
        if (status != GTY_OK) break;
        if (state.wrap_at == 0u) { plain_start = true; tried_wrapper = false; previous_id = 0u; }
    }
    if (status != GTY_OK) { gty_link_snapshot_destroy(snapshot); return status; }
    snapshot->generation = screen->generation;
    *out = snapshot;
    return GTY_OK;
}
