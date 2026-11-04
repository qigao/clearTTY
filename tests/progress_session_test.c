#include "sync_output_fixture.h"
#include <tinytest.h>
suite("real ConPTY progress metadata") {
    static gty_termio *io;
    after_each() { gty_termio_destroy(io); io=NULL; }
    it("retains all five progress states through real child output and normal EOF") {
        gty_session_options options={.cols=40u,.rows=8u,.history_rows=4u,.cell_width=8u,.cell_height=16u,
            .cursor_style=GTY_CURSOR_DEFAULT_STYLE,.colors=gty_terminal_colors_defaults(),
            .command_line=vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --progress-session")};
        check_equal(gty_termio_launch(gty_heap_allocator(),&options,&io),GTY_OK);
        const char *titles[]={"progress-normal","progress-error","progress-indeterminate","progress-paused","progress-hidden"};
        const unsigned states[]={1u,2u,3u,4u,0u},values[]={37u,63u,0u,88u,0u};
        for (size_t i=0u;i<5u;++i) {
            check_equal(sync_output_wait_title(io,titles[i]),GTY_OK);
            gty_progress value;
            check_equal(gty_termio_progress(io,&value),GTY_OK);
            check_equal((unsigned)value.state,states[i]); check_equal(value.percent,values[i]);
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)(i==4u?"q":"n"),1u),GTY_OK);
        }
        uint32_t code; gty_status status; ULONGLONG until=GetTickCount64()+3000u;
        do { status=gty_termio_poll_exit(io,&code); if (status==GTY_TIMEOUT) Sleep(10u); } while (status==GTY_TIMEOUT && GetTickCount64()<until);
        check_equal(status,GTY_OK); check_equal(code,0u);
        gty_progress value;
        check_equal(gty_termio_progress(io,&value),GTY_OK); check_equal(value.state,GTY_PROGRESS_HIDDEN);
    }
}
