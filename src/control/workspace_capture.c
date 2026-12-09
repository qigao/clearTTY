#include <cleartty/workspace_capture.h>
#include "workspace_storage.h"

typedef struct capture_budget { size_t text, wire; stl_allocator allocator; } capture_budget;
static cleartty_status charge(capture_budget *budget, size_t bytes) {
    if (bytes > budget->wire) return CLEARTTY_CAPACITY_EXCEEDED;
    budget->wire -= bytes; return CLEARTTY_OK;
}
static cleartty_status text_copy(vstr value, size_t maximum, capture_budget *budget, cleartty_owned_bytes *out) {
    if (!vstr_is_valid(value)) return CLEARTTY_INVALID_ARGUMENT;
    if (value.len > maximum) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_status status = charge(budget, 4u+value.len);
    if (status != CLEARTTY_OK) return status;
    if (value.len == 0u) return CLEARTTY_OK;
    return cleartty_owned_bytes_copy(budget->allocator,value,CLEARTTY_WORKSPACE_MAX_BYTES,out);
}

/* The raw path is already owned, so the provider may expire all earlier views.
 * A partial resolved output also belongs to the candidate's cleanup path. */
static cleartty_status resolve(cleartty_workspace_source *source, capture_budget *budget, cleartty_owned_bytes *path) {
    cleartty_owned_bytes full={0};
    vstr raw = path->bytes;
    size_t old_length = raw.len;
    cleartty_status status = cleartty_workspace_source_resolve_path(source, budget->allocator, &raw, &full);
    cleartty_owned_bytes_destroy(path); *path=full;
    if (status == CLEARTTY_OK && !owned_bytes_matches(&full,budget->allocator)) return CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK && full.bytes.len == 0u) return CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK && full.bytes.len > CLEARTTY_CONFIG_MAX_PATH_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (status == CLEARTTY_OK) {
        size_t length = full.bytes.len;
        if (length > old_length) status = charge(budget, length-old_length);
        else budget->wire += old_length-length;
    }
    return status;
}

static cleartty_status capture_tab(cleartty_workspace_source *source, uint32_t window, uint32_t index,
    capture_budget *budget, cleartty_workspace_tab *out) {
    cleartty_workspace_tab_ref ref = {window, index};
    cleartty_workspace_tab_view view = {0};
    cleartty_status status = cleartty_workspace_source_tab(source, &ref, &view);
    if (status != CLEARTTY_OK) return status;
    status = charge(budget, WORKSPACE_TAB_FIXED_BYTES);
    if (status != CLEARTTY_OK) return status;
    out->split = view.split; out->focused_pane = view.focused_pane; out->zoomed = view.zoomed;
    status = text_copy(view.name, CLEARTTY_WORKSPACE_MAX_NAME_BYTES, budget, &out->name);
    if (status == CLEARTTY_OK) status = text_copy(view.profile, CLEARTTY_PROFILE_MAX_ID_BYTES, budget, &out->profile);
    if (status == CLEARTTY_OK) status = text_copy(view.command, CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES, budget, &out->command);
    if (status == CLEARTTY_OK) status = text_copy(view.directory, CLEARTTY_CONFIG_MAX_PATH_BYTES, budget, &out->directory);
    if (status == CLEARTTY_OK) status = text_copy(view.title, CLEARTTY_WORKSPACE_MAX_NAME_BYTES, budget, &out->title);
    if (status == CLEARTTY_OK) status = resolve(source, budget, &out->directory);
    for (uint32_t p = 0u; status == CLEARTTY_OK && p < CLEARTTY_SPLIT_MAX_PANES; ++p) {
        size_t maximum = budget->wire >= 16u ? budget->wire-16u : 0u;
        if (maximum > budget->text) maximum = budget->text;
        cleartty_workspace_pane_ref pane_ref = {window, index, p, maximum, budget->allocator};
        cleartty_workspace_pane *pane = &out->panes[p];
        status = cleartty_workspace_source_pane(source, &pane_ref, pane);
        if (status != CLEARTTY_OK) break;
        if (!owned_bytes_matches(&pane->transcript,budget->allocator) ||
            !owned_bytes_matches(&pane->directory,budget->allocator)) { status=CLEARTTY_INVALID_DATA; break; }
        if (!pane->present) {
            if (pane->rows != 0u || pane->cols != 0u || !owned_bytes_empty(&pane->transcript) || !owned_bytes_empty(&pane->directory)) status = CLEARTTY_INVALID_DATA;
            continue;
        }
        size_t length = pane->transcript.bytes.len;
        size_t directory_length = pane->directory.bytes.len;
        if (directory_length == 0u) status = CLEARTTY_INVALID_DATA;
        else if (length > maximum || directory_length > CLEARTTY_CONFIG_MAX_PATH_BYTES) status = CLEARTTY_CAPACITY_EXCEEDED;
        else {
            status = charge(budget, 16u+directory_length+length);
            if (status == CLEARTTY_OK) budget->text -= length;
            if (status == CLEARTTY_OK) status = resolve(source,budget,&pane->directory);
        }
    }
    return status;
}

