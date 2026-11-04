#include <cleartty/workspace_capture.h>
#include "workspace_storage.h"

typedef struct capture_budget { size_t text, wire; stl_allocator allocator; } capture_budget;
static gty_status charge(capture_budget *budget, size_t bytes) {
    if (bytes > budget->wire) return GTY_CAPACITY_EXCEEDED;
    budget->wire -= bytes; return GTY_OK;
}
static gty_status text_copy(vstr value, size_t maximum, capture_budget *budget, gty_owned_bytes *out) {
    if (!vstr_is_valid(value)) return GTY_INVALID_ARGUMENT;
    if (value.len > maximum) return GTY_CAPACITY_EXCEEDED;
    gty_status status = charge(budget, 4u+value.len);
    if (status != GTY_OK) return status;
    if (value.len == 0u) return GTY_OK;
    return gty_owned_bytes_copy(budget->allocator,value,GTY_WORKSPACE_MAX_BYTES,out);
}

/* The raw path is already owned, so the provider may expire all earlier views.
 * A partial resolved output also belongs to the candidate's cleanup path. */
static gty_status resolve(gty_workspace_source *source, capture_budget *budget, gty_owned_bytes *path) {
    gty_owned_bytes full={0};
    vstr raw = path->bytes;
    size_t old_length = raw.len;
    gty_status status = gty_workspace_source_resolve_path(source, budget->allocator, &raw, &full);
    gty_owned_bytes_destroy(path); *path=full;
    if (status == GTY_OK && !gty_owned_bytes_matches(&full,budget->allocator)) return GTY_INVALID_DATA;
    if (status == GTY_OK && full.bytes.len == 0u) return GTY_INVALID_DATA;
    if (status == GTY_OK && full.bytes.len > GTY_CONFIG_MAX_PATH_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (status == GTY_OK) {
        size_t length = full.bytes.len;
        if (length > old_length) status = charge(budget, length-old_length);
        else budget->wire += old_length-length;
    }
    return status;
}

static gty_status capture_tab(gty_workspace_source *source, uint32_t window, uint32_t index,
    capture_budget *budget, gty_workspace_tab *out) {
    gty_workspace_tab_ref ref = {window, index};
    gty_workspace_tab_view view = {0};
    gty_status status = gty_workspace_source_tab(source, &ref, &view);
    if (status != GTY_OK) return status;
    status = charge(budget, GTY_WORKSPACE_TAB_FIXED_BYTES);
    if (status != GTY_OK) return status;
    out->split = view.split; out->focused_pane = view.focused_pane; out->zoomed = view.zoomed;
    status = text_copy(view.name, GTY_WORKSPACE_MAX_NAME_BYTES, budget, &out->name);
    if (status == GTY_OK) status = text_copy(view.profile, GTY_PROFILE_MAX_ID_BYTES, budget, &out->profile);
    if (status == GTY_OK) status = text_copy(view.command, GTY_WORKSPACE_MAX_LAUNCH_BYTES, budget, &out->command);
    if (status == GTY_OK) status = text_copy(view.directory, GTY_CONFIG_MAX_PATH_BYTES, budget, &out->directory);
    if (status == GTY_OK) status = text_copy(view.title, GTY_WORKSPACE_MAX_NAME_BYTES, budget, &out->title);
    if (status == GTY_OK) status = resolve(source, budget, &out->directory);
    for (uint32_t p = 0u; status == GTY_OK && p < GTY_SPLIT_MAX_PANES; ++p) {
        size_t maximum = budget->wire >= 16u ? budget->wire-16u : 0u;
        if (maximum > budget->text) maximum = budget->text;
        gty_workspace_pane_ref pane_ref = {window, index, p, maximum, budget->allocator};
        gty_workspace_pane *pane = &out->panes[p];
        status = gty_workspace_source_pane(source, &pane_ref, pane);
        if (status != GTY_OK) break;
        if (!gty_owned_bytes_matches(&pane->transcript,budget->allocator) ||
            !gty_owned_bytes_matches(&pane->directory,budget->allocator)) { status=GTY_INVALID_DATA; break; }
        if (!pane->present) {
            if (pane->rows != 0u || pane->cols != 0u || !gty_owned_bytes_empty(&pane->transcript) || !gty_owned_bytes_empty(&pane->directory)) status = GTY_INVALID_DATA;
            continue;
        }
        size_t length = pane->transcript.bytes.len;
        size_t directory_length = pane->directory.bytes.len;
        if (directory_length == 0u) status = GTY_INVALID_DATA;
        else if (length > maximum || directory_length > GTY_CONFIG_MAX_PATH_BYTES) status = GTY_CAPACITY_EXCEEDED;
        else {
            status = charge(budget, 16u+directory_length+length);
            if (status == GTY_OK) budget->text -= length;
            if (status == GTY_OK) status = resolve(source,budget,&pane->directory);
        }
    }
    return status;
}

static gty_status capture_window(gty_workspace_source *source, uint32_t index,
    capture_budget *budget, gty_workspace *candidate) {
    gty_workspace_window_view view = {0};
    gty_status status = gty_workspace_source_window(source, index, &view);
    if (status != GTY_OK) return status;
    if (view.tab_count == 0u || view.active_tab >= view.tab_count) return GTY_INVALID_DATA;
    if (view.keys.count > GTY_KEYBIND_MAX_ENTRIES) return GTY_INVALID_DATA;
    status = charge(budget, 10u*4u+4u+view.keys.count*12u);
    if (status == GTY_OK) status = gty_workspace_grow_tabs(candidate, index, view.tab_count);
    if (status != GTY_OK) return status;
    gty_workspace_window *out = &candidate->windows[index];
    out->rows = view.rows; out->cols = view.cols; out->x = view.x; out->y = view.y;
    out->width = view.width; out->height = view.height; out->maximized = view.maximized;
    out->active_tab = view.active_tab;
    out->keybinds_explicit = view.keybinds_explicit; out->keys = view.keys;
    const gty_config_file *root = NULL;
    size_t source_bytes = 0u;
    status = gty_workspace_source_wire_size(view.source, view.generation, &source_bytes);
    if (status == GTY_OK) status = charge(budget, source_bytes);
    if (status != GTY_OK) return status;
    status = gty_config_source_file_at(view.source, 0u, &root);
    if (status == GTY_OK) status = text_copy(root->path, GTY_CONFIG_MAX_PATH_BYTES, budget, &out->config_path);
    if (status == GTY_OK) status = text_copy(view.command, GTY_WORKSPACE_MAX_LAUNCH_BYTES, budget, &out->command);
    if (status == GTY_OK) status = text_copy(view.keybind_path, GTY_CONFIG_MAX_PATH_BYTES, budget, &out->keybind_path);
    if (status == GTY_OK) status = gty_config_source_clone(gty_workspace_metadata_upstream(candidate),view.source, view.generation, &out->config, &out->source);
    if (status == GTY_OK && out->keybind_path.bytes.data != NULL) status = resolve(source, budget, &out->keybind_path);
    for (uint32_t i = 0u; status == GTY_OK && i < out->tab_count; ++i)
        status = capture_tab(source, index, i, budget, &out->tabs[i]);
    return status;
}

gty_status gty_workspace_capture(stl_allocator allocator, gty_workspace_source source, size_t max_transcript_bytes, gty_workspace **out) {
    if (!gty_allocator_valid(allocator) || out == NULL || !gty_workspace_source_valid(&source) || max_transcript_bytes > GTY_WORKSPACE_MAX_BYTES)
        return GTY_INVALID_ARGUMENT;
    if (*out != NULL) return GTY_INVALID_STATE;
    gty_workspace_capture_info info = {0};
    gty_status status = gty_workspace_source_describe(&source, &info);
    if (status != GTY_OK) return status;
    if (info.window_count == 0u || info.active_window >= info.window_count) return GTY_INVALID_DATA;
    gty_workspace *candidate = NULL;
    status = gty_workspace_create(allocator, &candidate);
    if (status != GTY_OK) return status;
    status = gty_workspace_grow_windows(candidate, info.window_count);
    candidate->active_window = info.active_window;
    capture_budget budget = {max_transcript_bytes, GTY_WORKSPACE_MAX_BYTES-24u-8u,allocator};
    for (uint32_t i = 0u; status == GTY_OK && i < info.window_count; ++i)
        status = capture_window(&source, i, &budget, candidate);
    if (status == GTY_OK) status = gty_workspace_validate(candidate);
    if (status == GTY_OK) *out = candidate;
    else gty_workspace_destroy(candidate);
    return status;
}
