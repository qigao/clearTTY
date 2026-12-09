#ifndef CLEARTTY_TEST_WORKSPACE_SOURCE_FIXTURE_H
#define CLEARTTY_TEST_WORKSPACE_SOURCE_FIXTURE_H
#include <cleartty/workspace_capture.h>
#include <core/fmt.h>
#include <string.h>

typedef struct capture_fixture {
    stl_allocator foreign_allocator;
    bool wrong_pane_allocator,wrong_path_allocator,invalid_pane_view,invalid_path_view,invalid_path_utf8;
    cleartty_config config;
    cleartty_config_source *source;
    cleartty_config_diagnostic diagnostic;
    cleartty_keybind_table keys;
    uint32_t windows, tabs, active;
    unsigned calls, fail_at, reads, pane_calls;
    size_t remaining_seen;
    bool expire, drop_source, partial_error, ignore_allowance, empty, ghost, empty_directory, invalid_absent;
    bool resolve_empty, resolve_oversized;
    unsigned directory_fault;
    char scratch[128];
} capture_fixture;

static cleartty_status capture_read(void *self, vstr parent, vstr name, size_t limit, cleartty_config_file *out) {
    capture_fixture *f = self; (void)parent; (void)name; (void)limit; ++f->reads;
    cleartty_config_file file = {.device = 1u, .object = 2u};
    file.path = vstr_from_cstr("/cfg/root.ini"); file.text = vstr_from_cstr("[font]\nfamily=Fixture\n");
    return cleartty_config_file_copy(cleartty_heap_allocator(),&file,out);
}
static bool enter(capture_fixture *f) {
    if (f->expire) memset(f->scratch, '!', sizeof(f->scratch));
    return ++f->calls == f->fail_at;
}
static cleartty_status capture_describe(void *self, cleartty_workspace_capture_info *out) {
    capture_fixture *f = self;
    if (enter(f)) return CLEARTTY_IO_ERROR;
    *out = (cleartty_workspace_capture_info){f->windows, f->active}; return CLEARTTY_OK;
}
static cleartty_status window_view(void *self, uint32_t index, cleartty_workspace_window_view *out) {
    capture_fixture *f = self;
    if (enter(f)) return CLEARTTY_IO_ERROR;
    if (index >= f->windows) return CLEARTTY_INVALID_ARGUMENT;
    memcpy(f->scratch, "root shell\0keys.conf", sizeof("root shell\0keys.conf"));
    *out = (cleartty_workspace_window_view){.rows = 24u, .cols = 80u, .width = 800u, .height = 600u,
        .x = -100, .y = 20, .maximized = index != 0u, .tab_count = f->tabs,
        .active_tab = f->tabs-1u, .generation = 17, .source = f->source,
        .keys = f->keys, .keybinds_explicit = true,
        .command = vstr_from_cstr(f->scratch), .keybind_path = vstr_from_cstr(f->scratch+sizeof("root shell"))};
    return CLEARTTY_OK;
}
static cleartty_status tab_view(void *self, const cleartty_workspace_tab_ref *ref, cleartty_workspace_tab_view *out) {
    capture_fixture *f = self;
    if (enter(f)) return CLEARTTY_IO_ERROR;
    if (ref->window >= f->windows || ref->tab >= f->tabs) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_split_init(&out->split, 2u);
    if (status == CLEARTTY_OK && ref->tab == 0u) status = cleartty_split_add(&out->split, 2u, 0u, true);
    if (status != CLEARTTY_OK) return status;
    out->focused_pane = 2u; out->zoomed = ref->tab == 0u;
    memcpy(f->scratch, "name\0profile\0child shell\0.\0title", sizeof("name\0profile\0child shell\0.\0title"));
    char *value = f->scratch;
    out->name = vstr_from_cstr(value); value += sizeof("name");
    out->profile = vstr_from_cstr(value); value += sizeof("profile");
    out->command = vstr_from_cstr(value); value += sizeof("child shell");
    out->directory = vstr_from_cstr(value); value += sizeof(".");
    if (f->empty_directory) out->directory = (vstr){0};
    out->title = vstr_from_cstr(value); return CLEARTTY_OK;
}
static cleartty_status pane(void *self, const cleartty_workspace_pane_ref *ref, cleartty_workspace_pane *out) {
    capture_fixture *f = self; ++f->pane_calls; f->remaining_seen = ref->max_transcript_bytes;
    stl_allocator selected=f->wrong_pane_allocator ? f->foreign_allocator : ref->allocator;
    if (enter(f)) {
        if (f->partial_error) {
            cleartty_status status=cleartty_owned_bytes_copy(selected,vstr_from_cstr("partial\n"),CLEARTTY_WORKSPACE_MAX_BYTES,&out->transcript);
            if (status==CLEARTTY_OK) status=cleartty_owned_bytes_copy(selected,vstr_from_cstr("partial-dir"),CLEARTTY_WORKSPACE_MAX_BYTES,&out->directory);
            if (status!=CLEARTTY_OK) return status;
        }
        return CLEARTTY_IO_ERROR;
    }
    if (ref->window >= f->windows || ref->tab >= f->tabs || ref->pane >= CLEARTTY_SPLIT_MAX_PANES) return CLEARTTY_INVALID_ARGUMENT;
    bool present = ref->pane == 2u || (ref->tab == 0u && ref->pane == 0u) || (f->ghost && ref->pane == 1u);
    if (!present) {
        if (f->invalid_absent) return cleartty_owned_bytes_copy(selected,vstr_from_cstr("hidden\n"),CLEARTTY_WORKSPACE_MAX_BYTES,&out->transcript);
        if (f->directory_fault == 5u) return cleartty_owned_bytes_copy(selected,vstr_from_cstr("orphan"),CLEARTTY_WORKSPACE_MAX_BYTES,&out->directory);
        return CLEARTTY_OK;
    }
    const char *text = f->empty ? "" : "archive\n";
    if (!f->ignore_allowance && strlen(text) > ref->max_transcript_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    out->present = true; out->rows = 24u; out->cols = 80u;
    cleartty_status status=CLEARTTY_OK;
    tstr directory=NULL;
    if (f->directory_fault == 2u) directory = tstr_dup("");
    else if (f->directory_fault == 3u) {
        directory = tstr_new_len(NULL,CLEARTTY_CONFIG_MAX_PATH_BYTES+1u);
        if (directory != NULL) memset(directory,'a',CLEARTTY_CONFIG_MAX_PATH_BYTES+1u);
    } else if (f->directory_fault == 4u) directory = tstr_dup("\xff");
    else if (f->directory_fault != 1u) directory = tstr_format("pane-{}",ref->pane);
    if (f->directory_fault!=1u) status=directory==NULL ? CLEARTTY_OUT_OF_MEMORY :
        cleartty_owned_bytes_copy(selected,tstr_to_v(directory),CLEARTTY_WORKSPACE_MAX_BYTES,&out->directory);
    tstr_free(directory);
    if (status==CLEARTTY_OK) status=cleartty_owned_bytes_copy(selected,vstr_from_cstr(text),CLEARTTY_WORKSPACE_MAX_BYTES,&out->transcript);
    if (status==CLEARTTY_OK && f->invalid_pane_view) {
        cleartty_owned_bytes_destroy(&out->directory);
        out->directory=(cleartty_owned_bytes){.bytes={.len=1u},.allocator=selected};
    }
    return status;
}
static cleartty_status resolve_path(void *self, stl_allocator allocator,const vstr *path,cleartty_owned_bytes *out) {
    capture_fixture *f = self;
    if (f->wrong_path_allocator) allocator=f->foreign_allocator;
    bool failed = enter(f);
    if (f->drop_source) { cleartty_config_source_destroy(f->source); f->source = NULL; f->drop_source = false; }
    if (failed) {
        if (f->partial_error) {
            cleartty_status status=cleartty_owned_bytes_copy(allocator,vstr_from_cstr("/partial"),CLEARTTY_WORKSPACE_MAX_BYTES,out);
            if (status!=CLEARTTY_OK) return status;
        }
        return CLEARTTY_IO_ERROR;
    }
    if (f->invalid_path_view) {
        *out=(cleartty_owned_bytes){.bytes={.len=1u},.allocator=allocator}; return CLEARTTY_OK;
    }
    tstr resolved=NULL;
    if (f->invalid_path_utf8) resolved=tstr_dup("\xff");
    else if (f->resolve_empty) resolved = tstr_dup("");
    else if (f->resolve_oversized) {
        resolved = tstr_new_len(NULL, CLEARTTY_CONFIG_MAX_PATH_BYTES+1u);
        if (resolved != NULL) memset(resolved, 'P', CLEARTTY_CONFIG_MAX_PATH_BYTES+1u);
    } else resolved = path->len == 0u ? tstr_dup("/cwd") : tstr_format("/cwd/{}", *path);
    cleartty_status status=resolved==NULL ? CLEARTTY_OUT_OF_MEMORY : cleartty_owned_bytes_copy(allocator,tstr_to_v(resolved),CLEARTTY_WORKSPACE_MAX_BYTES,out);
    tstr_free(resolved); return status;
}
CMETA_LOCAL const cleartty_workspace_source_vtable fixture_source_vtable = {
    .implementation = "fixture_source", .capabilities = 0u,
    .describe = capture_describe, .window = window_view, .tab = tab_view, .pane = pane, .resolve_path = resolve_path};

#endif
