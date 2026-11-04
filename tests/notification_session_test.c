#include "sync_output_fixture.h"
#include <tinytest.h>
suite("real ConPTY notification admission and FIFO") {
    static gty_termio *io;
    after_each() { gty_termio_destroy(io); io=NULL; }
    for (unsigned enabled=0u;enabled<2u;++enabled) {
    it("binds policy before reader startup and delivers only explicitly enabled events enabled=%u",enabled) {
        gty_session_options options={.cols=40u,.rows=8u,.history_rows=4u,.cell_width=8u,.cell_height=16u,
            .cursor_style=GTY_CURSOR_DEFAULT_STYLE,.colors=gty_terminal_colors_defaults(),
            .command_line=vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --notification-session")};
        if (enabled!=0u) options.notifications=(gty_notification_policy){.desktop=true,.command_finished=GTY_NOTIFICATION_ALWAYS};
        check_equal(gty_termio_launch(gty_heap_allocator(),&options,&io),GTY_OK);
        const char *titles[]={"notification-first","notification-second","notification-command"};
        for (size_t i=0u;i<3u;++i) {
            check_equal(sync_output_wait_title(io,titles[i]),GTY_OK);
            gty_notification value;
            check_equal(gty_termio_notification(io,&value),enabled!=0u?GTY_OK:GTY_TIMEOUT);
            if (enabled!=0u) {
                if (i==0u) check_equal(value.body,"first");
                else if (i==1u) { check_equal(value.title,"\xe4\xb8\xad\xf0\x9f\x98\x80"); check_equal(value.body,"second;body"); }
                else { check_equal(value.kind,GTY_NOTIFICATION_COMMAND); check_true(value.exit_known); check_equal(value.exit_status,INT64_C(-7)); }
            }
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)(i==2u?"q":"n"),1u),GTY_OK);
        }
    }
    }
}
