#ifndef CLEARTTY_TEST_SYNC_OUTPUT_FIXTURE_H
#define CLEARTTY_TEST_SYNC_OUTPUT_FIXTURE_H
#include <cleartty/termio.h>
#include <windows.h>
#include <string.h>

static inline gty_status sync_output_launch(gty_termio **out) {
    const gty_session_options options = {
        .cols = 40u, .rows = 8u, .history_rows = 4u,
        .cell_width = 8u, .cell_height = 16u,
        .cursor_style = GTY_CURSOR_DEFAULT_STYLE,
        .colors = gty_terminal_colors_defaults(),
        .command_line = vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --synchronized-output"),
        .keyboard_protocol = true
    };
    return gty_termio_launch(gty_heap_allocator(), &options, out);
}

/* Observe parser progress without consuming the render owner's damage event. */
static gty_status sync_output_wait_title(gty_termio *io, const char *expected) {
    ULONGLONG until = GetTickCount64()+3000u;
    do {
        char title[GTY_VT_MAX_TITLE_BYTES+1u]; size_t length; uint64_t generation;
        gty_status status = gty_termio_copy_title(io,title,sizeof(title),&length,&generation);
        if (status != GTY_OK) return status;
        if (strcmp(title,expected) == 0) return GTY_OK;
        Sleep(2u);
    } while (GetTickCount64() < until);
    return GTY_TIMEOUT;
}
#endif
