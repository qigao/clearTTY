#include "../src/platform/win32/termio_win32.c"
#include <tinytest.h>
#include "allocation_fixture.h"

suite("native notification queue ownership") {
    static cleartty_termio io;
    static allocation_probe memory;
    static cleartty_notification value,output,before;
    static size_t base_bytes,base_live;
    before_each() {
        io=(cleartty_termio){0}; memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        io.allocator=allocation_probe_allocator(&memory);
        check_equal(mtx_init(&io.terminal_lock, mtx_recursive), thrd_success);
        check_equal(notification_owner_init(&io.notices,io.allocator),CLEARTTY_OK);
        io.damage_event=CreateEventW(NULL,FALSE,FALSE,NULL); check_not_null(io.damage_event);
        check_equal(cleartty_notification_decode(vstr_from_cstr("9;accepted"),&value),CLEARTTY_OK);
        memset(&output,0x2a,sizeof(output)); before=output; base_bytes=memory.used; base_live=memory.live;
    }
    after_each() {
        notification_owner_discard(&io.notices,io.allocator);
        if (io.damage_event!=NULL) check_true(CloseHandle(io.damage_event)!=0);
        mtx_destroy(&io.terminal_lock);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("copies records without allocating and preserves output when empty") {
        size_t calls=memory.calls;
        check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_TIMEOUT); check_equal(memcmp(&output,&before,sizeof(output)),0);
        check_equal(termio_notification_enqueue(&io,&value),CLEARTTY_OK);
        check_equal(memory.used,base_bytes); check_equal(memory.live,base_live);
        value.body[0]='X';
        check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_OK); check_equal(output.body,"accepted");
        check_equal(memory.used,base_bytes); check_equal(memory.live,base_live);
        before=output; check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_TIMEOUT); check_equal(memcmp(&output,&before,sizeof(output)),0);
        check_equal(memory.calls,calls);
    }
    it("admits exactly31 records rejects full without leaking and drains FIFO after normal EOF") {
        for (unsigned i=0u;i<CLEARTTY_NOTIFICATION_QUEUE_SLOTS-1u;++i) {
            value.body[0]=(char)('A'+i%26u);
            check_equal(termio_notification_enqueue(&io,&value),CLEARTTY_OK);
        }
        check_equal(memory.live,base_live);
        size_t used=memory.used;
        check_equal(termio_notification_enqueue(&io,&value),CLEARTTY_CAPACITY_EXCEEDED); check_equal(memory.used,used);
        io.reader_status=CLEARTTY_CLOSED;
        for (unsigned i=0u;i<CLEARTTY_NOTIFICATION_QUEUE_SLOTS-1u;++i) {
            check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_OK); check_equal(output.body[0],(char)('A'+i%26u));
        }
        check_equal(memory.used,base_bytes); check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_TIMEOUT);
    }
    it("refuses queue storage before publication when the selected allocator fails") {
        notification_owner_discard(&io.notices,io.allocator);
        size_t empty_bytes=memory.used;
        memory.fail_at=memory.calls+1u;
        check_equal(notification_owner_init(&io.notices,io.allocator),CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.used,empty_bytes); check_null(io.notices.records); check_equal(io.notices.count,(size_t)0u);
    }
    it("preserves output and pending storage on a reader error until exclusive teardown") {
        check_equal(termio_notification_enqueue(&io,&value),CLEARTTY_OK); io.reader_status=CLEARTTY_IO_ERROR;
        check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_IO_ERROR); check_equal(memcmp(&output,&before,sizeof(output)),0);
        check_equal(memory.live,base_live); /* Teardown releases storage after exclusive producer quiescence. */
    }
    it("reports wake failure after commitment without accepting a second copy or leaking") {
        check_true(CloseHandle(io.damage_event)!=0); io.damage_event=NULL;
        check_equal(termio_notification_enqueue(&io,&value),CLEARTTY_DEPENDENCY_ERROR);
        check_equal(memory.live,base_live);
        check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_OK); check_equal(output.body,"accepted");
        check_equal(cleartty_termio_notification(&io,&output),CLEARTTY_TIMEOUT); check_equal(memory.used,base_bytes);
    }
}
