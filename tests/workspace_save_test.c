#include <cleartty/workspace_save.h>
#include <tinytest.h>
#include "workspace_data_fixture.h"
#include "workspace_source_fixture.h"
#include "allocation_fixture.h"

typedef struct save_fixture {
    capture_fixture *source;
    allocation_probe *allocations;
    size_t prepare_calls,path_bytes;
    cleartty_owned_bytes *output;
    tstr metadata, staged, prepared_path, published, previous;
    unsigned prepares, commits, releases, validations, events[3], event_count;
    bool active, destroy_source, publish_on_error;
    cleartty_status prepare_status, commit_status;
    fs_replace_state_t acknowledgement;
} save_fixture;

static cleartty_status save_prepare(void *self, const cleartty_workspace_write *request) {
    save_fixture *f = self;
    f->path_bytes=request->path.len+1u;
    if (f->allocations != NULL) {
        f->prepare_calls = f->allocations->calls;
        check_equal(f->allocations->used, f->path_bytes+request->contents.len+1u);
    }
    check_null(f->output->bytes.data); check_false(f->active);
    check_equal(f->event_count, 0u); f->events[f->event_count++] = 1u; ++f->prepares;
    check_equal(request->max_bytes, (size_t)CLEARTTY_WORKSPACE_MAX_BYTES);
    check_not_null(request->validate_previous);
    f->metadata = tstr_dup("partial transaction metadata"); check_not_null(f->metadata);
    if (f->previous != NULL) {
        ++f->validations;
        cleartty_status status = request->validate_previous(request->validation_context, tstr_to_v(f->previous));
        if (status != CLEARTTY_OK) return status;
    }
    if (f->prepare_status != CLEARTTY_OK) return f->prepare_status;
    f->staged = tstr_from_v(request->contents); f->prepared_path = tstr_from_v(request->path);
    check_not_null(f->staged); check_not_null(f->prepared_path);
    if (f->destroy_source) {
        cleartty_config_source_destroy(f->source->source); f->source->source = NULL;
        memset(f->source->scratch, '!', sizeof(f->source->scratch));
    }
    f->active = true;
    return CLEARTTY_OK;
}
static cleartty_status save_commit(void *self, fs_replace_state_t *out_state) {
    save_fixture *f = self;
    check_null(f->output->bytes.data); check_true(f->active);
    if (f->allocations != NULL) check_equal(f->allocations->used, f->path_bytes);
    check_equal(f->event_count, 1u); f->events[f->event_count++] = 2u; ++f->commits;
    f->active = false; *out_state = f->acknowledgement;
    if (f->commit_status == CLEARTTY_OK || f->publish_on_error) {
        tstr_free(f->published); f->published = f->staged; f->staged = NULL;
    }
    return f->commit_status;
}
static void save_release(void *self) {
    save_fixture *f = self;
    check_null(f->output->bytes.data); check_false(f->active);
    check_less(f->event_count, 3u); f->events[f->event_count++] = 3u; ++f->releases;
    tstr_free(f->staged); f->staged = NULL; tstr_free(f->metadata); f->metadata = NULL;
    tstr_free(f->prepared_path); f->prepared_path = NULL;
}
CMETA_IMPLEMENTS(cleartty_workspace_writer, save_writer, 0u,
    .prepare = save_prepare, .commit = save_commit, .release = save_release);

static void save_reset(save_fixture *f, capture_fixture *source, cleartty_owned_bytes *output) {
    check_false(f->active); check_null(f->metadata); check_null(f->staged); check_null(f->prepared_path);
    tstr_free(f->published); tstr_free(f->previous); cleartty_owned_bytes_destroy(output);
    *f = (save_fixture){.source = source, .output = output, .acknowledgement = SALTS_FS_REPLACE_PUBLISHED_DURABLE};
    source->calls = source->pane_calls = 0u;
}

