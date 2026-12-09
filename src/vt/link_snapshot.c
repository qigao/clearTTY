#include "screen_internal.h"
#include "hyperlink_internal.h"
#include "../common/allocation_internal.h"
#include <cstl/vec_alloc.h>

enum { LINK_SNAPSHOT_BYTES = CLEARTTY_LINK_MAX_VISIBLE_TARGETS*(CLEARTTY_LINK_MAX_BYTES+1) };
typedef struct link_snapshot_owner {
    cleartty_link_snapshot value; /* Public immutable first member; one owner. */
    stl_allocator allocator;
    vec_alloc_t *bytes;
} link_snapshot_owner;

void cleartty_link_snapshot_destroy(cleartty_link_snapshot *snapshot) {
    if (snapshot == NULL) return;
    link_snapshot_owner *owner=(link_snapshot_owner *)snapshot;
    stl_allocator allocator=owner->allocator;
    vec_alloc_destroy(owner->bytes);
    allocator.deallocate(allocator.context,owner,sizeof(*owner));
}

static cleartty_status link_snapshot_allocate(stl_allocator allocator,link_snapshot_owner **out) {
    void *storage=NULL; size_t bytes=0u;
    cleartty_status status=array_allocate(allocator,1u,sizeof(link_snapshot_owner),&storage,&bytes);
    if (status!=CLEARTTY_OK) return status;
    link_snapshot_owner *owner=storage; owner->allocator=allocator; *out=owner;
    return CLEARTTY_OK;
}

static cleartty_status link_snapshot_add(cleartty_link_snapshot *snapshot, vstr uri, uint32_t row, uint32_t col) {
    if (!cleartty_hyperlink_uri_allowed(uri)) return CLEARTTY_OK;
    for (size_t i = 0u; i < snapshot->count; ++i)
        if (vstr_eq(uri, snapshot->targets[i].uri)) return CLEARTTY_OK;
    if (snapshot->count == CLEARTTY_LINK_MAX_VISIBLE_TARGETS) return CLEARTTY_CAPACITY_EXCEEDED;
    link_snapshot_owner *owner=(link_snapshot_owner *)snapshot;
    if (owner->bytes==NULL) {
        stl_status created=vec_alloc_new_bytes(1u,1u,LINK_SNAPSHOT_BYTES,&owner->allocator,&owner->bytes);
        if (created!=STL_OK) return status_from_allocation(created);
    }
    const vec_t *view=vec_alloc_view(owner->bytes);
    size_t used=vec_size(view),offsets[CLEARTTY_LINK_MAX_VISIBLE_TARGETS];
    if (uri.len>CLEARTTY_LINK_MAX_BYTES || used>LINK_SNAPSHOT_BYTES-(uri.len+1u)) return CLEARTTY_CAPACITY_EXCEEDED;
    const char *old=vec_data_const(view);
    for (size_t i=0u;i<snapshot->count;++i) offsets[i]=(size_t)(snapshot->targets[i].uri.data-old);
    stl_status resized=vec_alloc_resize(owner->bytes,used+uri.len+1u);
    if (resized!=STL_OK) return status_from_allocation(resized);
    char *data=vec_alloc_at(owner->bytes,0u);
    for (size_t i=0u;i<snapshot->count;++i) snapshot->targets[i].uri.data=data+offsets[i];
    memcpy(data+used,uri.data,uri.len); data[used+uri.len]='\0';
    snapshot->targets[snapshot->count++] = (cleartty_link_target){vstr_from_buf(data+used,uri.len), row, col};
    return CLEARTTY_OK;
}

