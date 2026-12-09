#ifndef CLEARTTY_TEST_SYNC_OUTPUT_FIXTURE_H
#define CLEARTTY_TEST_SYNC_OUTPUT_FIXTURE_H
#include <cleartty/termio.h>
#include <windows.h>
#include <string.h>

static inline cleartty_status sync_output_launch(cleartty_termio **out) {
    const cleartty_session_options options = {
        .cols = 40u, .rows = 8u, .history_rows = 4u,
        .cell_width = 8u, .cell_height = 16u,
        .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE,
        .colors = cleartty_terminal_colors_defaults(),
        .command_line = vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --synchronized-output"),
        .keyboard_protocol = true
    };
    return cleartty_termio_launch(cleartty_heap_allocator(), &options, out);
}

/* Observe parser progress without consuming the render owner's damage event. */
static cleartty_status sync_output_wait_title(cleartty_termio *io, const char *expected) {
    ULONGLONG until = GetTickCount64()+3000u;
    do {
        char title[CLEARTTY_VT_MAX_TITLE_BYTES+1u]; size_t length; uint64_t generation;
        cleartty_status status = cleartty_termio_copy_title(io,title,sizeof(title),&length,&generation);
        if (status != CLEARTTY_OK) return status;
        if (strcmp(title,expected) == 0) return CLEARTTY_OK;
        Sleep(2u);
    } while (GetTickCount64() < until);
    return CLEARTTY_TIMEOUT;
}
#endif
