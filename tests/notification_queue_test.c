#include "../src/platform/win32/termio_win32.c"
#include <tinytest.h>
#include "allocation_fixture.h"

suite("native notification queue ownership") {
    static gty_termio io;
    static allocation_probe memory;
    static gty_notification value,output,before;
    static size_t base_bytes,base_live;
    before_each() {
        io=(gty_termio){0}; memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        io.allocator=allocation_probe_allocator(&memory);
        InitializeCriticalSection(&io.terminal_lock);
        check_equal(vec_alloc_new_bytes(sizeof(ring_spsc_t),_Alignof(ring_spsc_t),1u,&io.allocator,&io.ring_controls),STL_OK);
        check_equal(vec_alloc_resize(io.ring_controls,1u),STL_OK);
        io.notification_ring=vec_alloc_at(io.ring_controls,0u); check_not_null(io.notification_ring);
        check_equal(gty_termio_notification_initialize(&io),GTY_OK);
        io.damage_event=CreateEventW(NULL,FALSE,FALSE,NULL); check_not_null(io.damage_event);
        check_equal(gty_notification_decode(vstr_from_cstr("9;accepted"),&value),GTY_OK);
        memset(&output,0x2a,sizeof(output)); before=output; base_bytes=memory.used; base_live=memory.live;
    }
    after_each() {
        gty_termio_notification_discard(&io); vec_alloc_destroy(io.ring_controls);
        if (io.damage_event!=NULL) check_true(CloseHandle(io.damage_event)!=0);
        DeleteCriticalSection(&io.terminal_lock);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("copies records without allocating and preserves output when empty") {
        size_t calls=memory.calls;
        check_equal(gty_termio_notification(&io,&output),GTY_TIMEOUT); check_equal(memcmp(&output,&before,sizeof(output)),0);
        check_equal(gty_termio_notification_enqueue(&io,&value),GTY_OK);
        check_equal(memory.used,base_bytes); check_equal(memory.live,base_live);
        value.body[0]='X';
        check_equal(gty_termio_notification(&io,&output),GTY_OK); check_equal(output.body,"accepted");
        check_equal(memory.used,base_bytes); check_equal(memory.live,base_live);
        before=output; check_equal(gty_termio_notification(&io,&output),GTY_TIMEOUT); check_equal(memcmp(&output,&before,sizeof(output)),0);
        check_equal(memory.calls,calls);
    }
    it("admits exactly31 records rejects full without leaking and drains FIFO after normal EOF") {
        for (unsigned i=0u;i<GTY_NOTIFICATION_QUEUE_SLOTS-1u;++i) {
            value.body[0]=(char)('A'+i%26u);
            check_equal(gty_termio_notification_enqueue(&io,&value),GTY_OK);
        }
        check_equal(memory.live,base_live);
        size_t used=memory.used;
        check_equal(gty_termio_notification_enqueue(&io,&value),GTY_CAPACITY_EXCEEDED); check_equal(memory.used,used);
        io.reader_status=GTY_CLOSED;
        for (unsigned i=0u;i<GTY_NOTIFICATION_QUEUE_SLOTS-1u;++i) {
            check_equal(gty_termio_notification(&io,&output),GTY_OK); check_equal(output.body[0],(char)('A'+i%26u));
        }
        check_equal(memory.used,base_bytes); check_equal(gty_termio_notification(&io,&output),GTY_TIMEOUT);
    }
    it("refuses queue storage before publication when the selected allocator fails") {
        gty_termio_notification_discard(&io);
        size_t empty_bytes=memory.used;
        memory.fail_at=memory.calls+1u;
        check_equal(gty_termio_notification_initialize(&io),GTY_OUT_OF_MEMORY);
        check_equal(memory.used,empty_bytes); check_null(io.notification_storage); check_false(io.notification_ready);
    }
    it("preserves output and pending storage on a reader error until exclusive teardown") {
        check_equal(gty_termio_notification_enqueue(&io,&value),GTY_OK); io.reader_status=GTY_IO_ERROR;
        check_equal(gty_termio_notification(&io,&output),GTY_IO_ERROR); check_equal(memcmp(&output,&before,sizeof(output)),0);
        check_equal(memory.live,base_live); /* Teardown releases storage after exclusive producer quiescence. */
    }
    it("reports wake failure after commitment without accepting a second copy or leaking") {
        check_true(CloseHandle(io.damage_event)!=0); io.damage_event=NULL;
        check_equal(gty_termio_notification_enqueue(&io,&value),GTY_DEPENDENCY_ERROR);
        check_equal(memory.live,base_live);
        check_equal(gty_termio_notification(&io,&output),GTY_OK); check_equal(output.body,"accepted");
        check_equal(gty_termio_notification(&io,&output),GTY_TIMEOUT); check_equal(memory.used,base_bytes);
    }
}
