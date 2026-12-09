#include <cleartty/workspace_restore.h>
#include <cleartty/tab_topology.h>
#include <cleartty/transcript.h>
#include "workspace_storage.h"

typedef struct restore_tab_plan { cleartty_pane_rect panes[CLEARTTY_SPLIT_MAX_PANES]; } restore_tab_plan;

static cleartty_status plan_window(stl_allocator allocator, const cleartty_workspace_window *window, const cleartty_restore_grid *grid,
    restore_tab_plan *out) {
    if (grid->cols == 0u || grid->cols > CLEARTTY_MAX_SCREEN_COLS || grid->rows == 0u ||
        grid->rows > CLEARTTY_MAX_SCREEN_ROWS || grid->history_rows > CLEARTTY_HISTORY_MAX_ROWS) return CLEARTTY_INVALID_DATA;
    for (uint32_t i = 0u; i < window->tab_count; ++i) {
        const cleartty_workspace_tab *tab = &window->tabs[i];
        cleartty_tab_topology state;
        cleartty_status status = cleartty_tab_topology_restore(&tab->split, tab->focused_pane, tab->zoomed, &state);
        if (status != CLEARTTY_OK) return status;
        cleartty_tab_projection full;
        status = cleartty_tab_topology_project(&state, grid->cols, grid->rows, true, &full);
        if (status != CLEARTTY_OK) return status;
        /* Restoration must fit the actual native grid, without expanding the
         * saved window or importing text before discovering an invalid size. */
        if (full.cols != grid->cols || full.rows != grid->rows) return CLEARTTY_CAPACITY_EXCEEDED;
        for (uint32_t p = 0u; p < full.count; ++p) {
            cleartty_pane_rect rect = full.panes[p];
            if (state.zoomed && rect.pane == state.focused_pane)
                rect = (cleartty_pane_rect){0u, 0u, grid->cols, grid->rows, rect.pane};
            uint32_t rows;
            status = cleartty_transcript_measure(allocator, tab->panes[rect.pane].transcript.bytes, rect.cols, &rows);
            if (status != CLEARTTY_OK) return status;
            uint32_t capacity = grid->history_rows < rows ? rows : grid->history_rows;
            if ((uint64_t)capacity * rect.cols * sizeof(cleartty_cell) > CLEARTTY_HISTORY_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
            out[i].panes[rect.pane] = rect;
        }
    }
    return CLEARTTY_OK;
}

static cleartty_status restore_apply(const cleartty_workspace *saved, cleartty_workspace_restore_target target,
    restore_tab_plan *plan) {
    cleartty_status status;
    size_t offset = 0u;
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        const cleartty_restore_window request = {i, &saved->windows[i]};
        status = cleartty_workspace_restore_target_initialize(&target, &request);
        if (status != CLEARTTY_OK) return status;
    }
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        const cleartty_restore_window request = {i, &saved->windows[i]};
        cleartty_restore_grid grid = {0};
        status = cleartty_workspace_restore_target_surface(&target, &request, &grid);
        if (status != CLEARTTY_OK) return status;
        status = plan_window(workspace_metadata_upstream(saved), request.saved, &grid, plan+offset);
        if (status != CLEARTTY_OK) return status;
        offset += request.saved->tab_count;
    }
    offset = 0u;
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        const cleartty_workspace_window *window = &saved->windows[i];
        for (uint32_t j = 0u; j < window->tab_count; ++j) {
            const cleartty_workspace_tab *tab = &window->tabs[j];
            const cleartty_restore_tab request = {i, j, tab};
            status = cleartty_workspace_restore_target_tab(&target, &request);
            if (status != CLEARTTY_OK) return status;
            for (uint32_t p = 0u; p < CLEARTTY_SPLIT_MAX_PANES; ++p) if (tab->panes[p].present) {
                const cleartty_restore_pane pane = {i, j, plan[offset+j].panes[p], &tab->panes[p]};
                status = cleartty_workspace_restore_target_pane(&target, &pane);
                if (status != CLEARTTY_OK) return status;
            }
        }
        offset += window->tab_count;
        const cleartty_restore_window request = {i, window};
        status = cleartty_workspace_restore_target_activate(&target, &request);
        if (status != CLEARTTY_OK) return status;
    }
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        status = cleartty_workspace_restore_target_publish(&target, i);
        if (status != CLEARTTY_OK) return status;
    }
    return cleartty_workspace_restore_target_focus(&target, saved->active_window);
}
cleartty_status cleartty_workspace_restore(const cleartty_workspace *saved, cleartty_workspace_restore_target target) {
    if (!cleartty_workspace_restore_target_valid(&target)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_workspace_validate(saved);
    if (status != CLEARTTY_OK) return status;
    size_t tabs = 0u;
    for (uint32_t i = 0u; i < saved->window_count; ++i) {
        if (saved->windows[i].tab_count > SIZE_MAX-tabs) return CLEARTTY_CAPACITY_EXCEEDED;
        tabs += saved->windows[i].tab_count;
    }
    workspace_memory memory = {.upstream = workspace_metadata_upstream(saved)};
    vec_alloc_t *storage = NULL;
    status = workspace_vec_new(&memory, sizeof(restore_tab_plan), _Alignof(restore_tab_plan), tabs, &storage);
    if (status == CLEARTTY_OK) status = restore_apply(saved, target, vec_alloc_at(storage, 0u));
    vec_alloc_destroy(storage);
    if (memory.bytes != 0u) abort();
    return status;
}