suite("portable workspace Save controller") {
    static capture_fixture source;
    static save_fixture f;
    static cleartty_workspace_source provider;
    static cleartty_workspace_writer writer;
    static cleartty_owned_bytes output;
    static tstr path;
    static cleartty_workspace *decoded;
    static allocation_probe probe,foreign;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        foreign = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        source = (capture_fixture){.windows = 1u, .tabs = 1u, .expire = true};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 17, capture_read, &source,
            &source.config, &source.source, &source.diagnostic), CLEARTTY_OK);
        const cleartty_keybind key = {'C', CLEARTTY_MOD_CONTROL, CLEARTTY_ACTION_COPY};
        check_equal(cleartty_keybind_table_init(&source.keys, &key, 1u), CLEARTTY_OK);
        save_reset(&f, &source, &output);
        provider = cleartty_workspace_source_bind(&source, &fixture_source_vtable);
        writer = save_writer_as_cleartty_workspace_writer(&f);
    }
    after_each() {
        check_false(f.active); check_null(f.metadata); check_null(f.staged); check_null(f.prepared_path);
        tstr_free(f.published); tstr_free(f.previous); f = (save_fixture){0};
        cleartty_owned_bytes_destroy(&output); tstr_free(path); path = NULL;
        cleartty_workspace_destroy(decoded); decoded = NULL;
        cleartty_config_source_destroy(source.source); cleartty_config_diagnostic_destroy(&source.diagnostic);
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        check_equal(foreign.used, (size_t)0u); check_equal(foreign.live, (size_t)0u);
    }
    it("rejects absent allocator before resolving the destination or calling the writer") {
        stl_allocator absent = {0};
        check_equal(cleartty_workspace_save(absent, provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_ARGUMENT);
        check_equal(source.calls, 0u); check_equal(f.prepares, 0u); check_null(output.bytes.data);
    }
    for (unsigned bad=0u;bad<3u;++bad) {
    it("rejects foreign malformed or invalidly encoded resolved destinations before capture or writer preparation bad=%u",bad) {
        source.wrong_path_allocator=bad==0u; source.invalid_path_view=bad==1u;
        source.invalid_path_utf8=bad==2u;
        source.foreign_allocator=allocation_probe_allocator(&foreign);
        check_equal(cleartty_workspace_save(allocation_probe_allocator(&probe),provider,writer,vstr_from_cstr("workspace.ctty"),16u,&output),CLEARTTY_INVALID_DATA);
        check_null(output.bytes.data); check_equal(source.calls,1u); check_equal(source.pane_calls,0u);
        check_equal(f.prepares,0u); check_equal(f.commits,0u); check_equal(f.releases,0u);
        check_equal(probe.used,(size_t)0u); check_equal(foreign.used,(size_t)0u);
    }
    }
    it("uses the selected allocator for capture encode and previous-file validation and never commits rejected data") {
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_OK);
        path = tstr_from_v(tstr_to_v(f.published)); check_not_null(path);
        save_reset(&f, &source, &output);
        f.previous = tstr_from_v(tstr_to_v(path)); check_not_null(f.previous); f.allocations = &probe;
        stl_allocator selected = allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_save(selected, provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_OK);
        size_t count = probe.calls, before_prepare = f.prepare_calls;
        check_greater(before_prepare, (size_t)0u); check_greater(count, before_prepare);
        check_equal(f.validations, 1u); check_equal(probe.used, output.bytes.len+1u);
        const stl_status failures[] = {STL_OUT_OF_MEMORY, STL_CAPACITY_EXCEEDED};
        const cleartty_status results[] = {CLEARTTY_OUT_OF_MEMORY, CLEARTTY_CAPACITY_EXCEEDED};
        for (unsigned k = 0u; k < 2u; ++k) for (size_t i = 1u; i <= count; ++i) {
            save_reset(&f, &source, &output);
            f.previous = tstr_from_v(tstr_to_v(path)); check_not_null(f.previous); f.allocations = &probe;
            probe = (allocation_probe){.limit = SIZE_MAX, .failure = failures[k], .fail_at = i};
            check_equal(cleartty_workspace_save(selected, provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), results[k]);
            check_equal(probe.calls, i); check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
            check_null(output.bytes.data); check_null(f.published); check_equal(f.commits, 0u);
            unsigned attempted = i > before_prepare ? 1u : 0u;
            check_equal(f.prepares, attempted); check_equal(f.releases, attempted);
            check_true(vstr_eq(tstr_to_v(f.previous), tstr_to_v(path)) != 0);
        }
    }
    it("resolves first and transfers a durable saved path only after writer release") {
        f.destroy_source = true;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_OK);
        check_equal(output.bytes.data, "/cwd/workspace.ctty");
        check_equal(source.pane_calls, (unsigned)CLEARTTY_SPLIT_MAX_PANES); check_null(source.source);
        check_equal(f.prepares, 1u); check_equal(f.commits, 1u); check_equal(f.releases, 1u);
        check_equal(f.events[0], 1u); check_equal(f.events[1], 2u); check_equal(f.events[2], 3u);
        check_equal(cleartty_workspace_decode(cleartty_heap_allocator(), tstr_to_v(f.published), &decoded), CLEARTTY_OK);
        check_equal(decoded->windows[0].tabs[0].name.bytes.data, "name");
        check_equal(decoded->windows[0].tabs[0].directory.bytes.data, "/cwd/.");
        check_equal(decoded->windows[0].tabs[0].panes[2].transcript.bytes.data, "archive\n");
    }
    it("stops before writer preparation at every source failure and releases partial capture owners") {
        source.partial_error = true;
        for (unsigned i = 1u; i <= 10u; ++i) {
            source.calls = source.pane_calls = 0u; source.fail_at = i;
            check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_IO_ERROR);
            check_equal(source.calls, i); check_null(output.bytes.data);
            check_equal(f.prepares, 0u); check_equal(f.commits, 0u); check_equal(f.releases, 0u);
        }
    }
    it("checks transcript allowance before touching the writer without changing its archive byte bound") {
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 15u, &output), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(output.bytes.data); check_equal(f.prepares, 0u);
        source.empty = true; source.calls = 0u;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 0u, &output), CLEARTTY_OK);
        check_equal(f.prepares, 1u); check_equal(f.commits, 1u); check_equal(f.releases, 1u);
    }
    it("rejects a malformed complete capture before publishing or preparing a destination") {
        source.invalid_absent = true;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_DATA);
        check_null(output.bytes.data); check_equal(f.prepares, 0u); check_equal(f.releases, 0u);
    }
    it("validates existing checkpoint bytes through the controller policy before accepting overwrite") {
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_OK);
        tstr previous = f.published; f.published = NULL;
        save_reset(&f, &source, &output); f.previous = previous;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("second.ctty"), 16u, &output), CLEARTTY_OK);
        check_equal(f.validations, 1u); check_equal(output.bytes.data, "/cwd/second.ctty");
        save_reset(&f, &source, &output); f.previous = tstr_dup("unrelated data"); check_not_null(f.previous);
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_DATA);
        check_null(output.bytes.data); check_equal(f.previous, "unrelated data");
        check_equal(f.prepares, 1u); check_equal(f.commits, 0u); check_equal(f.releases, 1u);
        check_equal(f.events[0], 1u); check_equal(f.events[1], 3u);
    }
    it("releases inactive partial metadata after preparation errors and never attempts commit") {
        const cleartty_status failures[] = {CLEARTTY_IO_ERROR, CLEARTTY_OUT_OF_MEMORY, CLEARTTY_CAPACITY_EXCEEDED};
        for (unsigned i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
            save_reset(&f, &source, &output); f.prepare_status = failures[i];
            check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), failures[i]);
            check_null(output.bytes.data); check_equal(f.prepares, 1u); check_equal(f.commits, 0u); check_equal(f.releases, 1u);
            check_null(f.metadata);
        }
    }
    it("preserves commit errors and saved-path ownership even when the transaction outcome is unknown") {
        const cleartty_status failures[] = {CLEARTTY_IO_ERROR, CLEARTTY_TIMEOUT, CLEARTTY_INVALID_STATE};
        for (unsigned i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
            save_reset(&f, &source, &output); f.commit_status = failures[i];
            f.acknowledgement = SALTS_FS_REPLACE_DURABILITY_UNKNOWN; f.publish_on_error = true;
            check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), failures[i]);
            check_null(output.bytes.data); check_equal(f.prepares, 1u); check_equal(f.commits, 1u); check_equal(f.releases, 1u);
            check_not_null(f.published); /* Unknown does not authorize rollback or retry. */
        }
    }
    it("fails inconsistent successful commit acknowledgements after exactly one release") {
        const fs_replace_state_t bad[] = {SALTS_FS_REPLACE_NOT_PUBLISHED, SALTS_FS_REPLACE_DURABILITY_UNKNOWN};
        for (unsigned i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            save_reset(&f, &source, &output); f.acknowledgement = bad[i];
            check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_DATA);
            check_null(output.bytes.data); check_equal(f.prepares, 1u); check_equal(f.commits, 1u); check_equal(f.releases, 1u);
        }
    }
    it("admits all methods inputs and empty output before any resolver or writer callback") {
        cleartty_workspace_writer_vtable incomplete = save_writer_vtable; incomplete.release = NULL;
        cleartty_workspace_writer missing = cleartty_workspace_writer_bind(&f, &incomplete);
        cleartty_workspace_source empty_source = {0};
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, missing, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), empty_source, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr(""), 16u, &output), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), CLEARTTY_WORKSPACE_MAX_BYTES+1u, &output), CLEARTTY_INVALID_ARGUMENT);
        const char nul_path[] = {'x', 0, 'y'};
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_buf(nul_path, sizeof(nul_path)), 16u, &output), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("\xff"), 16u, &output), CLEARTTY_INVALID_DATA);
        path = tstr_new_len(NULL, CLEARTTY_CONFIG_MAX_PATH_BYTES+1u); check_not_null(path);
        memset(path, 'P', tstr_len(path));
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, tstr_to_v(path), 16u, &output), CLEARTTY_CAPACITY_EXCEEDED);
        output = workspace_test_take(tstr_dup("previous.ctty")); check_not_null(output.bytes.data); const char *original = output.bytes.data;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_STATE);
        check_true(output.bytes.data == original); check_equal(output.bytes.data, "previous.ctty");
        check_equal(source.calls, 0u); check_equal(f.prepares, 0u); check_equal(f.releases, 0u);
    }
    it("rejects empty and oversized resolved destinations before capture or writer preparation") {
        source.resolve_empty = true;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_INVALID_DATA);
        check_equal(source.calls, 1u); check_null(output.bytes.data); check_equal(f.prepares, 0u);
        source.calls = 0u; source.resolve_empty = false; source.resolve_oversized = true;
        check_equal(cleartty_workspace_save(cleartty_heap_allocator(), provider, writer, vstr_from_cstr("workspace.ctty"), 16u, &output), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(source.calls, 1u); check_null(output.bytes.data); check_equal(f.prepares, 0u); check_equal(f.releases, 0u);
    }
}