cleartty_status cleartty_link_snapshot_create(stl_allocator allocator,const cleartty_link_target *targets,
    size_t count,uint64_t generation,cleartty_link_snapshot **out) {
    if (!allocator_valid(allocator) || out==NULL || (count!=0u && targets==NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (count>CLEARTTY_LINK_MAX_VISIBLE_TARGETS) return CLEARTTY_CAPACITY_EXCEEDED;
    for (size_t i=0u;i<count;++i) {
        if (!vstr_is_valid(targets[i].uri)) return CLEARTTY_INVALID_ARGUMENT;
        if (targets[i].uri.len>CLEARTTY_LINK_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
        if (!cleartty_hyperlink_uri_allowed(targets[i].uri)) return CLEARTTY_INVALID_DATA;
    }
    link_snapshot_owner *owner=NULL;
    cleartty_status status=link_snapshot_allocate(allocator,&owner);
    if (status!=CLEARTTY_OK) return status;
    for (size_t i=0u;i<count && status==CLEARTTY_OK;++i)
        status=link_snapshot_add(&owner->value,targets[i].uri,targets[i].row,targets[i].col);
    if (status!=CLEARTTY_OK) { cleartty_link_snapshot_destroy(&owner->value); return status; }
    owner->value.generation=generation; *out=&owner->value;
    return CLEARTTY_OK;
}

cleartty_status cleartty_screen_links_snapshot(const cleartty_screen *screen, cleartty_link_snapshot **out) {
    if (screen == NULL || screen->cells == NULL || out == NULL || screen->rows == 0u || screen->cols == 0u)
        return CLEARTTY_INVALID_ARGUMENT;
    if (screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->view_offset > screen->history_count) return CLEARTTY_INVALID_STATE;
    if (!allocator_valid(screen->_allocator)) return CLEARTTY_INVALID_ARGUMENT;
    link_snapshot_owner *owner=NULL;
    cleartty_status allocated=link_snapshot_allocate(screen->_allocator,&owner);
    if (allocated!=CLEARTTY_OK) return allocated;
    cleartty_link_snapshot *snapshot=&owner->value;
    uint32_t top = screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
    unsigned previous_id = 0u;
    bool plain_start = true, tried_wrapper = false;
    cleartty_status status = CLEARTTY_OK;
    for (uint32_t row = 0u; row < screen->rows; ++row) {
        const cleartty_cell *cells; cleartty_row_state state;
        status = screen_text_row(screen, top + row, &cells, &state);
        if (status != CLEARTTY_OK) break;
        uint32_t end = state.wrap_at != 0u ? state.wrap_at : state.used;
        for (uint32_t col = 0u; col < end;) {
            const cleartty_cell *cell = &cells[col];
            if (cleartty_cell_is_continuation(cell) || (cell->width != 1u && cell->width != 2u) ||
                cell->width > end - col || (cell->width == 2u && !cleartty_cell_is_continuation(&cells[col + 1u]))) {
                status = CLEARTTY_INVALID_DATA; break;
            }
            cleartty_grapheme_view text;
            status = cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text);
            if (status != CLEARTTY_OK) break;
            unsigned id = cell->attrs >> CLEARTTY_ATTR_LINK_SHIFT;
            uint32_t scalar = text.scalars[0];
            bool lookup = id != 0u ? id != previous_id : plain_start && !link_text_delimiter(scalar) &&
                (!link_text_wrapper(scalar) || !tried_wrapper);
            if (lookup) {
                char uri[CLEARTTY_LINK_MAX_BYTES + 1u]; size_t length;
                status = cleartty_screen_copy_hyperlink(screen, row, col, uri, sizeof(uri), &length);
                if (status != CLEARTTY_OK) break;
                status = link_snapshot_add(snapshot, vstr_from_buf(uri, length), row, col);
                if (status != CLEARTTY_OK) break;
                if (id == 0u && link_text_wrapper(scalar)) tried_wrapper = true;
                if (id == 0u && (length != 0u || !link_text_wrapper(scalar))) plain_start = false;
            }
            if (id != 0u || link_text_delimiter(scalar)) { plain_start = true; tried_wrapper = false; }
            previous_id = id;
            col += cell->width;
        }
        if (status != CLEARTTY_OK) break;
        if (state.wrap_at == 0u) { plain_start = true; tried_wrapper = false; previous_id = 0u; }
    }
    if (status != CLEARTTY_OK) { cleartty_link_snapshot_destroy(snapshot); return status; }
    snapshot->generation = screen->generation;
    *out = snapshot;
    return CLEARTTY_OK;
}
