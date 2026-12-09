#include "screen_internal.h"
#include <cleartty/regex_snapshot.h>
#include "../common/allocation_internal.h"
#include "../common/checked.h"

typedef struct regex_entry {
    cleartty_regex_target target;
    uint64_t *versions;
    size_t bytes;
    uint32_t first_row, row_count;
} regex_entry;
struct cleartty_regex_snapshot {
    stl_allocator allocator;
    cleartty_regex_snapshot_limits limits;
    regex_entry *entries;
    size_t entries_bytes, count, bytes, text_bytes;
    uint32_t cols;
    bool alternate;
};
typedef struct regex_collect {
    cleartty_regex_snapshot *snapshot;
    const cleartty_screen *screen; /* Only borrowed by this synchronous constructor. */
} regex_collect;

void cleartty_regex_snapshot_destroy(cleartty_regex_snapshot *snapshot) {
    if (snapshot == NULL) return;
    stl_allocator allocator = snapshot->allocator;
    for (size_t i = 0u; i < snapshot->count; ++i) {
        regex_entry *entry = &snapshot->entries[i];
        allocator.deallocate(allocator.context,entry->versions,entry->bytes);
    }
    if (snapshot->entries != NULL)
        allocator.deallocate(allocator.context,snapshot->entries,snapshot->entries_bytes);
    allocator.deallocate(allocator.context,snapshot,sizeof(*snapshot));
}
size_t cleartty_regex_snapshot_count(const cleartty_regex_snapshot *snapshot) {
    return snapshot == NULL ? 0u : snapshot->count;
}
cleartty_status cleartty_regex_snapshot_at(const cleartty_regex_snapshot *snapshot, size_t index,
    const cleartty_regex_target **out) {
    if (snapshot == NULL || index >= snapshot->count || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = &snapshot->entries[index].target; return CLEARTTY_OK;
}
static cleartty_status regex_context(const cleartty_screen *screen, const cleartty_regex_match *match,
    uint32_t *out_first, uint32_t *out_last) {
    uint32_t first = match->captures[0].first.row, last = match->captures[0].last.row;
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    const cleartty_cell *cells; cleartty_row_state state;
    while (first != 0u) {
        cleartty_status status = screen_text_row(screen,first-1u,&cells,&state);
        if (status != CLEARTTY_OK) return status;
        if (state.wrap_at == 0u) break;
        --first;
    }
    while (last+1u < total) {
        cleartty_status status = screen_text_row(screen,last,&cells,&state);
        if (status != CLEARTTY_OK) return status;
        if (state.wrap_at == 0u) break;
        ++last;
    }
    *out_first = first; *out_last = last; return CLEARTTY_OK;
}
static cleartty_status regex_collect_target(void *context, const cleartty_regex_match *match) {
    regex_collect *collect = context; cleartty_regex_snapshot *snapshot = collect->snapshot;
    const cleartty_screen *screen = collect->screen;
    uint32_t first, last;
    cleartty_status status = regex_context(screen,match,&first,&last);
    if (status != CLEARTTY_OK) return status;
    size_t lengths[CLEARTTY_REGEX_MAX_CAPTURES+1] = {0}, text_bytes = 0u;
    for (size_t i = 0u; i <= match->capture_count; ++i) {
        const cleartty_regex_capture *capture = &match->captures[i];
        if (!capture->matched) continue;
        cleartty_selection range = {capture->first.row,capture->first.col,capture->last.row,capture->last.col,true,false};
        status = cleartty_screen_copy_logical_lines(screen,&range,NULL,0u,&lengths[i]);
        if (status != CLEARTTY_CAPACITY_EXCEEDED) return status == CLEARTTY_OK ? CLEARTTY_INVALID_STATE : status;
        size_t terminated;
        if (!size_add(lengths[i],1u,&terminated) || !size_add(text_bytes,terminated,&text_bytes))
            return CLEARTTY_CAPACITY_EXCEEDED;
    }
    size_t next_text, version_bytes, bytes, next_bytes;
    uint32_t rows = last-first+1u;
    if (!size_add(snapshot->text_bytes,text_bytes,&next_text) || next_text > snapshot->limits.text_bytes ||
        !size_mul(rows,sizeof(uint64_t),&version_bytes) || !size_add(version_bytes,text_bytes,&bytes) ||
        !size_add(snapshot->bytes,bytes,&next_bytes) || next_bytes > snapshot->limits.storage_bytes)
        return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t allocated = 0u;
    status = array_allocate(snapshot->allocator,bytes,1u,&storage,&allocated);
    if (status != CLEARTTY_OK) return status;
    uint64_t *versions = storage;
    for (uint32_t row = 0u; row < rows; ++row) {
        versions[row] = cleartty_screen_logical_row_token(screen,first+row);
        if (versions[row] == 0u) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
    }
    regex_entry entry = {.target={.match=*match},.versions=versions,.bytes=allocated,.first_row=first,.row_count=rows};
    char *text = (char *)storage+version_bytes;
    for (size_t i = 0u; status == CLEARTTY_OK && i <= match->capture_count; ++i) {
        const cleartty_regex_capture *capture = &match->captures[i];
        if (!capture->matched) continue;
        cleartty_selection range = {capture->first.row,capture->first.col,capture->last.row,capture->last.col,true,false};
        size_t written;
        status = cleartty_screen_copy_logical_lines(screen,&range,text,lengths[i]+1u,&written);
        if (status != CLEARTTY_OK) break;
        if (written != lengths[i]) { status = CLEARTTY_INVALID_STATE; break; }
        entry.target.text[i] = vstr_from_buf(text,written); text += written+1u;
    }
    if (status != CLEARTTY_OK) { snapshot->allocator.deallocate(snapshot->allocator.context,storage,allocated); return status; }
    snapshot->entries[snapshot->count++] = entry; snapshot->bytes = next_bytes; snapshot->text_bytes = next_text;
    return CLEARTTY_OK;
}
cleartty_status cleartty_screen_regex_snapshot(stl_allocator allocator, const cleartty_screen *screen,
    const uint32_t *pattern, size_t length, uint32_t first_row, uint32_t last_row,
    cleartty_regex_snapshot_limits limits, cleartty_regex_snapshot **out) {
    if (!allocator_valid(allocator) || screen == NULL || out == NULL || *out != NULL ||
        limits.matches > CLEARTTY_REGEX_MAX_MATCHES || limits.work == 0u || limits.work > CLEARTTY_REGEX_MAX_WORK ||
        limits.text_bytes > CLEARTTY_REGEX_SNAPSHOT_MAX_TEXT || limits.storage_bytes == 0u ||
        limits.storage_bytes > CLEARTTY_REGEX_SNAPSHOT_MAX_STORAGE) return CLEARTTY_INVALID_ARGUMENT;
    size_t entries_bytes, bytes;
    if (!size_mul(limits.matches,sizeof(regex_entry),&entries_bytes) ||
        !size_add(sizeof(cleartty_regex_snapshot),entries_bytes,&bytes) || bytes > limits.storage_bytes)
        return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t allocated = 0u;
    cleartty_status status = array_allocate(allocator,1u,sizeof(cleartty_regex_snapshot),&storage,&allocated);
    if (status != CLEARTTY_OK) return status;
    cleartty_regex_snapshot *snapshot = storage;
    *snapshot = (cleartty_regex_snapshot){.allocator=allocator,.limits=limits,.bytes=bytes,
        .cols=screen->cols,.alternate=screen->alternate_active};
    if (entries_bytes != 0u) {
        storage = NULL;
        status = array_allocate(allocator,limits.matches,sizeof(regex_entry),&storage,&snapshot->entries_bytes);
        if (status == CLEARTTY_OK) snapshot->entries = storage;
    }
    if (status == CLEARTTY_OK) {
        regex_collect collect = {snapshot,screen}; cleartty_regex_scan scan;
        status = cleartty_screen_regex_matches(screen,pattern,length,first_row,last_row,limits.matches,limits.work,
            regex_collect_target,&collect,&scan);
    }
    if (status != CLEARTTY_OK) { cleartty_regex_snapshot_destroy(snapshot); return status; }
    *out = snapshot; return CLEARTTY_OK;
}
cleartty_status cleartty_screen_regex_snapshot_current(const cleartty_screen *screen,
    const cleartty_regex_snapshot *snapshot, size_t index, cleartty_regex_target_state *out) {
    if (screen == NULL || screen->cells == NULL || snapshot == NULL || index >= snapshot->count || out == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    if (screen->rows == 0u || screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols == 0u || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->row_tokens == NULL || screen->row_states == NULL ||
        (screen->history_capacity != 0u && screen->history_start >= screen->history_capacity) ||
        (screen->history_count != 0u && (screen->history_cells == NULL || screen->history_row_tokens == NULL ||
            screen->history_row_states == NULL))) return CLEARTTY_INVALID_STATE;
    cleartty_regex_target_state result = {0};
    if (screen->alternate_active != snapshot->alternate || screen->cols != snapshot->cols) { *out = result; return CLEARTTY_OK; }
    const regex_entry *entry = &snapshot->entries[index];
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count), row;
    for (row = 0u; row < total; ++row)
        if (cleartty_screen_logical_row_token(screen,row) == entry->versions[0]) break;
    if (entry->row_count > total-row) { *out = result; return CLEARTTY_OK; }
    for (uint32_t i = 1u; i < entry->row_count; ++i)
        if (cleartty_screen_logical_row_token(screen,row+i) != entry->versions[i]) { *out = result; return CLEARTTY_OK; }
    const cleartty_cell *cells; cleartty_row_state state;
    if (row != 0u) {
        cleartty_status status = screen_text_row(screen,row-1u,&cells,&state);
        if (status != CLEARTTY_OK) return status;
        if (state.wrap_at != 0u) { *out = result; return CLEARTTY_OK; }
    }
    uint32_t last = row+entry->row_count-1u;
    cleartty_status status = screen_text_row(screen,last,&cells,&state);
    if (status != CLEARTTY_OK) return status;
    if (state.wrap_at != 0u && last+1u < total) { *out = result; return CLEARTTY_OK; }
    result.current = true; result.match = entry->target.match;
    for (size_t i = 0u; i <= result.match.capture_count; ++i) {
        cleartty_regex_capture *capture = &result.match.captures[i];
        if (!capture->matched) continue;
        capture->first.row = row+(capture->first.row-entry->first_row);
        capture->last.row = row+(capture->last.row-entry->first_row);
    }
    *out = result; return CLEARTTY_OK;
}
