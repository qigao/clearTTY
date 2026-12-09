#include "render_source_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>

suite("portable render scene") {
    static cleartty_termio left, right;
    static scene_probe probe;
    static cleartty_render_scene scene;
    static cleartty_render_state output;
    static cleartty_render_layout layout;
    static cleartty_render_source_backend backend;
    static allocation_probe allocations;
    before_each() {
        left = (cleartty_termio){0}; right = (cleartty_termio){0}; probe = (scene_probe){0};
        scene = (cleartty_render_scene){0}; output = (cleartty_render_state){0};
        allocations = (allocation_probe){.limit = SIZE_MAX};
        backend = cleartty_render_source_backend_bind(&probe, &scene_io_vtable);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &left.terminal, 2u, 3u), CLEARTTY_OK);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &right.terminal, 2u, 3u), CLEARTTY_OK);
        layout = (cleartty_render_layout){.cols = 7u, .rows = 3u, .count = 2u, .focused = 1u,
            .panes = {{&left, 0u, 0u, 3u, 2u}, {&right, 4u, 1u, 3u, 2u}}};
    }
    after_each() {
        cleartty_render_scene_destroy(&scene);
        cleartty_render_state_destroy(&output);
        cleartty_terminal_destroy(&right.terminal); cleartty_terminal_destroy(&left.terminal);
        check_equal(allocations.used, (size_t)0u); check_equal(allocations.live, (size_t)0u);
    }
    it("freezes one pane independently and folds its remaining synchronization deadline") {
        check_equal(scene_feed(&left,"A"),CLEARTTY_OK); check_equal(scene_feed(&right,"B"),CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(),&scene,backend,&left),CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene,&layout),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&output,3u,7u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_scene_sync(&scene,&output,0u,0u,&copied),CLEARTTY_OK);
        cleartty_render_state_mark_clean(&output);
        check_equal(scene_feed(&left,"\x1b[?2026h\x1b[HX"),CLEARTTY_OK);
        check_equal(scene_feed(&right,"\x1b[HY"),CLEARTTY_OK);
        uint32_t delay;
        check_equal(cleartty_terminal_advance_time(&left.terminal,400u,&delay),CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene,&output,0u,0u,&copied),CLEARTTY_OK);
        check_equal(output.cells[0].codepoint,(uint32_t)'A'); check_equal(output.cells[11].codepoint,(uint32_t)'Y');
        check_equal(copied,(size_t)1u); check_equal(output.frame_delay_ms,600u);
        check_true(cleartty_screen_row_dirty(&left.terminal.screen,0u));
        check_equal(cleartty_terminal_advance_time(&left.terminal,1000u,&delay),CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene,&output,0u,0u,&copied),CLEARTTY_OK);
        check_equal(output.cells[0].codepoint,(uint32_t)'X'); check_equal(output.frame_delay_ms,UINT32_MAX);
    }
    it("composes independent palette and underline colors and uses focused cursor and margins") {
        check_equal(scene_feed(&left,"\x1b[31;41;4;58;5;1mA\x1b]4;1;#ff0000\x07\x1b]11;#112233\x07\x1b]12;#445566\x07"),CLEARTTY_OK);
        check_equal(scene_feed(&right,"\x1b[31;41;4;58;5;1mB\x1b]4;1;#00ff00\x07\x1b]11;#778899\x07\x1b]12;#aabbcc\x07"),CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(),&scene,backend,&left),CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene,&layout),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&output,3u,7u),CLEARTTY_OK);
        size_t copied; cleartty_grapheme_metadata metadata;
        check_equal(cleartty_render_scene_sync(&scene,&output,0u,0u,&copied),CLEARTTY_OK);
        check_equal(output.cells[0].foreground,UINT32_C(0xff0000ff));
        check_equal(output.cells[11].foreground,UINT32_C(0x00ff00ff));
        check_equal(cleartty_grapheme_get_metadata(output.graphemes,&output.cells[0].codepoint,&metadata),CLEARTTY_OK);
        check_equal(metadata.underline_color,UINT32_C(0xff0000ff));
        check_equal(cleartty_grapheme_get_metadata(output.graphemes,&output.cells[11].codepoint,&metadata),CLEARTTY_OK);
        check_equal(metadata.underline_color,UINT32_C(0x00ff00ff));
        check_equal(output.cursor_color,UINT32_C(0xaabbccff));
        check_equal(output.background_color,UINT32_C(0x778899ff));
        check_true(output.cursor_override); check_true(output.background_override);
        layout.focused = 0u;
        check_equal(cleartty_render_scene_set_layout(&scene,&layout),CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene,&output,0u,0u,&copied),CLEARTTY_OK);
        check_equal(output.cursor_color,UINT32_C(0x445566ff));
        check_equal(output.background_color,UINT32_C(0x112233ff));
    }

    it("allocates pane snapshots for the actual count and retires every partial construction") {
        stl_allocator allocator = allocation_probe_allocator(&allocations);
        check_equal(cleartty_render_scene_init(allocator, &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(scene._pane_state_count, (size_t)2u);
        check_equal(scene._pane_state_bytes, 2u*sizeof(cleartty_render_state));
        size_t calls = allocations.calls;
        cleartty_render_scene_destroy(&scene); check_equal(allocations.used, (size_t)0u);
        for (unsigned failure = 0u; failure < 2u; ++failure) {
            for (size_t point = 1u; point <= calls; ++point) {
                allocations = (allocation_probe){.limit = SIZE_MAX, .fail_at = point,
                    .failure = failure == 0u ? STL_OUT_OF_MEMORY : STL_CAPACITY_EXCEEDED};
                check_equal(cleartty_render_scene_init(allocator, &scene, backend, &left), CLEARTTY_OK);
                check_equal(cleartty_render_scene_set_layout(&scene, &layout),
                    failure == 0u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED);
                check_true(scene.failed);
                check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_INVALID_STATE);
                cleartty_render_scene_destroy(&scene);
                check_equal(allocations.used, (size_t)0u); check_equal(allocations.live, (size_t)0u);
            }
        }
    }

    it("requires every source method before binding or consuming damage") {
        for (unsigned missing = 0u; missing < 8u; ++missing) {
            cleartty_render_source_backend_vtable table = scene_io_vtable;
            cleartty_render_source_backend invalid = cleartty_render_source_backend_bind(&probe, &table);
            switch (missing) {
            case 0u: invalid.self = NULL; break;
            case 1u: invalid.vtable = NULL; break;
            case 2u: table.dimensions = NULL; break;
            case 3u: table.resize = NULL; break;
            case 4u: table.cell_metrics = NULL; break;
            case 5u: table.sync = NULL; break;
            case 6u: table.end_synchronized_output = NULL; break;
            default: table.rebase_colors = NULL; break;
            }
            check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, invalid, &left), CLEARTTY_INVALID_ARGUMENT);
            check_null(scene.source);
        }
        check_equal(probe.calls, (size_t)0u);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &right), CLEARTTY_INVALID_STATE);
        check_true(scene.source == &left);
        check_equal(probe.calls, (size_t)0u);
    }
    it("rejects invalid layout and single-source sizes before dependency mutation") {
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        for (unsigned invalid = 0u; invalid < 8u; ++invalid) {
            cleartty_render_layout next = layout;
            switch (invalid) {
            case 0u: next.count = 0u; break;
            case 1u: next.count = CLEARTTY_RENDER_MAX_PANES + 1u; break;
            case 2u: next.focused = 2u; break;
            case 3u: next.panes[1].termio = &left; break;
            case 4u: next.panes[1].col = 2u; break;
            case 5u: next.panes[1].rows = UINT32_MAX; break;
            case 6u: next.cols = UINT32_MAX; break;
            default: next.cols = 4096u; next.rows = 4096u; break;
            }
            check_equal(cleartty_render_scene_set_layout(&scene, &next), CLEARTTY_INVALID_ARGUMENT);
            check_false(scene.failed);
            check_true(scene.source == &left);
        }
        check_equal(cleartty_render_scene_select(&scene, &right, 0u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_scene_select(&scene, &right, 4097u, 2u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_scene_resize(&scene, 3u, 4097u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(probe.calls, (size_t)0u);
    }
    it("preserves equal-size sources and distinguishes explicit resize from selection") {
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_select(&scene, &right, 3u, 2u), CLEARTTY_OK);
        check_equal(right.resizes, (size_t)0u);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(left.resizes + right.resizes, (size_t)0u);
        check_equal(cleartty_render_scene_resize(&scene, 3u, 2u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_scene_select(&scene, &right, 3u, 2u), CLEARTTY_OK);
        check_equal(scene.layout.count, 0u);
        check_null(scene.pane_states);
        check_equal(cleartty_render_scene_resize(&scene, 3u, 2u), CLEARTTY_OK);
        check_equal(right.resizes, (size_t)1u);
        check_equal(cleartty_render_scene_select(&scene, &left, 4u, 3u), CLEARTTY_OK);
        check_equal(left.resizes, (size_t)1u);
        check_equal(left.terminal.screen.cols, 4u);
        check_equal(left.terminal.screen.rows, 3u);
    }
    it("snapshots clean sources into gutters and rebuilds only changed pane rows") {
        size_t copied;
        check_equal(scene_feed(&left, "L"), CLEARTTY_OK);
        check_equal(scene_feed(&right, "R"), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 2u, 3u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&output, &left.terminal.screen, &copied), CLEARTTY_OK);
        cleartty_render_state_destroy(&output);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 3u, 7u), CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)4u);
        check_equal(output.dirty, CLEARTTY_DIRTY_FULL);
        check_equal(cleartty_render_state_cell(&output, 0u, 0u)->codepoint, (uint32_t)'L');
        check_equal(cleartty_render_state_cell(&output, 1u, 4u)->codepoint, (uint32_t)'R');
        check_equal(cleartty_render_state_cell(&output, 1u, 3u)->codepoint, (uint32_t)' ');
        check_equal(cleartty_render_state_cell(&output, 2u, 0u)->background, UINT32_C(0x404040ff));
        cleartty_render_state_mark_clean(&output);
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);
        check_equal(output.dirty, CLEARTTY_DIRTY_NONE);
        check_equal(scene_feed(&left, "\x1b[2;2HX"), CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)1u);
        check_false(cleartty_render_state_row_dirty(&output, 0u));
        check_true(cleartty_render_state_row_dirty(&output, 1u));
        check_false(cleartty_render_state_row_dirty(&output, 2u));
        check_equal(cleartty_render_state_cell(&output, 1u, 1u)->codepoint, (uint32_t)'X');
    }
    it("imports independent grapheme namespaces and focused cursor metadata") {
        size_t copied;
        cleartty_grapheme_view text;
        check_equal(scene_feed(&left, "a\xcc\x81"), CLEARTTY_OK);
        check_equal(scene_feed(&right, "b\xcc\x88\x1b[6 q"), CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 3u, 7u), CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene, &output, 8u, 16u, &copied), CLEARTTY_OK);
        check_equal(cleartty_grapheme_decode(output.graphemes, &output.cells[0].codepoint, &text), CLEARTTY_OK);
        check_equal(text.length, (size_t)2u); check_equal(text.scalars[0], (uint32_t)'a');
        check_equal(text.scalars[1], UINT32_C(0x301));
        check_equal(cleartty_grapheme_decode(output.graphemes, &output.cells[11].codepoint, &text), CLEARTTY_OK);
        check_equal(text.length, (size_t)2u); check_equal(text.scalars[0], (uint32_t)'b');
        check_equal(text.scalars[1], UINT32_C(0x308));
        check_equal(output.cursor_row, 1u); check_equal(output.cursor_col, 5u);
        check_equal(output.cursor_visible, right.terminal.screen.cursor_visible);
        check_equal(output.cursor_style, right.terminal.screen.cursor_style);
        check_equal(output.source_generation, right.terminal.screen.generation);
        check_equal(left.width, 8u); check_equal(right.height, 16u);
    }
    it("retains translated immutable images and the earliest animation deadline") {
        size_t copied; uint32_t delay, width, height;
        left.terminal.screen.cell_width = right.terminal.screen.cell_width = 8u;
        left.terminal.screen.cell_height = right.terminal.screen.cell_height = 16u;
        check_equal(cleartty_terminal_advance_time(&left.terminal, 100u, &delay), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&right.terminal, 100u, &delay), CLEARTTY_OK);
        const char *animation = "\x1b_Ga=T,i=1,C=1,q=2,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=a,i=1,r=1,z=10,s=3,v=3,q=2\x1b\\";
        check_equal(scene_feed(&left, animation), CLEARTTY_OK);
        check_equal(scene_feed(&right, animation), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&right.terminal, 103u, &delay), CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 3u, 7u), CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_OK);
        check_equal(output.images.count, (size_t)2u);
        check_equal(output.frame_delay_ms, 7u);
        const cleartty_image_draw *local = &scene.pane_states[1].images.draws[0];
        const cleartty_image_draw *draw = &output.images.draws[1];
        check_true(draw->pixels == local->pixels);
        check_equal(draw->x, local->x + 4.0f); check_equal(draw->y, local->y + 1.0f);
        check_equal(draw->clip_x, local->clip_x + 4.0f); check_equal(draw->clip_y, local->clip_y + 1.0f);
        check_equal(draw->clip_width, local->clip_width); check_equal(draw->clip_height, local->clip_height);
        cleartty_render_scene_destroy(&scene);
        cleartty_terminal_destroy(&left.terminal); cleartty_terminal_destroy(&right.terminal);
        const uint8_t *pixels = cleartty_image_pixels_data(draw->pixels, &width, &height);
        check_not_null(pixels); check_equal(width, 1u); check_equal(height, 1u);
        check_equal(pixels[0], (uint8_t)255u);
    }
    it("disposes partial pane preparation and forbids reuse after callback failure") {
        size_t copied = 99u;
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        right.dimensions_error = CLEARTTY_IO_ERROR;
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_IO_ERROR);
        check_true(scene.failed); check_not_null(scene.pane_states[0].cells);
        check_null(scene.pane_states[1].cells);
        const size_t calls = probe.calls;
        check_equal(cleartty_render_scene_select(&scene, &left, 3u, 2u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_scene_resize(&scene, 3u, 2u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_INVALID_STATE);
        check_equal(copied, (size_t)99u); check_equal(probe.calls, calls);
        cleartty_render_scene_destroy(&scene);
        check_null(scene.source); check_null(scene.pane_states);
        check_not_null(left.terminal.screen.cells);
    }
    it("fences failed single-source resize without retrying it") {
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        left.resize_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_scene_resize(&scene, 4u, 3u), CLEARTTY_DEPENDENCY_ERROR);
        check_true(scene.failed);
        check_equal(cleartty_render_scene_resize(&scene, 4u, 3u), CLEARTTY_INVALID_STATE);
        check_equal(left.resizes, (size_t)1u);
    }
    it("rejects malformed output and metrics before consuming source damage") {
        size_t copied = 99u;
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 2u, 3u), CLEARTTY_OK);
        const size_t calls = probe.calls;
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_INVALID_ARGUMENT);
        cleartty_render_state_destroy(&output);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 3u, 7u), CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene, &output, 8u, 0u, &copied), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_scene_sync(&scene, &output, 4097u, 16u, &copied), CLEARTTY_INVALID_ARGUMENT);
        check_equal(probe.calls, calls); check_equal(copied, (size_t)99u);
        check_false(scene.failed); check_false(output.has_snapshot);
    }
    it("preserves copied-row output when a single-source provider writes then fails") {
        size_t copied = 99u;
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 2u, 3u), CLEARTTY_OK);
        left.sync_error = CLEARTTY_INVALID_DATA;
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_INVALID_DATA);
        check_equal(copied, (size_t)99u); check_true(scene.failed);
        check_equal(left.metrics, (size_t)0u); check_equal(left.syncs, (size_t)1u);
        check_equal(cleartty_render_scene_sync(&scene, &output, 0u, 0u, &copied), CLEARTTY_INVALID_STATE);
        check_equal(left.syncs, (size_t)1u);
    }
    it("stops a composite sync at its first failing source and discards partial output") {
        size_t copied = 99u;
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &output, 3u, 7u), CLEARTTY_OK);
        right.metrics_error = CLEARTTY_IO_ERROR;
        check_equal(cleartty_render_scene_sync(&scene, &output, 8u, 16u, &copied), CLEARTTY_IO_ERROR);
        check_equal(left.syncs, (size_t)1u); check_equal(right.syncs, (size_t)0u);
        check_equal(copied, (size_t)99u); check_true(scene.failed);
        const size_t calls = probe.calls;
        check_equal(cleartty_render_scene_sync(&scene, &output, 8u, 16u, &copied), CLEARTTY_INVALID_STATE);
        check_equal(probe.calls, calls);
    }
    it("reapplies its own layout value without losing borrowed source identities") {
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, backend, &left), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        check_equal(cleartty_render_scene_set_layout(&scene, &scene.layout), CLEARTTY_OK);
        check_equal(scene.layout.count, 2u); check_true(scene.source == &right);
        check_true(scene.layout.panes[0].termio == &left);
        check_equal(left.resizes + right.resizes, (size_t)0u);
    }
}
