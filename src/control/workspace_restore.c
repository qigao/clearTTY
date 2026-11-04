#include <cleartty/workspace_restore.h>
#include <cleartty/tab_topology.h>
#include <cleartty/transcript.h>
#include "workspace_storage.h"

typedef struct restore_tab_plan { gty_pane_rect panes[GTY_SPLIT_MAX_PANES]; } restore_tab_plan;

static gty_status plan_window(stl_allocator allocator, const gty_workspace_window *window, const gty_restore_grid *grid,
    restore_tab_plan *out) {
    if (grid->cols == 0u || grid->cols > GTY_MAX_SCREEN_COLS || grid->rows == 0u ||
        grid->rows > GTY_MAX_SCREEN_ROWS || grid->history_rows > GTY_HISTORY_MAX_ROWS) return GTY_INVALID_DATA;
    for (uint32_t i = 0u; i < window->tab_count; ++i) {
        const gty_workspace_tab *tab = &window->tabs[i];
        gty_tab_topology state;
        gty_status status = gty_tab_topology_restore(&tab->split, tab->focused_pane, tab->zoomed, &state);
        if (status != GTY_OK) return status;
        gty_tab_projection full;
        status = gty_tab_topology_project(&state, grid->cols, grid->rows, true, &full);
        if (status != GTY_OK) return status;
        /* Restoration must fit the actual native grid, without expanding the
         * saved window or importing text before discovering an invalid size. */
        if (full.cols != grid->cols || full.rows != grid->rows) return GTY_CAPACITY_EXCEEDED;
        for (uint32_t p = 0u; p < full.count; ++p) {
            gty_pane_rect rect = full.panes[p];
            if (state.zoomed && rect.pane == state.focused_pane)
                rect = (gty_pane_rect){0u, 0u, grid->cols, grid->rows, rect.pane};
            uint32_t rows;
            status = gty_transcript_measure(allocator, tab->panes[rect.pane].transcript.bytes, rect.cols, &rows);
            if (status != GTY_OK) return status;
            uint32_t capacity = grid->history_rows < rows ? rows : grid->history_rows;
            if ((uint64_t)capacity * rect.cols * sizeof(gty_cell) > GTY_HISTORY_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
            out[i].panes[rect.pane] = rect;
        }
    }
    return GTY_OK;
}

static gty_status restore_apply(const gty_workspace *saved, gty_workspace_restore_target target,
    restore_tab_plan *plan) {
    gty_status status;
    size_t offset = 0u;
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        const gty_restore_window request = {i, &saved->windows[i]};
        status = gty_workspace_restore_target_initialize(&target, &request);
        if (status != GTY_OK) return status;
    }
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        const gty_restore_window request = {i, &saved->windows[i]};
        gty_restore_grid grid = {0};
        status = gty_workspace_restore_target_surface(&target, &request, &grid);
        if (status != GTY_OK) return status;
        status = plan_window(gty_workspace_metadata_upstream(saved), request.saved, &grid, plan+offset);
        if (status != GTY_OK) return status;
        offset += request.saved->tab_count;
    }
    offset = 0u;
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        const gty_workspace_window *window = &saved->windows[i];
        for (uint32_t j = 0u; j < window->tab_count; ++j) {
            const gty_workspace_tab *tab = &window->tabs[j];
            const gty_restore_tab request = {i, j, tab};
            status = gty_workspace_restore_target_tab(&target, &request);
            if (status != GTY_OK) return status;
            for (uint32_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (tab->panes[p].present) {
                const gty_restore_pane pane = {i, j, plan[offset+j].panes[p], &tab->panes[p]};
                status = gty_workspace_restore_target_pane(&target, &pane);
                if (status != GTY_OK) return status;
            }
        }
        offset += window->tab_count;
        const gty_restore_window request = {i, window};
        status = gty_workspace_restore_target_activate(&target, &request);
        if (status != GTY_OK) return status;
    }
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        status = gty_workspace_restore_target_publish(&target, i);
        if (status != GTY_OK) return status;
    }
    return gty_workspace_restore_target_focus(&target, saved->active_window);
}
gty_status gty_workspace_restore(const gty_workspace *saved, gty_workspace_restore_target target) {
    if (!gty_workspace_restore_target_valid(&target)) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_workspace_validate(saved);
    if (status != GTY_OK) return status;
    size_t tabs = 0u;
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        if (saved->windows[i].tab_count > SIZE_MAX-tabs) return GTY_CAPACITY_EXCEEDED;
        tabs += saved->windows[i].tab_count;
    }
    gty_workspace_memory memory = {.upstream = gty_workspace_metadata_upstream(saved)};
    vec_alloc_t *storage = NULL;
    status = workspace_vec_new(&memory, sizeof(restore_tab_plan), _Alignof(restore_tab_plan), tabs, &storage);
    if (status == GTY_OK) status = restore_apply(saved, target, vec_alloc_at(storage, 0u));
    vec_alloc_destroy(storage);
    if (memory.bytes != 0u) abort();
    return status;
}