static cleartty_status capture_window(cleartty_workspace_source *source, uint32_t index,
    capture_budget *budget, cleartty_workspace *candidate) {
    cleartty_workspace_window_view view = {0};
    cleartty_status status = cleartty_workspace_source_window(source, index, &view);
    if (status != CLEARTTY_OK) return status;
    if (view.tab_count == 0u || view.active_tab >= view.tab_count) return CLEARTTY_INVALID_DATA;
    if (view.keys.count > CLEARTTY_KEYBIND_MAX_ENTRIES) return CLEARTTY_INVALID_DATA;
    status = charge(budget, 10u*4u+4u+view.keys.count*12u);
    if (status == CLEARTTY_OK) status = cleartty_workspace_grow_tabs(candidate, index, view.tab_count);
    if (status != CLEARTTY_OK) return status;
    cleartty_workspace_window *out = &candidate->windows[index];
    out->rows = view.rows; out->cols = view.cols; out->x = view.x; out->y = view.y;
    out->width = view.width; out->height = view.height; out->maximized = view.maximized;
    out->active_tab = view.active_tab;
    out->keybinds_explicit = view.keybinds_explicit; out->keys = view.keys;
    const cleartty_config_file *root = NULL;
    size_t source_bytes = 0u;
    status = workspace_source_wire_size(view.source, view.generation, &source_bytes);
    if (status == CLEARTTY_OK) status = charge(budget, source_bytes);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_config_source_file_at(view.source, 0u, &root);
    if (status == CLEARTTY_OK) status = text_copy(root->path, CLEARTTY_CONFIG_MAX_PATH_BYTES, budget, &out->config_path);
    if (status == CLEARTTY_OK) status = text_copy(view.command, CLEARTTY_WORKSPACE_MAX_LAUNCH_BYTES, budget, &out->command);
    if (status == CLEARTTY_OK) status = text_copy(view.keybind_path, CLEARTTY_CONFIG_MAX_PATH_BYTES, budget, &out->keybind_path);
    if (status == CLEARTTY_OK) status = cleartty_config_source_clone(workspace_metadata_upstream(candidate),view.source, view.generation, &out->config, &out->source);
    if (status == CLEARTTY_OK && out->keybind_path.bytes.data != NULL) status = resolve(source, budget, &out->keybind_path);
    for (uint32_t i = 0u; status == CLEARTTY_OK && i < out->tab_count; ++i)
        status = capture_tab(source, index, i, budget, &out->tabs[i]);
    return status;
}

cleartty_status cleartty_workspace_capture(stl_allocator allocator, cleartty_workspace_source source, size_t max_transcript_bytes, cleartty_workspace **out) {
    if (!allocator_valid(allocator) || out == NULL || !cleartty_workspace_source_valid(&source) || max_transcript_bytes > CLEARTTY_WORKSPACE_MAX_BYTES)
        return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    cleartty_workspace_capture_info info = {0};
    cleartty_status status = cleartty_workspace_source_describe(&source, &info);
    if (status != CLEARTTY_OK) return status;
    if (info.window_count == 0u || info.active_window >= info.window_count) return CLEARTTY_INVALID_DATA;
    cleartty_workspace *candidate = NULL;
    status = cleartty_workspace_create(allocator, &candidate);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_workspace_grow_windows(candidate, info.window_count);
    candidate->active_window = info.active_window;
    capture_budget budget = {max_transcript_bytes, CLEARTTY_WORKSPACE_MAX_BYTES-24u-8u,allocator};
    for (uint32_t i = 0u; status == CLEARTTY_OK && i < info.window_count; ++i)
        status = capture_window(&source, i, &budget, candidate);
    if (status == CLEARTTY_OK) status = cleartty_workspace_validate(candidate);
    if (status == CLEARTTY_OK) *out = candidate;
    else cleartty_workspace_destroy(candidate);
    return status;
}
