/* Observe frozen aligned storage in the actual private native implementation,
 * following the render-thread/native app fixtures; no copied startup algorithm. */
#include <cleartty/pty.h>
static cleartty_status resize_observe_native(cleartty_pty *pty, uint16_t cols, uint16_t rows);
/* Only the native-call boundary is interposed. The wrapper below delegates to
 * real ConPTY and lets its real reader finish a resize-triggered repaint before
 * returning, making parser publication order deterministic without a product
 * hook or a replacement parser/resize implementation. */
#define cleartty_pty_resize resize_observe_native
#include "../src/platform/win32/termio_win32.c"
#undef cleartty_pty_resize
#include <cleartty/input.h>
#include <cleartty/hyperlink.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <windows.h>
#include "termio_output_fixture.h"
#include "osc52_termio_cases.h"
#include "sync_output_termio_cases.h"
#include "semantic_termio_cases.h"
#include "browse_termio_cases.h"
#include "keyboard_termio_cases.h"
#include "regex_termio_cases.h"

typedef struct resize_native_observation {
    cleartty_termio *io;
    unsigned calls;
    bool published_before_native, parsed_before_return;
    cleartty_status failure, preceding_failure;
    uint32_t marker_row, marker_col;
    const char *marker;
} resize_native_observation;
static resize_native_observation resize_observation;

static cleartty_status resize_observe_native(cleartty_pty *pty, uint16_t cols, uint16_t rows) {
    ++resize_observation.calls;
    cleartty_termio *io = resize_observation.io;
    if (io == NULL) return cleartty_pty_resize(pty,cols,rows);
    EnterCriticalSection(&io->terminal_lock);
    resize_observation.published_before_native = io->terminal.screen.rows == rows &&
        io->terminal.screen.cols == cols;
    if (resize_observation.preceding_failure != CLEARTTY_OK)
        io->reader_status = resize_observation.preceding_failure;
    LeaveCriticalSection(&io->terminal_lock);
    if (resize_observation.failure != CLEARTTY_OK) return resize_observation.failure;
    cleartty_status status = cleartty_pty_resize(pty,cols,rows);
    if (status != CLEARTTY_OK || resize_observation.marker == NULL) return status;
    ULONGLONG deadline = GetTickCount64()+3000u;
    size_t length = strlen(resize_observation.marker);
    do {
        bool matched = true;
        EnterCriticalSection(&io->terminal_lock);
        const cleartty_screen *screen = &io->terminal.screen;
        if (resize_observation.marker_row >= screen->rows ||
            resize_observation.marker_col >= screen->cols ||
            length > screen->cols-resize_observation.marker_col) matched = false;
        for (size_t i = 0u; matched && i < length; ++i) {
            const cleartty_cell *cell = &screen->cells[(size_t)resize_observation.marker_row*screen->cols+
                resize_observation.marker_col+i];
            if (cell->codepoint != (uint32_t)(unsigned char)resize_observation.marker[i]) matched = false;
        }
        LeaveCriticalSection(&io->terminal_lock);
        if (matched) { resize_observation.parsed_before_return = true; return CLEARTTY_OK; }
        Sleep(1u);
    } while (GetTickCount64() < deadline);
    return CLEARTTY_TIMEOUT;
}

suite("unchanged native terminal dimensions") {
    static cleartty_termio io;
    static allocation_probe memory;
    static bool lock_live, terminal_live;
    before_each() {
        io = (cleartty_termio){0}; resize_observation = (resize_native_observation){0};
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        io.allocator = allocation_probe_allocator(&memory);
        InitializeCriticalSection(&io.terminal_lock); lock_live = true;
        cleartty_status status = cleartty_terminal_init_with_history(io.allocator,&io.terminal,3u,8u,4u);
        terminal_live = status == CLEARTTY_OK; check_equal(status,CLEARTTY_OK);
        io.lifecycle = TERMIO_RUNNING; io.reader_status = CLEARTTY_OK; io.screen_namespace = UINT64_MAX;
        io.damage_event = CreateEventW(NULL,FALSE,FALSE,NULL); check_not_null(io.damage_event);
    }
    after_each() {
        resize_observation.io = NULL;
        if (io.damage_event != NULL) { check_true(CloseHandle(io.damage_event) != 0); io.damage_event = NULL; }
        if (terminal_live) { cleartty_terminal_destroy(&io.terminal); terminal_live = false; }
        if (lock_live) { DeleteCriticalSection(&io.terminal_lock); lock_live = false; }
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned closed = 0u; closed < 2u; ++closed) {
    it("preserves pending wrap selection synchronization and namespace without allocating closed=%u",closed) {
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)"12345678",8u),CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(&io,0u,0u,CLEARTTY_SELECT_WORD),CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(&io),CLEARTTY_OK);
        check_equal(cleartty_screen_set_synchronized_output(&io.terminal.screen,true),CLEARTTY_OK);
        io.reader_status = closed != 0u ? CLEARTTY_CLOSED : CLEARTTY_OK;
        check_true(ResetEvent(io.damage_event) != 0);
        size_t calls = memory.calls, bytes = memory.used;
        uint64_t generation = io.terminal.screen.generation;
        const cleartty_cell *cells = io.terminal.screen.cells;
        memory.fail_at = calls+1u;
        check_equal(cleartty_termio_resize(&io,8u,3u),CLEARTTY_OK);
        check_equal(memory.calls,calls); check_equal(memory.used,bytes);
        check_equal(resize_observation.calls,0u); check_equal(io.screen_namespace,UINT64_MAX);
        check_true(io.terminal.screen.cells == cells); check_equal(io.terminal.screen.generation,generation);
        check_equal(io.terminal.screen.cursor_col,8u); check_true(io.selected.selection.active);
        check_true(cleartty_screen_synchronized_output(&io.terminal.screen));
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT);
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)"X",1u),CLEARTTY_OK);
        check_equal(io.terminal.screen.cells[7].codepoint,(uint32_t)'8');
        check_equal(io.terminal.screen.cells[8].codepoint,(uint32_t)'X');
    }
    }
    it("preserves an existing failure before admitting even an unchanged-size request") {
        io.reader_status = CLEARTTY_IO_ERROR; size_t calls = memory.calls;
        check_equal(cleartty_termio_resize(&io,8u,3u),CLEARTTY_IO_ERROR);
        check_equal(memory.calls,calls); check_equal(resize_observation.calls,0u);
    }
}

static cleartty_status frozen_title_feed(cleartty_termio *io,const char *text) {
    EnterCriticalSection(&io->terminal_lock);
    cleartty_status status=cleartty_terminal_feed(&io->terminal,(const uint8_t *)text,strlen(text));
    LeaveCriticalSection(&io->terminal_lock); return status;
}
suite("frozen selected terminal title") {
    static cleartty_termio io;
    static allocation_probe memory;
    static bool lock_live,terminal_live;
    static char text[CLEARTTY_VT_MAX_TITLE_BYTES+1u];
    before_each() {
        io=(cleartty_termio){0}; memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        io.allocator=allocation_probe_allocator(&memory);
        InitializeCriticalSection(&io.terminal_lock); lock_live=true;
        cleartty_status status=cleartty_terminal_init(cleartty_heap_allocator(),&io.terminal,3u,8u);
        terminal_live=status==CLEARTTY_OK; check_equal(status,CLEARTTY_OK);
        check_equal(vec_alloc_new_bytes(1u,_Alignof(unsigned char),CLEARTTY_VT_MAX_TITLE_BYTES+1u,&io.allocator,&io.title),STL_OK);
        check_equal(vec_alloc_resize(io.title,CLEARTTY_VT_MAX_TITLE_BYTES+1u),STL_OK);
        check_equal(cleartty_vt_parser_set_title(&io.terminal.parser,&io,termio_title),CLEARTTY_OK);
        check_equal(memory.calls,(size_t)2u);
        memory.fail_at=3u; /* Publication and GUI reads must never reach this. */
        memset(text,'?',sizeof(text));
    }
    after_each() {
        vec_alloc_destroy(io.title); io.title=NULL;
        if (terminal_live) { cleartty_terminal_destroy(&io.terminal); terminal_live=false; }
        if (lock_live) { DeleteCriticalSection(&io.terminal_lock); lock_live=false; }
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("starts with empty generation0 and publishes an empty first title once without allocating") {
        size_t length=99u; uint64_t generation=99u;
        check_equal(cleartty_termio_copy_title(&io,text,1u,&length,&generation),CLEARTTY_OK);
        check_equal(text[0],'\0'); check_equal(length,(size_t)0u); check_equal(generation,UINT64_C(0));
        check_equal(frozen_title_feed(&io,"\x1b]2;\x07"),CLEARTTY_OK);
        check_equal(frozen_title_feed(&io,"\x1b]0;\x1b\\"),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_title(&io,text,1u,&length,&generation),CLEARTTY_OK);
        check_equal(generation,UINT64_C(1)); check_equal(length,(size_t)0u);
        check_equal(memory.calls,(size_t)2u);
    }
    it("keeps fixed backing and coherent UTF8 generations through replacement and duplicate suppression") {
        const char expected[]="\xe4\xb8\xad\xf0\x9f\x98\x80";
        const vec_t *view=vec_alloc_view(io.title);
        const void *address=vec_data_const(view); size_t capacity=vec_capacity(view),held=memory.used;
        check_equal(frozen_title_feed(&io,"\x1b]0;\xe4\xb8\xad\xf0\x9f\x98\x80\x07"),CLEARTTY_OK);
        check_equal(frozen_title_feed(&io,"\x1b]2;\xe4\xb8\xad\xf0\x9f\x98\x80\x1b\\"),CLEARTTY_OK);
        size_t length; uint64_t generation;
        check_equal(cleartty_termio_copy_title(&io,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text,expected); check_equal(length,sizeof(expected)-1u); check_equal(generation,UINT64_C(1));
        check_equal(frozen_title_feed(&io,"\x1b]2;other\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_title(&io,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text,"other"); check_equal(generation,UINT64_C(2));
        check_true(vec_data_const(view)==address); check_equal(vec_capacity(view),capacity);
        check_equal(vec_size(view),(size_t)CLEARTTY_VT_MAX_TITLE_BYTES+1u);
        check_equal(memory.calls,(size_t)2u); check_equal(memory.used,held);
    }
    it("copies exact maximum then short and empty titles with a NUL and no stale suffix") {
        char packet[CLEARTTY_VT_MAX_TITLE_BYTES+7u];
        memcpy(packet,"\x1b]2;",4u); memset(packet+4u,'A',CLEARTTY_VT_MAX_TITLE_BYTES);
        memcpy(packet+4u+CLEARTTY_VT_MAX_TITLE_BYTES,"\x07",2u);
        check_equal(frozen_title_feed(&io,packet),CLEARTTY_OK);
        size_t length; uint64_t generation;
        check_equal(cleartty_termio_copy_title(&io,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(length,(size_t)CLEARTTY_VT_MAX_TITLE_BYTES); check_equal(text[length],'\0');
        for (size_t i=0u;i<length;++i) check_equal(text[i],'A');
        check_equal(frozen_title_feed(&io,"\x1b]2;x\x07"),CLEARTTY_OK); memset(text,'?',sizeof(text));
        check_equal(cleartty_termio_copy_title(&io,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text,"x"); check_equal(text[2],'?'); check_equal(length,(size_t)1u);
        check_equal(frozen_title_feed(&io,"\x1b]2;\x07"),CLEARTTY_OK); memset(text,'?',sizeof(text));
        check_equal(cleartty_termio_copy_title(&io,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text[0],'\0'); check_equal(text[1],'?'); check_equal(length,(size_t)0u);
        check_equal(memory.calls,(size_t)2u);
    }
    it("reports required length and generation without modifying insufficient GUI destinations") {
        check_equal(frozen_title_feed(&io,"\x1b]2;abcd\x07"),CLEARTTY_OK);
        size_t length=99u; uint64_t generation=99u;
        check_equal(cleartty_termio_copy_title(&io,text,4u,&length,&generation),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(text[0],'?'); check_equal(length,(size_t)4u); check_equal(generation,UINT64_C(1));
        check_equal(cleartty_termio_copy_title(&io,text,0u,&length,&generation),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(text[0],'?');
        check_equal(cleartty_termio_copy_title(&io,text,5u,&length,&generation),CLEARTTY_OK);
        check_equal(text,"abcd"); check_equal(text[5],'?'); check_equal(memory.calls,(size_t)2u);
    }
    it("preserves title and generation on exhausted generation while allowing an identical no-op") {
        check_equal(frozen_title_feed(&io,"\x1b]2;original\x07"),CLEARTTY_OK);
        io.title_generation=UINT64_MAX;
        check_equal(frozen_title_feed(&io,"\x1b]2;original\x07"),CLEARTTY_OK);
        check_equal(frozen_title_feed(&io,"\x1b]2;changed\x07"),CLEARTTY_CAPACITY_EXCEEDED);
        size_t length; uint64_t generation;
        check_equal(cleartty_termio_copy_title(&io,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text,"original"); check_equal(generation,UINT64_MAX); check_equal(memory.calls,(size_t)2u);
    }
}

/* Focused native snapshot receiver with a real Screen and critical section.
 * No IO workers exist in these cases; real ConPTY export remains tested below. */
suite("selected transcript snapshot ownership") {
    static cleartty_termio io;
    static bool lock_live,terminal_live;
    static allocation_probe memory;
    static cleartty_owned_bytes text;
    before_each() {
        io=(cleartty_termio){0}; memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        InitializeCriticalSection(&io.terminal_lock); lock_live=true;
        cleartty_status status=cleartty_terminal_init_with_history(cleartty_heap_allocator(),&io.terminal,3u,8u,8u);
        terminal_live=status==CLEARTTY_OK; check_equal(status,CLEARTTY_OK); io.reader_status=CLEARTTY_OK;
    }
    after_each() {
        cleartty_owned_bytes_destroy(&text);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        if (terminal_live) { cleartty_terminal_destroy(&io.terminal); terminal_live=false; }
        if (lock_live) { DeleteCriticalSection(&io.terminal_lock); lock_live=false; }
    }
    it("exports whole Unicode graphemes across history soft wraps and active alternate with one selected block") {
        static const char input[]="abcdefghijklmnopqrst\r\n\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb\r\n\x1b[?1049h\x1b[HALT\r\n";
        static const char expected[]="abcdefghijklmnopqrst\n\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb\nALT\n";
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        uint64_t generation=io.terminal.screen.generation;
        check_equal(cleartty_termio_copy_transcript(allocation_probe_allocator(&memory),&io,4096u,&text),CLEARTTY_OK);
        check_equal(text.bytes.data,expected); check_equal(text.bytes.len,sizeof(expected)-1u);
        check_equal(memory.calls,(size_t)1u); check_equal(memory.used,sizeof(expected)); check_equal(memory.live,(size_t)1u);
        check_equal(io.terminal.screen.generation,generation); check_true(text.allocator.context==&memory);
    }
    it("enforces counted maximum before allocation then exact selected storage capacity") {
        static const char input[]="quota\r\n",expected[]="quota\n";
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        stl_allocator selected=allocation_probe_allocator(&memory);
        check_equal(cleartty_termio_copy_transcript(selected,&io,sizeof(expected)-2u,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_null(text.bytes.data);
        memory.limit=sizeof(expected)-1u;
        check_equal(cleartty_termio_copy_transcript(selected,&io,sizeof(expected)-1u,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)0u);
        memory.limit=sizeof(expected);
        check_equal(cleartty_termio_copy_transcript(selected,&io,sizeof(expected)-1u,&text),CLEARTTY_OK);
        check_equal(memory.used,sizeof(expected)); check_equal(text.bytes.data,expected);
    }
    it("propagates selected OOM and capacity then reader failure without publishing partial text") {
        static const char input[]="fault\r\n";
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        const stl_status failures[]={STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED};
        const cleartty_status expected[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        stl_allocator selected=allocation_probe_allocator(&memory);
        for (size_t i=0u;i<2u;++i) {
            size_t calls=memory.calls; memory.fail_at=calls+1u; memory.failure=failures[i];
            check_equal(cleartty_termio_copy_transcript(selected,&io,64u,&text),expected[i]);
            check_equal(memory.calls,calls+1u); check_equal(memory.used,(size_t)0u); check_null(text.bytes.data);
        }
        memory.fail_at=0u; io.reader_status=CLEARTTY_IO_ERROR;
        check_equal(cleartty_termio_copy_transcript(selected,&io,64u,&text),CLEARTTY_IO_ERROR);
        check_equal(memory.calls,(size_t)2u); check_null(text.bytes.data);
    }
    it("owns one NUL byte for an empty normally closed source and refuses insufficient storage") {
        stl_allocator selected=allocation_probe_allocator(&memory); io.reader_status=CLEARTTY_CLOSED;
        memory.limit=1u;
        check_equal(cleartty_termio_copy_transcript(selected,&io,0u,&text),CLEARTTY_OK);
        check_equal(memory.used,(size_t)1u); check_equal(text.bytes.len,(size_t)0u); check_equal(text.bytes.data[0],'\0');
        cleartty_owned_bytes_destroy(&text); memory.limit=0u;
        check_equal(cleartty_termio_copy_transcript(selected,&io,0u,&text),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(text.bytes.data); check_equal(memory.used,(size_t)0u);
    }
    it("validates explicit allocator bounds and empty output before capture") {
        stl_allocator selected=allocation_probe_allocator(&memory),missing={0};
        check_equal(cleartty_termio_copy_transcript(missing,&io,0u,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_copy_transcript(selected,&io,CLEARTTY_TRANSCRIPT_MAX_BYTES+1u,&text),CLEARTTY_INVALID_ARGUMENT);
        check_equal(memory.calls,(size_t)0u);
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_cstr("old"),8u,&text),CLEARTTY_OK);
        const char *original=text.bytes.data;
        check_equal(cleartty_termio_copy_transcript(selected,&io,0u,&text),CLEARTTY_INVALID_STATE);
        check_true(text.bytes.data==original); check_equal(memory.calls,(size_t)1u);
    }
    it("keeps independent selected output after the producer Screen and lock retire") {
        static const char input[]="kept\r\n";
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)input,sizeof(input)-1u),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_transcript(allocation_probe_allocator(&memory),&io,64u,&text),CLEARTTY_OK);
        cleartty_terminal_destroy(&io.terminal); terminal_live=false;
        DeleteCriticalSection(&io.terminal_lock); lock_live=false;
        check_equal(text.bytes.data,"kept\n"); check_equal(memory.used,text.bytes.len+1u);
    }
}

static DWORD WINAPI release_media_draws(void *context) {
    cleartty_image_draw_clear(context); return 0u;
}
suite("native retained pixel final release") {
    static allocation_probe memory;
    static cleartty_terminal source;
    static cleartty_render_state snapshot;
    static cleartty_image_draw_list retained;
    static HANDLE worker;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        source = (cleartty_terminal){0}; snapshot = (cleartty_render_state){0}; retained = (cleartty_image_draw_list){0}; worker = NULL;
    }
    after_each() {
        if (worker != NULL) {
            check_equal(WaitForSingleObject(worker, INFINITE), (DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(worker) != 0); worker = NULL;
        }
        cleartty_image_draw_clear(&retained); cleartty_render_state_destroy(&snapshot); cleartty_terminal_destroy(&source);
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
    }
    it("releases original allocator storage on another thread after its Screen and snapshot die") {
        check_equal(cleartty_terminal_init(allocation_probe_allocator(&memory), &source, 2u, 2u), CLEARTTY_OK);
        source.screen.cell_width = 8u; source.screen.cell_height = 16u;
        const uint8_t command[] = "\x1b_Ga=T,i=1,C=1,q=2,f=32,s=1,v=1;/wAA/w==\x1b\\";
        check_equal(cleartty_terminal_feed(&source, command, sizeof(command)-1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 2u, 2u), CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&snapshot, &source.screen, &copied), CLEARTTY_OK);
        check_equal(snapshot.images.count, (size_t)1u);
        check_equal(cleartty_image_draw_append(&retained, &snapshot.images.draws[0]), CLEARTTY_OK);
        cleartty_terminal_destroy(&source); cleartty_render_state_destroy(&snapshot);
        check_equal(memory.live, (size_t)3u); /* Only payload, pixel metadata and shared budget. */
        worker = CreateThread(NULL, 0u, release_media_draws, &retained, 0u, NULL); check_not_null(worker);
        check_equal(WaitForSingleObject(worker, INFINITE), (DWORD)WAIT_OBJECT_0);
        DWORD code; check_true(GetExitCodeThread(worker, &code) != 0); check_equal(code, (DWORD)0u);
        /* The probe is only inspected after join; no concurrent controller mutation. */
        check_equal(memory.used, (size_t)0u); check_equal(retained.count, (size_t)0u);
    }
}

#include <stdbool.h>
#include <string.h>

static bool render_contains(const cleartty_render_state *state, const char *text) {
    size_t start;
    size_t length = 0u;
    size_t cell_count = (size_t)state->rows * (size_t)state->cols;
    while (text[length] != '\0') ++length;
    if (length == 0u || length > cell_count) return false;
    for (start = 0u; start <= cell_count - length; ++start) {
        size_t index;
        for (index = 0u; index < length; ++index) {
            if (state->cells[start + index].codepoint !=
                (uint32_t)(unsigned char)text[index]) break;
        }
        if (index == length) return true;
    }
    return false;
}

static cleartty_status wait_for_text(cleartty_termio *termio, cleartty_render_state *state,
                                const char *text, size_t *out_copied) {
    unsigned attempt;
    for (attempt = 0u; attempt < 8u; ++attempt) {
        cleartty_status status = cleartty_termio_wait_damage(termio, 5000u);
        if (status != CLEARTTY_OK) return status;
        status = cleartty_termio_sync_render_state(termio, state, out_copied);
        if (status != CLEARTTY_OK) return status;
        if (render_contains(state, text)) return CLEARTTY_OK;
    }
    return CLEARTTY_TIMEOUT;
}

/* The helper waits on input after its ready line; drain any remaining ConPTY
 * startup repaint before testing an interaction against this stable screen. */
static cleartty_status settle_terminal(cleartty_termio *termio, cleartty_render_state *state) {
    unsigned attempt;
    for (attempt = 0u; attempt < 8u; ++attempt) {
        size_t copied;
        cleartty_status status = cleartty_termio_wait_damage(termio, 20u);
        if (status == CLEARTTY_TIMEOUT) return CLEARTTY_OK;
        if (status != CLEARTTY_OK) return status;
        status = cleartty_termio_sync_render_state(termio, state, &copied);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_TIMEOUT;
}

/* The staged child publishes its title after each output transaction, including
 * output outside a pinned history viewport. No physical clipboard is involved. */
static cleartty_status wait_for_rows_stage(cleartty_termio *termio, cleartty_render_state *state, const char *expected) {
    unsigned attempt;
    for (attempt = 0u; attempt < 8u; ++attempt) {
        char title[CLEARTTY_VT_MAX_TITLE_BYTES + 1];
        size_t length, copied;
        uint64_t generation;
        cleartty_status status = cleartty_termio_wait_damage(termio, 5000u);
        if (status != CLEARTTY_OK) {
            uint32_t exit_code = UINT32_MAX;
            cleartty_status exited = cleartty_termio_poll_exit(termio, &exit_code);
            cleartty_status title_status = cleartty_termio_copy_title(termio, title, sizeof(title), &length, &generation);
            info("Stage wait failed: expected=%s observed=%s wait=%d reader=%d exit-status=%d exit-code=%u",
                expected, title_status == CLEARTTY_OK ? title : "<unavailable>", (int)status,
                (int)cleartty_termio_last_status(termio), (int)exited, exit_code);
            {
                char output[4096]; size_t output_length;
                if (cleartty_termio_copy_for_clipboard(termio, output, sizeof(output), &output_length) == CLEARTTY_OK)
                    info("Stage output: %s", output);
            }
            return status;
        }
        status = cleartty_termio_sync_render_state(termio, state, &copied);
        if (status != CLEARTTY_OK) return status;
        status = cleartty_termio_copy_title(termio, title, sizeof(title), &length, &generation);
        if (status != CLEARTTY_OK) return status;
        if (strcmp(title, expected) == 0) return settle_terminal(termio, state);
    }
    return CLEARTTY_TIMEOUT;
}

suite("native resize publication and failure") {
    static cleartty_termio *io;
    static cleartty_render_state state;
    before_each() { resize_observation = (resize_native_observation){0}; }
    after_each() {
        resize_observation.io = NULL;
        cleartty_termio_destroy(io); io = NULL; cleartty_render_state_destroy(&state);
        resize_observation = (resize_native_observation){0};
    }
    for (unsigned alternate = 0u; alternate < 2u; ++alternate) {
    it("parses autonomous new-size output before the native caller returns alternate=%u",alternate) {
        vstr command = alternate != 0u ?
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --resize-race-alternate") :
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --resize-race-primary");
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(),40u,4u,command,16u,&io),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,4u,40u),CLEARTTY_OK);
        check_equal(wait_for_rows_stage(io,&state,"resize-race-ready"),CLEARTTY_OK);
        resize_observation.io = io;
        resize_observation.marker_row = 9u; resize_observation.marker_col = 49u;
        resize_observation.marker = "GROW";
        check_equal(cleartty_termio_resize(io,60u,12u),CLEARTTY_OK);
        check_equal(resize_observation.calls,1u);
        check_true(resize_observation.published_before_native); check_true(resize_observation.parsed_before_return);
        cleartty_render_state_destroy(&state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,12u,60u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(io,&state,&copied),CLEARTTY_OK);
        for (size_t i = 0u; i < 4u; ++i)
            check_equal(state.cells[9u*60u+49u+i].codepoint,(uint32_t)(unsigned char)"GROW"[i]);
        resize_observation.published_before_native = resize_observation.parsed_before_return = false;
        resize_observation.marker_row = 4u; resize_observation.marker_col = 20u;
        resize_observation.marker = "SMALL";
        check_equal(cleartty_termio_resize(io,30u,6u),CLEARTTY_OK);
        check_equal(resize_observation.calls,2u);
        check_true(resize_observation.published_before_native); check_true(resize_observation.parsed_before_return);
        cleartty_render_state_destroy(&state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,6u,30u),CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(io,&state,&copied),CLEARTTY_OK);
        for (size_t i = 0u; i < 5u; ++i)
            check_equal(state.cells[4u*30u+20u+i].codepoint,(uint32_t)(unsigned char)"SMALL"[i]);
        check_equal(cleartty_termio_last_status(io),CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"z",1u),CLEARTTY_OK);
        uint32_t code;
        check_equal(cleartty_pty_wait(io->pty,3000u,&code),CLEARTTY_OK); check_equal(code,0u);
    }
    }
    for (unsigned preceding = 0u; preceding < 2u; ++preceding) {
    it("keeps committed geometry and the first failure when native resize fails preceding=%u",preceding) {
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(),40u,4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),4u,&io),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,4u,40u),CLEARTTY_OK);
        size_t copied;
        check_equal(wait_for_text(io,&state,"cleartty-ready",&copied),CLEARTTY_OK);
        uint64_t namespace_id = io->screen_namespace;
        resize_observation.io = io; resize_observation.failure = CLEARTTY_IO_ERROR;
        resize_observation.preceding_failure = preceding != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK;
        cleartty_status expected = preceding != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_IO_ERROR;
        check_equal(cleartty_termio_resize(io,60u,12u),expected);
        check_true(resize_observation.published_before_native); check_equal(resize_observation.calls,1u);
        uint32_t rows,cols;
        check_equal(cleartty_termio_dimensions(io,&rows,&cols),CLEARTTY_OK);
        check_equal(rows,12u); check_equal(cols,60u); check_equal(io->screen_namespace,namespace_id+1u);
        check_equal(cleartty_termio_last_status(io),expected);
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"n",1u),expected);
        check_equal(cleartty_termio_resize(io,61u,12u),expected);
        check_equal(resize_observation.calls,1u);
    }
    }
}

suite("native selected terminal storage") {
    static allocation_probe memory;
    static cleartty_termio *io;
    static cleartty_screen measured;
    static cleartty_owned_bytes image_bytes, rejected_image;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY}; io = NULL;
        measured = (cleartty_screen){0};
    }
    after_each() {
        cleartty_termio_destroy(io); io = NULL; cleartty_screen_destroy(&measured);
        cleartty_owned_bytes_destroy(&image_bytes); cleartty_owned_bytes_destroy(&rejected_image);
        check_equal(memory.used, (size_t)0u); check_equal(memory.live, (size_t)0u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("keeps image-source allocation on the native owner after the caller descriptor retires capacity=%u", capacity) {
        stl_allocator selected = allocation_probe_allocator(&memory);
        check_equal(cleartty_termio_create_with_history(selected, 8u, 3u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), 4u, &io), CLEARTTY_OK);
        selected = (stl_allocator){0};
        /* Stop the parser before exercising its installed synchronous source
         * port on the controller. The single-caller probe is never raced. */
        check_equal(cleartty_termio_stop(io), CLEARTTY_OK);
        size_t retained = memory.used, calls = memory.calls;
        cleartty_image_source source = {vstr_from_cstr(CLEARTTY_PTY_CHILD_PATH), 'f', 0u, 2u, 0u};
        check_true(io->terminal.parser.image_source != NULL);
        check_equal(io->terminal.parser.image_source(io->allocator,io->terminal.parser.image_source_context,
            &source, &image_bytes), CLEARTTY_OK);
        check_equal(memory.calls, calls+3u); check_equal(memory.used, retained+3u);
        memory.fail_at = memory.calls+3u;
        memory.failure = capacity ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(io->terminal.parser.image_source(io->allocator,io->terminal.parser.image_source_context,
            &source, &rejected_image), capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_null(rejected_image.bytes.data); check_equal(memory.calls, memory.fail_at); check_equal(memory.used, retained+3u);
        cleartty_termio_destroy(io); io = NULL; check_equal(memory.used, (size_t)3u);
        check_equal(image_bytes.bytes.len, (size_t)2u); check_equal(image_bytes.bytes.data, "MZ", 2u);
    }
    }
    /* Object1 + Screen14 + IME21 + frozen title2 + frozen ring2 + PTY launch3. */
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t failure = 1u; failure <= 43u; ++failure) {
    it("releases every selected partial native constructor allocation capacity=%u point=%zu", capacity, failure) {
        memory.fail_at = failure; memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(cleartty_termio_create_with_history(allocation_probe_allocator(&memory), 8u, 3u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), 4u, &io),
            capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_null(io); check_equal(memory.calls, failure); check_equal(memory.used, (size_t)0u);
    }
    }
    }
    for (size_t failure = 1u; failure <= 14u; ++failure) {
    it("rejects failed resize allocation before changing native dimensions point=%zu", failure) {
        check_equal(cleartty_termio_create_with_history(allocation_probe_allocator(&memory), 8u, 3u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), 4u, &io), CLEARTTY_OK);
        size_t retained = memory.used, calls = memory.calls; check_equal(calls, (size_t)43u);
        memory.fail_at = calls+failure;
        check_equal(cleartty_termio_resize(io, 9u, 4u), CLEARTTY_OUT_OF_MEMORY);
        uint32_t rows, cols; check_equal(cleartty_termio_dimensions(io, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(3)); check_equal(cols, UINT32_C(8));
        check_equal(memory.used, retained); check_equal(memory.calls, calls+failure);
    }
    }
    it("publishes two aligned stable byte ring controls until both actual IO workers join") {
        check_equal(cleartty_termio_create_with_history(allocation_probe_allocator(&memory), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), 4u, &io), CLEARTTY_OK);
        spsc_ring *input = io->input_ring, *reply = io->reply_ring;
        check_equal((uintptr_t)input % _Alignof(spsc_ring), (uintptr_t)0u);
        check_equal((uintptr_t)reply % _Alignof(spsc_ring), (uintptr_t)0u);
        check_true(_Alignof(spsc_ring) >= 64u);
        check_equal(vec_size(vec_alloc_view(io->ring_controls)), (size_t)2u);
        check_true(vec_alloc_at(io->ring_controls, 0u) == input); check_true(vec_alloc_at(io->ring_controls, 1u) == reply);
        check_null(vec_alloc_at(io->ring_controls,2u));
        check_true(input->data == io->input_storage); check_true(reply->data == io->reply_storage);
        check_equal(cleartty_termio_resize(io, 81u, 25u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(io, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_true(io->input_ring == input); check_true(io->reply_ring == reply);
        check_equal(cleartty_termio_stop(io), CLEARTTY_OK);
        check_true(io->input_ring == input); check_true(io->reply_ring == reply);
        check_greater(memory.used, (size_t)0u);
        cleartty_termio_destroy(io); io = NULL; check_equal(memory.used, (size_t)0u);
    }
    it("charges actual old and candidate storage and frees through the copied allocator after join") {
        stl_allocator allocator = allocation_probe_allocator(&memory);
        check_equal(cleartty_screen_init_with_history(allocator, &measured, 3u, 8u, 4u), CLEARTTY_OK);
        size_t old = memory.used; cleartty_screen_destroy(&measured);
        check_equal(cleartty_screen_init_with_history(allocator, &measured, 4u, 9u, 4u), CLEARTTY_OK);
        size_t next = memory.used; cleartty_screen_destroy(&measured); memory.calls = memory.peak = 0u;
        check_equal(cleartty_termio_create_with_history(allocator, 8u, 3u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), 4u, &io), CLEARTTY_OK);
        allocator = (stl_allocator){0}; size_t retained = memory.used;
        check_equal(cleartty_termio_resize(io, 9u, 4u), CLEARTTY_OK);
        check_equal(memory.peak, retained+next); check_equal(memory.used, retained-old+next);
        check_equal(cleartty_termio_stop(io), CLEARTTY_OK); check_greater(memory.used, (size_t)0u);
        cleartty_termio_destroy(io); io = NULL; check_equal(memory.used, (size_t)0u);
    }
}

suite("threaded terminal IO") {
    static cleartty_termio *queued_termio;
    static cleartty_termio *wait_other;
    static cleartty_render_state queued_state;
    static cleartty_link_snapshot *visible_links;
    static cleartty_owned_bytes transcript;

    after_each() {
        cleartty_owned_bytes_destroy(&transcript);
        cleartty_link_snapshot_destroy(visible_links); visible_links = NULL;
        cleartty_termio_destroy(wait_other); wait_other = NULL;
        cleartty_termio_destroy(queued_termio);
        queued_termio = NULL;
        cleartty_render_state_destroy(&queued_state);
    }

    it("imports archives before real ConPTY startup and keeps them through child clearing") {
        const char *archive = "saved-marker\n\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb  \n";
        cleartty_terminal_colors colors = cleartty_terminal_colors_defaults();
        colors.foreground = UINT32_C(0x89abcdff); colors.background = UINT32_C(0x123456ff);
        colors.selection_foreground = UINT32_C(0xabcdefff); colors.selection_background = UINT32_C(0x432100ff);
        const cleartty_session_options options = {
            .cols = 40u, .rows = 4u,
            .command_line = vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-text"),
            .history_rows = 0u, .cell_width = 8u, .cell_height = 16u,
            .transcript = vstr_from_cstr(archive), .cursor_style = CLEARTTY_CURSOR_BLINK_BAR,
            .colors = colors
        };
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "selection-ready"), CLEARTTY_OK);
        check_equal(queued_state.cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
        cleartty_history_info history;
        check_equal(cleartty_termio_history_info(queued_termio, &history), CLEARTTY_OK);
        check_equal(history.retained_rows, UINT32_C(2));
        check_equal(history.capacity, UINT32_C(2));
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio, CLEARTTY_TRANSCRIPT_MAX_BYTES, &transcript), CLEARTTY_OK);
        size_t exact_bytes = transcript.bytes.len; const char *previous = transcript.bytes.data;
        check_true(exact_bytes > 0u);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio, exact_bytes-1u, &transcript), CLEARTTY_INVALID_STATE);
        check_true(transcript.bytes.data == previous);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio, 0u, &transcript), CLEARTTY_INVALID_STATE);
        check_true(transcript.bytes.data == previous);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio, (size_t)CLEARTTY_TRANSCRIPT_MAX_BYTES+1u, &transcript), CLEARTTY_INVALID_ARGUMENT);
        check_true(transcript.bytes.data == previous);
        cleartty_owned_bytes_destroy(&transcript);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio,exact_bytes-1u,&transcript),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(transcript.bytes.data);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio,0u,&transcript),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(transcript.bytes.data);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio, exact_bytes, &transcript), CLEARTTY_OK);
        check_equal(transcript.bytes.len, exact_bytes);
        check_equal(strncmp(transcript.bytes.data, archive, strlen(archive)), 0);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "selection-replaced"), CLEARTTY_OK);
        cleartty_owned_bytes_destroy(&transcript);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(),queued_termio, CLEARTTY_TRANSCRIPT_MAX_BYTES, &transcript), CLEARTTY_OK);
        check_equal(strncmp(transcript.bytes.data, archive, strlen(archive)), 0);
        cleartty_search_match match;
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("saved-marker"), false, true, &match), CLEARTTY_OK);
        check_true(match.found);
        bool cleared;
        check_equal(cleartty_termio_selection_clear(queued_termio, &cleared), CLEARTTY_OK);
        check_true(cleared);
        size_t copied = 0u;
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_true(render_contains(&queued_state, "saved-marker"));
        check_equal(queued_state.cells[0].foreground, options.colors.foreground);
        check_equal(queued_state.cells[0].background, options.colors.background);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 5u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.cells[0].foreground, options.colors.selection_foreground);
        check_equal(queued_state.cells[0].background, options.colors.selection_background);
        check_true((queued_state.cells[0].attrs & CLEARTTY_ATTR_BACKGROUND_SET) != 0u);
        check_equal(cleartty_termio_selection_clear(queued_termio, &cleared), CLEARTTY_OK); check_true(cleared);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.cells[0].foreground, options.colors.foreground);
        check_equal(queued_state.cells[0].background, options.colors.background);
        check_equal(queued_state.cells[0].attrs & CLEARTTY_ATTR_BACKGROUND_SET, 0u);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
    }
    it("rejects a valid POSIX launch representation before entering ConPTY") {
        char *argv[] = {"sh", NULL};
        char *envp[] = {NULL};
        const cleartty_session_options options = {
            .cols = 40u, .rows = 4u, .cell_width = 8u, .cell_height = 16u,
            .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE, .colors = cleartty_terminal_colors_defaults(),
            .launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX, .posix = {"/bin/sh", argv, envp}
        };
        check_equal(cleartty_session_options_validate(&options), CLEARTTY_OK);
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_ARGUMENT);
        check_null(queued_termio);
    }
    it("rejects archives before invoking an invalid child command") {
        cleartty_session_options options = {
            .cols = 40u, .rows = 4u, .command_line = vstr_from_cstr("cleartty-nonexistent-child.exe"),
            .cell_width = 8u, .cell_height = 16u, .transcript = vstr_from_cstr("\x1b[2J\n"),
            .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE, .colors = cleartty_terminal_colors_defaults()
        };
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_DATA);
        check_null(queued_termio);
        options.cursor_style = (cleartty_cursor_style)0;
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_ARGUMENT);
        check_null(queued_termio);
        options.cursor_style = (cleartty_cursor_style)7;
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_ARGUMENT);
        check_null(queued_termio);
        options.cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE;
        options.colors.background = UINT32_C(0x12345600);
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_ARGUMENT);
        check_null(queued_termio);
        options.colors = cleartty_terminal_colors_defaults();
        options.colors.palette.color7 = UINT32_C(0x12345600);
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_ARGUMENT); check_null(queued_termio);
        options.colors = cleartty_terminal_colors_defaults(); options.colors.cursor_text = 0u;
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_INVALID_ARGUMENT); check_null(queued_termio);
        options.colors = cleartty_terminal_colors_defaults();
        options.transcript = vstr_from_cstr("valid\n");
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_DEPENDENCY_ERROR);
        check_null(queued_termio);
    }

    it("publishes immutable Kitty image replacement and placeholders from VT output") {
        uint32_t width, height;
        size_t copied;
        check_equal(cleartty_termio_create_with_metrics(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),
            32u, 8u, 16u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(termio_fixture_feed_output(queued_termio,
            "\x1b[H\x1b_Ga=T,i=7,q=2,C=1,c=2,r=1,f=24,s=2,v=1;/wAA/wAA\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.images.count, (size_t)1u);
        const uint8_t *pixels = cleartty_image_pixels_data(queued_state.images.draws[0].pixels, &width, &height);
        check_equal(width, 2u); check_equal(height, 1u); check_equal(pixels[0], (uint8_t)255u);
        check_equal(termio_fixture_feed_output(queued_termio,
            "\x1b_Ga=T,i=7,q=2,C=1,c=2,r=1,f=24,s=2,v=1;AP8AAP8A\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.images.count, (size_t)1u);
        pixels = cleartty_image_pixels_data(queued_state.images.draws[0].pixels, &width, &height);
        check_equal(pixels[1], (uint8_t)255u);
        check_equal(termio_fixture_feed_output(queued_termio,
            "\x1b_Ga=d,d=i,i=7\x1b\\\x1b_Ga=p,i=7,p=7,U=1,q=2,c=2,r=1\x1b\\"
            "\x1b[H\x1b[38;5;7;58;5;7m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85\xf4\x8e\xbb\xae"
            "\x1b_Ga=T,i=8,p=8,P=7,Q=7,H=3,V=1,q=2,c=1,r=1,f=24,s=1,v=1;AAD/\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.images.count, (size_t)2u);
        check_equal(queued_state.images.draws[1].image_id, 8u); check_equal(queued_state.images.draws[1].x, 3.f);
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(queued_state.graphemes, &queued_state.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.foreground_index, 7u); check_equal(metadata.underline_index, 7u);
        check_equal(termio_fixture_feed_output(queued_termio, "\x1b_Ga=d,d=i,i=7,p=7\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.images.count, (size_t)0u);
    }
    it("renders original preedit without writing it to ConPTY history or clipboard and restores on clear") {
        const uint8_t attrs[] = {0u,0u,1u}; size_t copied, length; uint32_t row, col, ime_row, ime_col;
        char before[256], after[256]; cleartty_grapheme_view text;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --logical-text"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "logical-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, before, sizeof(before), &length), CLEARTTY_OK);
        check_equal(cleartty_termio_cursor(queued_termio, &row, &col), CLEARTTY_OK); check_equal(col, UINT32_C(13));
        check_equal(cleartty_termio_preedit(queued_termio, vstr_from_cstr("e\xcc\x81\xe4\xb8\xad"), attrs, 3u, 3u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK); check_true(copied > 0u);
        check_equal(cleartty_termio_ime_cursor(queued_termio, &ime_row, &ime_col), CLEARTTY_OK);
        check_equal(ime_row, row); check_equal(ime_col, col + 3u);
        check_true(queued_state.cursor_visible); check_true(queued_state.has_preedit);
        check_equal(cleartty_grapheme_decode(queued_state.graphemes, &queued_state.cells[row * 40u + col].codepoint, &text), CLEARTTY_OK);
        check_equal(text.length, (size_t)2u); check_equal(text.scalars[1], UINT32_C(0x301));
        check_equal(queued_state.cells[row * 40u + col + 1u].background, UINT32_C(0x264f78ff));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, after, sizeof(after), &length), CLEARTTY_OK); check_equal(after, before);
        cleartty_render_state_mark_clean(&queued_state);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(cleartty_grapheme_decode(queued_state.graphemes, &queued_state.cells[row * 40u + col].codepoint, &text), CLEARTTY_OK);
        check_equal(text.scalars[0], (uint32_t)'e');
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "logical-replaced"), CLEARTTY_OK);
        check_equal(cleartty_termio_preedit(queued_termio, vstr_from_cstr(""), NULL, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_false(queued_state.has_preedit); check_false(queued_state.cursor_visible);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, after, sizeof(after), &length), CLEARTTY_OK); check_equal(after, "replaced");
    }
    it("hides preedit in history views and retains the prior model after a rejected update") {
        const uint8_t attrs[] = {0u}, bad[] = {6u}; size_t copied;
        char marker[] = "match-0";
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --search-lines"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "search-ready", &copied), CLEARTTY_OK);
        for (unsigned i = 0u; i < 5u; ++i) {
            marker[6] = (char)('0' + i);
            check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
            check_equal(wait_for_text(queued_termio, &queued_state, marker, &copied), CLEARTTY_OK);
        }
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_preedit(queued_termio, vstr_from_cstr("Q"), attrs, 1u, 1u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK); check_true(queued_state.has_preedit);
        check_equal(cleartty_termio_preedit(queued_termio, vstr_from_cstr("X"), bad, 1u, 0u), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_termio_scroll_view(queued_termio, 1), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK); check_false(queued_state.has_preedit);
        for (size_t i = 0u; i < (size_t)queued_state.rows * queued_state.cols; ++i)
            check_true((queued_state.cells[i].attrs & CLEARTTY_ATTR_UNDERLINE) == 0u);
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK); check_true(queued_state.has_preedit);
        bool found = false;
        for (size_t i = 0u; i < (size_t)queued_state.rows * queued_state.cols; ++i)
            if (queued_state.cells[i].codepoint == 'Q' && (queued_state.cells[i].attrs & CLEARTTY_ATTR_UNDERLINE) != 0u) found = true;
        check_true(found);
    }
    it("captures real ConPTY link snapshots and checks generation before stale coordinates") {
        bool current = false;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --link-picker"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "links-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_links_snapshot(queued_termio, &visible_links), CLEARTTY_OK);
        check_equal(visible_links->count, (size_t)2u);
        check_true(vstr_eq(visible_links->targets[1].uri, vstr_from_cstr("https://second.invalid/path")));
        check_equal(cleartty_termio_link_current(queued_termio, visible_links, 0u, &current), CLEARTTY_OK); check_true(current);
        check_equal(cleartty_termio_link_current(queued_termio, visible_links, 2u, &current), CLEARTTY_INVALID_ARGUMENT); check_true(current);
        check_equal(cleartty_termio_resize(queued_termio, 20u, 1u), CLEARTTY_OK);
        check_equal(cleartty_termio_link_current(queued_termio, visible_links, 1u, &current), CLEARTTY_OK); check_false(current);
        check_true(vstr_eq(visible_links->targets[0].uri, vstr_from_cstr("https://first.invalid/target")));
        check_equal(cleartty_termio_stop(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_links_snapshot(queued_termio, &visible_links), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_termio_link_current(queued_termio, visible_links, 0u, &current), CLEARTTY_INVALID_STATE); check_false(current);
    }
    it("copies ConPTY hyperlinks under lock and invalidates click generations on replacement and resize") {
        char uri[CLEARTTY_LINK_MAX_BYTES + 1], small[2] = "x";
        size_t length, copied;
        uint64_t generation, changed;
        uint32_t before_row, before_col;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --hyperlinks"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "LINK", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 0u, 0u, uri, sizeof(uri), &length, &generation), CLEARTTY_OK);
        check_equal(uri, "https://example.invalid/a?x=1&y=2");
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 0u, 0u, small, sizeof(small), &length, &changed), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(small, "x"); check_equal(changed, generation);
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 2u, 1u, uri, sizeof(uri), &length, &changed), CLEARTTY_OK);
        check_equal(uri, "https://wide.invalid/");
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 3u, 5u, uri, sizeof(uri), &length, &changed), CLEARTTY_OK);
        check_equal(uri, "https://plain.invalid/p?q=1&v=2");
        check_equal(cleartty_termio_cursor(queued_termio, &before_row, &before_col), CLEARTTY_OK);
        check_equal(cleartty_termio_resize(queued_termio, 70u, 20u), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 0u, 0u, uri, sizeof(uri), &length, &changed), CLEARTTY_OK);
        if (length == 0u) {
            char visible[4096]; size_t bytes; uint32_t row, col;
            cleartty_history_info history;
            check_equal(cleartty_termio_copy_text(queued_termio, visible, sizeof(visible), &bytes), CLEARTTY_OK);
            check_equal(cleartty_termio_cursor(queued_termio, &row, &col), CLEARTTY_OK);
            check_equal(cleartty_termio_history_info(queued_termio, &history), CLEARTTY_OK);
            info("Resized fixture: before=%u,%u cursor=%u,%u history=%u view=%u text=[%s]",
                before_row, before_col, row, col, history.retained_rows, history.view_offset, visible);
        }
        check_equal(uri, "https://example.invalid/a?x=1&y=2"); check_true(changed > generation);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 20u, 70u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "NEXT", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 0u, 0u, uri, sizeof(uri), &length, &changed), CLEARTTY_OK);
        check_equal(uri, "https://replacement.invalid/"); check_true(changed > generation);
        generation = changed; length = 99u;
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 99u, 0u, small, sizeof(small), &length, &changed), CLEARTTY_INVALID_ARGUMENT);
        check_equal(changed, generation); check_equal(length, (size_t)99u); check_equal(small, "x");
    }

    it("waits on multiple retained damage sources and rejects duplicate admission") {
        cleartty_termio *sources[2];
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &wait_other), CLEARTTY_OK);
        sources[0] = queued_termio; sources[1] = wait_other;
        check_equal(cleartty_termio_wake(wait_other), CLEARTTY_OK);
        check_equal(cleartty_termio_wait_any_damage(sources, 2u, 1000u), CLEARTTY_OK);
        sources[1] = queued_termio;
        check_equal(cleartty_termio_wait_any_damage(sources, 2u, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_wait_any_damage(sources, 0u, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_wait_any_damage(sources, 65u, 0u), CLEARTTY_INVALID_ARGUMENT);
        sources[1] = NULL;
        check_equal(cleartty_termio_wait_any_damage(sources, 2u, 0u), CLEARTTY_INVALID_ARGUMENT);
    }

    it("copies and finds a real ConPTY soft-wrapped URL as one logical line") {
        const char target[] = "https://example.invalid/this/path/continues/across/multiple/terminal/rows?x=1&y=2";
        const char full[] = "prefix https://example.invalid/this/path/continues/across/multiple/terminal/rows?x=1&y=2\r\nhard-boundary";
        char text[256]; size_t length, copied; uint64_t generation;
        cleartty_search_match match; cleartty_selection selection;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --logical-text"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "logical-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, full);
        check_equal(cleartty_termio_copy_hyperlink(queued_termio, 2u, 3u, text, sizeof(text), &length, &generation), CLEARTTY_OK);
        check_equal(text, target);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr(target), false, true, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0)); check_equal(match.first_col, UINT32_C(7));
        check_equal(match.last_row, UINT32_C(2)); check_equal(match.last_col, UINT32_C(7));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, target);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.cells[7].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[40].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[87].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[88].background, UINT32_C(0x000000ff));
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("y=2 hard"), false, true, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "logical-replaced"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK); check_false(selection.active);
    }

    it("finds TRE expressions across real ConPTY soft rows and preserves hits on invalid patterns") {
        static const char target[] = "https://example.invalid/this/path/continues/across/multiple/terminal/rows?x=1&y=2";
        static const char expression[] = "https://example[.]invalid/.*[?]x=[0-9]&y=[0-9]";
        char text[256]; size_t length;
        cleartty_search_match match; cleartty_selection before, after; cleartty_history_info old_view, new_view;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --logical-text"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "logical-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr(expression), false, true, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(cleartty_termio_find_regex(queued_termio, vstr_from_cstr(expression), false, true, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.first_col, UINT32_C(7));
        check_equal(match.row, UINT32_C(0)); check_equal(match.last_row, UINT32_C(2));
        check_equal(match.last_col, UINT32_C(7));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, target);
        check_equal(cleartty_termio_find_regex(queued_termio, vstr_from_cstr(expression), false, false, &match), CLEARTTY_OK);
        check_true(match.found); check_true(match.wrapped);
        check_equal(cleartty_termio_selection_get(queued_termio, &before), CLEARTTY_OK);
        check_equal(cleartty_termio_history_info(queued_termio, &old_view), CLEARTTY_OK);
        cleartty_search_match previous = match;
        check_equal(cleartty_termio_find_regex(queued_termio, vstr_from_cstr("["), false, true, &match), CLEARTTY_INVALID_DATA);
        check_equal(match.row, previous.row); check_equal(match.last_row, previous.last_row);
        check_true(match.wrapped);
        check_equal(cleartty_termio_find_regex(queued_termio, vstr_from_cstr("\xed\xa0\x80"), false, true, &match), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_termio_find_regex(queued_termio, vstr_from_cstr("^"), false, true, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(cleartty_termio_selection_get(queued_termio, &after), CLEARTTY_OK);
        check_true(after.active); check_equal(after.first_col, before.first_col); check_equal(after.last_row, before.last_row);
        check_equal(cleartty_termio_history_info(queued_termio, &new_view), CLEARTTY_OK);
        check_equal(new_view.view_offset, old_view.view_offset);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, target);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "logical-replaced"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &after), CLEARTTY_OK); check_false(after.active);
        check_equal(cleartty_termio_stop(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_find_regex(queued_termio, vstr_from_cstr("x"), false, true, &match), CLEARTTY_INVALID_STATE);
    }

    it("finds history and Unicode matches and publishes whole-cell selection snapshots") {
        static const char chinese[] = "\xe4\xb8\xad\xe6\x96\x87";
        size_t copied, length;
        unsigned index;
        char marker[] = "match-0", selected[64];
        cleartty_search_match match, previous;
        cleartty_history_info history;
        cleartty_selection selection;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --search-lines"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "search-ready", &copied), CLEARTTY_OK);
        for (index = 0u; index < 5u; ++index) {
            marker[6] = (char)('0' + index);
            check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
            check_equal(wait_for_text(queued_termio, &queued_state, marker, &copied), CLEARTTY_OK);
        }
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("match-0"), false, true, &match), CLEARTTY_OK);
        check_true(match.found); check_true(match.wrapped);
        check_equal(cleartty_termio_history_info(queued_termio, &history), CLEARTTY_OK);
        check_true(history.view_offset > 0u);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active); check_equal(selection.first_row, UINT32_C(0));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, selected, sizeof(selected), &length), CLEARTTY_OK);
        check_equal(selected, "match-0");
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_true(copied > 0u);
        check_equal(queued_state.cells[0].background, UINT32_C(0x264f78ff));
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr(chinese), false, true, &match), CLEARTTY_OK);
        check_equal(match.first_col, UINT32_C(8)); check_equal(match.last_col, UINT32_C(11));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, selected, sizeof(selected), &length), CLEARTTY_OK);
        check_equal(selected, chinese);
        previous = match;
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr(chinese), false, false, &match), CLEARTTY_OK);
        check_true(match.row > previous.row); check_false(match.wrapped);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr(chinese), true, false, &match), CLEARTTY_OK);
        check_equal(match.row, previous.row);
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("match-4"), false, false, &match), CLEARTTY_OK);
        check_true(match.found);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "search-replaced", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, selected, sizeof(selected), &length), CLEARTTY_OK);
        check_equal(selected, "match-4");
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("search-replaced"), false, false, &match), CLEARTTY_OK);
        check_true(match.found);
        check_equal(cleartty_termio_resize(queued_termio, 42u, 5u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
    }

    it("preserves the viewport selection and caller result on invalid or absent search text") {
        size_t copied;
        cleartty_search_match match = {99u, 0u, 0u, true, true, 0u};
        cleartty_selection before, after;
        cleartty_history_info history_before, history_after;
        char excessive[CLEARTTY_SEARCH_MAX_CODEPOINTS + 2];
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 4u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &before), CLEARTTY_OK);
        check_equal(cleartty_termio_history_info(queued_termio, &history_before), CLEARTTY_OK);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("\xed\xa0\x80"), false, true, &match), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("a\nb"), false, true, &match), CLEARTTY_INVALID_DATA);
        memset(excessive, 'x', sizeof(excessive) - 1u); excessive[sizeof(excessive) - 1u] = '\0';
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr(excessive), false, true, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(match.row, UINT32_C(99)); check_true(match.found);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("absent-token"), false, true, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(cleartty_termio_selection_get(queued_termio, &after), CLEARTTY_OK);
        check_equal(after.first_col, before.first_col); check_equal(after.last_col, before.last_col);
        check_true(after.active);
        check_equal(cleartty_termio_history_info(queued_termio, &history_after), CLEARTTY_OK);
        check_equal(history_after.view_offset, history_before.view_offset);
        check_equal(cleartty_termio_stop(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("x"), false, true, &match), CLEARTTY_INVALID_STATE);
    }

    it("copies complete Unicode titles transactionally and retains them through resize") {
        char title[CLEARTTY_VT_MAX_TITLE_BYTES + 1], short_title[2] = "x";
        size_t copied, length, short_length;
        uint64_t generation, short_generation;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --titles"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "title-one-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_title(queued_termio, title, sizeof(title), &length, &generation), CLEARTTY_OK);
        check_equal(title, "cleartty-title-\xe4\xb8\xad\xe6\x96\x87");
        check_true(generation > 0u);
        check_equal(cleartty_termio_copy_title(queued_termio, short_title, sizeof(short_title),
            &short_length, &short_generation), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(short_title, "x"); check_equal(short_length, length); check_equal(short_generation, generation);
        check_equal(cleartty_termio_resize(queued_termio, 50u, 9u), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_title(queued_termio, title, sizeof(title), &short_length, &short_generation), CLEARTTY_OK);
        check_equal(short_generation, generation); check_equal(short_length, length);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 9u, 50u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "title-two-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_title(queued_termio, title, sizeof(title), &length, &short_generation), CLEARTTY_OK);
        check_equal(title, "title-two-\xf0\x9f\x98\x80"); check_true(short_generation > generation);
        check_equal(cleartty_termio_copy_title(NULL, short_title, sizeof(short_title), &length, &generation), CLEARTTY_INVALID_ARGUMENT);
        check_equal(short_title, "x");
    }

    it("parses ConPTY output and publishes bounded render snapshots") {
        static const char input[] = "marker\r";
        cleartty_termio *termio = NULL;
        cleartty_render_state state;
        cleartty_status status = cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &termio);
        size_t written = 0u;
        size_t copied = 0u;

        check_equal(status, CLEARTTY_OK);
        check_not_null(termio);
        if (status != CLEARTTY_OK || termio == NULL) return;
        status = cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u);
        check_equal(status, CLEARTTY_OK);
        if (status != CLEARTTY_OK) {
            cleartty_termio_destroy(termio);
            return;
        }

        check_equal(wait_for_text(termio, &state, "cleartty-ready", &copied),
                    CLEARTTY_OK);
        check_true(copied > 0u);

        check_equal(cleartty_termio_write(termio, (const uint8_t *)input,
                                     sizeof(input) - 1u, &written), CLEARTTY_OK);
        check_equal(written, sizeof(input) - 1u);
        check_equal(wait_for_text(termio, &state, "cleartty-write:marker",
                                  &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_last_status(termio), CLEARTTY_OK);
        check_equal(cleartty_termio_stop(termio), CLEARTTY_OK);
        check_equal(cleartty_termio_stop(termio), CLEARTTY_OK);

        cleartty_render_state_destroy(&state);
        cleartty_termio_destroy(termio);
    }

    it("sends queued input on its writer and rejects mixed producer modes") {
        static const uint8_t input[] = "marker\r";
        size_t copied = 0u, written = 0u;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state,
                                   "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, input,
                                               sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(cleartty_termio_write(queued_termio, input, sizeof(input) - 1u,
                                      &written), CLEARTTY_INVALID_STATE);
        check_equal(wait_for_text(queued_termio, &queued_state,
                                   "cleartty-write:marker", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_stop(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, input,
                                               sizeof(input) - 1u), CLEARTTY_INVALID_STATE);
    }

    it("rejects oversized input before copying and can stop while idle") {
        uint8_t byte = 0u;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, &byte, 65537u),
                    CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_termio_stop(queued_termio), CLEARTTY_OK);
    }

    it("reflows real ConPTY text through width changes and keeps subsequent output at its mapped cursor") {
        static const uint8_t next[] = "n";
        char text[512]; size_t length;
        uint32_t row, col;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --reflow-text"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "reflow-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_resize(queued_termio, 20u, 4u), CLEARTTY_OK);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 20u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "reflow-small"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ABCDEFGHIJKLMNOPQRST\r\nUVWXYZabcdefghijklmn\r\nopqrstuvwxyz01234567\r\n89");
        check_equal(cleartty_termio_cursor(queued_termio, &row, &col), CLEARTTY_OK);
        check_equal(row, UINT32_C(3)); check_equal(col, UINT32_C(2));
        check_equal(cleartty_termio_resize(queued_termio, 40u, 4u), CLEARTTY_OK);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "reflow-large"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmn\r\nopqrstuvwxyz0123456789");
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "reflow-appended"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmn\r\nopqrstuvwxyz0123456789!");
    }

    it("retains displaced ConPTY rows across height changes and restores cursor output after growth") {
        static const uint8_t next[] = "n";
        char text[256]; size_t length;
        uint32_t row, col;
        cleartty_selection selection;
        cleartty_history_info history;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --height-text"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "height-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 3u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_resize(queued_termio, 40u, 2u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK); check_false(selection.active);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 2u, 40u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "height-small"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "height-C\r\nheight-D");
        check_equal(cleartty_termio_history_info(queued_termio, &history), CLEARTTY_OK); check_true(history.retained_rows >= 2u);
        check_equal(cleartty_termio_scroll_view(queued_termio, 2), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "height-A\r\nheight-B");
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_resize(queued_termio, 40u, 4u), CLEARTTY_OK);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "height-large"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "height-C\r\nheight-D");
        check_equal(cleartty_termio_cursor(queued_termio, &row, &col), CLEARTTY_OK);
        check_equal(row, UINT32_C(1)); check_equal(col, UINT32_C(8));
        check_equal(cleartty_termio_scroll_view(queued_termio, 2), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "height-A\r\nheight-B\r\nheight-C\r\nheight-D");
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "height-appended"), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "height-C\r\nheight-D!");
    }

    it("resizes the screen and ConPTY while retaining the visible intersection") {
        uint32_t rows = 0u, cols = 0u;
        size_t copied = 0u;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state,
                                   "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_resize(queued_termio, 100u, 30u), CLEARTTY_OK);
        check_equal(cleartty_termio_dimensions(queued_termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(30));
        check_equal(cols, UINT32_C(100));
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, rows, cols), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state,
                                                 &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)30u);
        check_true(render_contains(&queued_state, "cleartty-ready"));
        check_equal(cleartty_termio_resize(queued_termio, 0u, 30u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_dimensions(queued_termio, &rows, &cols), CLEARTTY_OK);
        check_equal(cols, UINT32_C(100));
    }

    it("reads text and cursor without consuming damage from the renderer") {
        char text[4096];
        size_t length = 0u, copied = 0u;
        uint32_t row = 0u, col = 0u;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_wait_damage(queued_termio, 5000u), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(cleartty_termio_cursor(queued_termio, &row, &col), CLEARTTY_OK);
        check_true(row < 24u);
        check_true(col < 80u);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)24u);
    }

    it("selects and extends whole word and line units without requiring initial pointer movement") {
        size_t copied, length;
        char text[128];
        cleartty_selection selection;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 12u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-text"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 12u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "beta_gamma", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 2u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active); check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(4));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha");
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 9u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha beta_gamma");
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 9u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 2u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha beta_gamma");
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 3u, CLEARTTY_SELECT_LINE), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 2u, 6u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha beta_gamma, delta\r\n\xe4\xb8\xad\xe6\x96\x87\xef\xbc\x8c\xe6\xb5\x8b\xe8\xaf\x95  omega\r\nthird line");
    }

    it("keeps unit selection on invalid begin and cancels its drag after output or resize") {
        size_t copied;
        cleartty_selection selection;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 12u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-text"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 12u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "beta_gamma", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 9u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 9u, (cleartty_selection_unit)99), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 99u, 9u, CLEARTTY_SELECT_LINE), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 2u, false), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_equal(selection.first_col, UINT32_C(0)); check_equal(selection.last_col, UINT32_C(15));
        check_equal(cleartty_termio_resize(queued_termio, 70u, 12u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK); check_false(selection.active);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 2u, true), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 2u, CLEARTTY_SELECT_LINE), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"n", 1u), CLEARTTY_OK);
        cleartty_render_state_destroy(&queued_state); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 12u, 70u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "changed", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK); check_false(selection.active);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 2u, true), CLEARTTY_INVALID_STATE);
    }

    it("projects selection highlight and restores original styles when cleared") {
        size_t copied = 0u, length = 0u;
        char text[4096];
        cleartty_selection selection;
        bool cleared = false;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 7u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 0u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "cleartty");
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.cells[0].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[8].background, UINT32_C(0x000000ff));
        cleartty_render_state_mark_clean(&queued_state);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);
        check_equal(queued_state.cells[0].background, UINT32_C(0x264f78ff));
        check_false(cleartty_render_state_row_dirty(&queued_state, 0u));
        check_equal(cleartty_termio_selection_clear(queued_termio, &cleared), CLEARTTY_OK);
        check_true(cleared);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.cells[0].background, UINT32_C(0x000000ff));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_contains(text, "cleartty-ready");
    }

    it("handles click, capture loss, rejected extents and resize cancellation") {
        size_t copied = 0u;
        cleartty_selection selection;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 0u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 4u, false), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 24u, 4u, false), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_selection_end(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 5u, true), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(selection.last_col, UINT32_C(4));
        check_equal(cleartty_termio_resize(queued_termio, 100u, 30u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
    }

    it("retains completed selection and search hits through unrelated output and offscreen movement") {
        static const uint8_t next[] = "n";
        cleartty_selection selection;
        cleartty_search_match match;
        char text[128]; size_t length;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-rows"), 2u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-zero"), CLEARTTY_OK);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("alpha"), false, true, &match), CLEARTTY_OK);
        check_true(match.found);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-one"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(selection.first_row, UINT32_C(0));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha");
        check_equal(queued_state.cells[0].background, UINT32_C(0x264f78ff));
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-two"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(queued_state.cells[0].background, UINT32_C(0x000000ff));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha");
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alpha");
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_find(queued_termio, vstr_from_cstr("a"), false, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, UINT32_C(0));
        check_equal(match.first_col, UINT32_C(4)); /* Hidden logical origin stays alpha[0]. */
    }

    it("follows all completed selected rows during scrolling and rejects an edited interior row") {
        static const uint8_t next[] = "n";
        cleartty_selection selection;
        char text[256]; size_t length;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-rows"), 2u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-zero"), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-one"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin(queued_termio, 1u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 3u, 8u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-two"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(selection.first_row, UINT32_C(0)); check_equal(selection.last_row, UINT32_C(2));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "middle row\r\nomega end\r\nphase-one");
        check_equal(queued_state.cells[0].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[120].background, UINT32_C(0x000000ff));
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-three"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(queued_state.cells[0].background, UINT32_C(0x000000ff));
        check_equal(queued_state.cells[80].background, UINT32_C(0x000000ff));
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 1u, 4u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-four"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active); /* Projection keeps the surviving row. */
        check_equal(selection.first_row, UINT32_C(0)); check_equal(selection.last_row, UINT32_C(0));
        check_equal(queued_state.cells[0].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[5].background, UINT32_C(0x000000ff));
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "middle row\r\nchang");
    }

    it("projects rectangular wide cells and copies the exact box through TermIO") {
        cleartty_selection selection; size_t length, copied; char text[128];
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-text"), 2u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "selection-ready"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 2u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 1u, 1u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.rectangular);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "lp\r\n\xe4\xb8\xad\xe6\x96\x87");
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_equal(queued_state.cells[0].background, UINT32_C(0x000000ff));
        check_equal(queued_state.cells[1].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[2].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[3].background, UINT32_C(0x000000ff));
        for (unsigned col = 0u; col < 4u; ++col)
            check_equal(queued_state.cells[40u + col].background, UINT32_C(0x264f78ff));
        check_equal(queued_state.cells[44].background, UINT32_C(0x000000ff));
    }

    it("extends a rectangle atomically across history boundaries and preserves hidden rows on copy") {
        const uint8_t next[] = "n";
        bool dragging = true; cleartty_history_info before, after;
        cleartty_selection selection; size_t length; char text[128];
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-rows"), 2u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-zero"), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-one"), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-two"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 3u, 2u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(cleartty_termio_history_info(queued_termio, &before), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_drag(queued_termio, INT64_MAX, 4u, 0u, false, &dragging), CLEARTTY_INVALID_ARGUMENT);
        check_true(dragging);
        check_equal(cleartty_termio_history_info(queued_termio, &after), CLEARTTY_OK);
        check_equal(after.view_offset, before.view_offset);
        check_equal(cleartty_termio_selection_drag(queued_termio, INT64_MAX, 0u, 0u, false, &dragging), CLEARTTY_OK);
        check_true(dragging);
        check_equal(cleartty_termio_selection_drag(queued_termio, 1, 0u, 0u, true, &dragging), CLEARTTY_OK);
        check_false(dragging);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alp\r\nmid\r\nome\r\npha\r\npha");
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.rectangular); check_equal(selection.last_row, UINT32_C(3));
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alp\r\nmid\r\nome\r\npha\r\npha");
        check_equal(cleartty_termio_selection_drag(queued_termio, 1, 0u, 0u, false, &dragging), CLEARTTY_OK);
        check_false(dragging);
        check_equal(cleartty_termio_history_info(queued_termio, &after), CLEARTTY_OK);
        check_equal(after.view_offset, UINT32_C(0));
    }

    it("keeps a pinned history selection until its row is evicted and cancels on bank changes") {
        static const uint8_t next[] = "n";
        cleartty_selection selection;
        char text[128]; size_t length;
        unsigned index;
        const char *const stages[] = {"rows-one", "rows-two", "rows-three", "rows-four", "rows-five"};
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-rows"), 2u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-zero"), CLEARTTY_OK);
        for (index = 0u; index < 2u; ++index) {
            check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
            check_equal(wait_for_rows_stage(queued_termio, &queued_state, stages[index]), CLEARTTY_OK);
        }
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(queued_termio), CLEARTTY_OK);
        for (; index < 5u; ++index) {
            check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
            check_equal(wait_for_rows_stage(queued_termio, &queued_state, stages[index]), CLEARTTY_OK);
            check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
            check_equal(selection.active, index < 4u);
            if (index < 4u) {
                check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
                check_equal(text, "alpha");
            }
        }
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 0u, CLEARTTY_SELECT_LINE), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-six"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK); check_false(selection.active);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, 0u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-seven"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK); check_false(selection.active);
    }

    it("admits a completed selection across the maximum viewport height and invalidates interior edits") {
        static const uint8_t next[] = "n";
        cleartty_selection selection;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, CLEARTTY_MAX_SCREEN_ROWS,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --selection-rows"), 0u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, CLEARTTY_MAX_SCREEN_ROWS, 40u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-zero"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin_unit(queued_termio, CLEARTTY_MAX_SCREEN_ROWS - 1u, 0u,
            CLEARTTY_SELECT_LINE), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 0u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_true(selection.active);
        check_equal(selection.first_row, UINT32_C(0));
        check_equal(selection.last_row, (uint32_t)CLEARTTY_MAX_SCREEN_ROWS - 1u);
        check_equal(cleartty_termio_enqueue_input(queued_termio, next, sizeof(next) - 1u), CLEARTTY_OK);
        check_equal(wait_for_rows_stage(queued_termio, &queued_state, "rows-one"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
    }

    it("cancels an in-progress selection when parser output changes the contents") {
        static const uint8_t input[] = "marker\r";
        size_t copied = 0u;
        cleartty_selection selection;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 24u, 80u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 4u, false), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-write:marker", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 5u, true), CLEARTTY_INVALID_STATE);
        bool dragging = true;
        check_equal(cleartty_termio_selection_drag(queued_termio, 1, 0u, 5u, false, &dragging), CLEARTTY_OK);
        check_false(dragging); /* GUI observes normal parser cancellation. */
        check_equal(queued_state.cells[0].background, UINT32_C(0x000000ff));
    }

    it("isolates alternate ConPTY output, selection and history across resize") {
        static const uint8_t input[] = "next\r";
        size_t copied = 0u, length = 0u;
        cleartty_history_info info;
        cleartty_selection selection;
        char text[4096];
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 6u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --alternate"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 6u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 4u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "alternate-ready", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_false(render_contains(&queued_state, "cleartty-ready"));
        check_equal(cleartty_termio_history_info(queued_termio, &info), CLEARTTY_OK);
        check_equal(info.retained_rows, UINT32_C(0));
        check_equal(info.capacity, UINT32_C(0));
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "alternate-ready");
        check_equal(cleartty_termio_resize(queued_termio, 50u, 8u), CLEARTTY_OK);
        cleartty_render_state_destroy(&queued_state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 50u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_true(render_contains(&queued_state, "alternate-ready"));
        check_equal(cleartty_termio_enqueue_input(queued_termio, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "primary-restored", &copied), CLEARTTY_OK);
        check_true(render_contains(&queued_state, "cleartty-ready"));
        check_false(render_contains(&queued_state, "alternate-ready"));
        check_equal(cleartty_termio_history_info(queued_termio, &info), CLEARTTY_OK);
        check_equal(info.capacity, UINT32_C(32));
    }

    it("frames a complete paste and follows application cursor modes from real ConPTY output") {
        static const uint8_t text[] = "typed", paste[] = "A\rB\xe4\xb8\xad";
        uint8_t byte = 0u;
        cleartty_vt_input_modes modes;
        size_t copied;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --input-modes"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "modes-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_input_modes(queued_termio, &modes), CLEARTTY_OK);
        check_true(modes.application_cursor);
        check_true(modes.bracketed_paste);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, &byte, 65525u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, NULL, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"\x1bOA", 3u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, paste, sizeof(paste) - 1u), CLEARTTY_OK);
        {
            cleartty_status status = wait_for_text(queued_termio, &queued_state, "normal-ready", &copied);
            if (status != CLEARTTY_OK) {
                char observed[512];
                size_t length;
                check_equal(cleartty_termio_copy_text(queued_termio, observed, sizeof(observed), &length), CLEARTTY_OK);
                capture(observed, "%s");
            }
            check_equal(status, CLEARTTY_OK);
        }
        check_equal(cleartty_termio_input_modes(queued_termio, &modes), CLEARTTY_OK);
        check_false(modes.application_cursor);
        check_false(modes.bracketed_paste);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"\x1b[A", 3u), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, (const uint8_t *)"plain", 5u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "input-modes-ok", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_stop(queued_termio), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, text, sizeof(text) - 1u), CLEARTTY_INVALID_STATE);
    }

    it("rejects paste on a synchronous-input session and validates mode snapshot outputs") {
        cleartty_vt_input_modes modes = {.application_cursor = true, .bracketed_paste = true};
        size_t copied, written;
        check_equal(cleartty_termio_input_modes(NULL, &modes), CLEARTTY_INVALID_ARGUMENT);
        check_true(modes.application_cursor && modes.bracketed_paste);
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_input_modes(queued_termio, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_write(queued_termio, NULL, 0u, &written), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, (const uint8_t *)"x", 1u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, NULL, 1u), CLEARTTY_INVALID_ARGUMENT);
    }

    it("admits the maximum framed paste and rejects one extra payload byte atomically") {
        static uint8_t payload[65524];
        size_t copied, index;
        for (index = 0u; index < sizeof(payload); ++index) payload[index] = 'x';
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --paste-capacity"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "capacity-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, payload, sizeof(payload)), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_termio_enqueue_paste(queued_termio, payload, sizeof(payload) - 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "capacity-ok", &copied), CLEARTTY_OK);
    }

    it("delivers encoded modified navigation and function keys through real ConPTY input") {
        static const struct { uint32_t key, mods; } keys[] = {
            {0x26u, CLEARTTY_MOD_SHIFT}, {0x28u, CLEARTTY_MOD_ALT}, {0x27u, CLEARTTY_MOD_CONTROL},
            {0x25u, CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_CONTROL}, {0x24u, CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL},
            {0x23u, CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL},
            {0x2du, CLEARTTY_MOD_SHIFT}, {0x2eu, CLEARTTY_MOD_ALT}, {0x21u, CLEARTTY_MOD_CONTROL},
            {0x22u, CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL},
            {0x70u, CLEARTTY_MOD_CONTROL}, {0x74u, CLEARTTY_MOD_SHIFT},
            {0x7bu, CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL}, {9u, CLEARTTY_MOD_SHIFT}
        };
        size_t copied, index;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --special-keys"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "special-ready", &copied), CLEARTTY_OK);
        for (index = 0u; index < sizeof(keys) / sizeof(keys[0]); ++index) {
            cleartty_key_sequence sequence;
            check_true(cleartty_input_special(keys[index].key, keys[index].mods, false, &sequence));
            check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)sequence.bytes,
                sequence.length), CLEARTTY_OK);
        }
        check_equal(wait_for_text(queued_termio, &queued_state, "special-ok", &copied), CLEARTTY_OK);
    }

    it("tracks application keypad mode and distinguishes keypad input from cursor input") {
        size_t copied;
        cleartty_vt_input_modes modes;
        cleartty_key_sequence sequence;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --keypad"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "keypad-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_input_modes(queued_termio, &modes), CLEARTTY_OK);
        check_true(modes.application_keypad);
        check_true(cleartty_input_keypad(0x26u, 0x48u, false, modes.application_keypad, false, &sequence));
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)sequence.bytes,
            sequence.length), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"\x1b[A", 3u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "keypad-normal", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_input_modes(queued_termio, &modes), CLEARTTY_OK);
        check_false(modes.application_keypad);
        check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"\x1b[A", 3u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "keypad-ok", &copied), CLEARTTY_OK);
    }

    it("routes Kitty keyboard query replies alongside both GUI input producer modes") {
        unsigned synchronous;
        for (synchronous = 0u; synchronous < 2u; ++synchronous) {
            size_t copied, written;
            const cleartty_session_options options = {
                .cols = 40u, .rows = 8u, .cell_width = 8u, .cell_height = 16u,
                .command_line = vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --queries"),
                .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE,
                .colors = cleartty_terminal_colors_defaults(), .keyboard_protocol = true
            };
            check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &queued_termio), CLEARTTY_OK);
            check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
            {
                cleartty_status status = wait_for_text(queued_termio, &queued_state, "queries-ok", &copied);
                if (status != CLEARTTY_OK) {
                    char observed[512];
                    size_t length;
                    check_equal(cleartty_termio_copy_text(queued_termio, observed, sizeof(observed), &length), CLEARTTY_OK);
                    capture(observed, "%s");
                }
                check_equal(status, CLEARTTY_OK);
            }
            if (synchronous != 0u) {
                check_equal(cleartty_termio_write(queued_termio, (const uint8_t *)"typed", 5u, &written), CLEARTTY_OK);
                check_equal(written, (size_t)5u);
            } else check_equal(cleartty_termio_enqueue_input(queued_termio, (const uint8_t *)"typed", 5u), CLEARTTY_OK);
            check_equal(wait_for_text(queued_termio, &queued_state, "query-input-ok", &copied), CLEARTTY_OK);
            check_equal(cleartty_termio_last_status(queued_termio), CLEARTTY_OK);
            cleartty_termio_destroy(queued_termio);
            queued_termio = NULL;
            cleartty_render_state_destroy(&queued_state);
        }
    }

    it("copies a real ConPTY DEC frame as Unicode rather than source letters") {
        size_t copied, length;
        unsigned attempt;
        char text[128];
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --line-drawing"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 8u, 40u), CLEARTTY_OK);
        for (attempt = 0u; attempt < 8u; ++attempt) {
            check_equal(cleartty_termio_wait_damage(queued_termio, 1000u), CLEARTTY_OK);
            check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
            if (queued_state.cells[0].codepoint == 0x250cu && queued_state.cells[83].codepoint == 0x2518u) break;
        }
        check_true(attempt < 8u);
        check_equal(cleartty_termio_copy_text(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x80\xe2\x94\x90\r\n"
            "\xe2\x94\x82  \xe2\x94\x82\r\n\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80\xe2\x94\x98");
    }

    it("retains indexed and truecolor output from a real ConPTY child") {
        static const uint8_t input[] = "next\r";
        size_t copied = 0u;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --colors"), &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "truecolor", &copied), CLEARTTY_OK);
        check_true(render_contains(&queued_state, "indexed"));
        check_equal(queued_state.cells[0].foreground, UINT32_C(0xffaf00ff));
        check_equal(queued_state.cells[0].background, UINT32_C(0x0b1621ff));
        check_equal(queued_state.cells[40].foreground, UINT32_C(0x123456ff));
        check_equal(queued_state.cells[40].background, UINT32_C(0x0000ffff));
    }

    it("preserves full-line background colors from ConPTY") {
        static const uint8_t input[] = "next\r";
        size_t copied = 0u;
        uint32_t backgrounds[4];
        unsigned row;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --history-colors"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(queued_termio, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "history-0", &copied), CLEARTTY_OK);
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        for (row = 0u; row < 4u; ++row) backgrounds[row] = queued_state.cells[row * 40u + 39u].background;
        capture(backgrounds[0], "%u");
        capture(backgrounds[1], "%u");
        capture(backgrounds[2], "%u");
        capture(backgrounds[3], "%u");
        capture(queued_state.cells[80].background, "%u");
        check_equal(queued_state.cells[119].background, UINT32_C(0xcd3131ff));
    }

    it("browses and selects ConPTY history while keeping live output independent") {
        static const uint8_t input[] = "next\r";
        char marker[] = "history-0";
        char text[4096];
        cleartty_history_info info;
        cleartty_selection selection;
        size_t copied = 0u, length = 0u;
        unsigned index;
        check_equal(cleartty_termio_create_with_history(cleartty_heap_allocator(), 40u, 4u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --history"), 32u, &queued_termio), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &queued_state, 4u, 40u), CLEARTTY_OK);
        check_equal(wait_for_text(queued_termio, &queued_state, "cleartty-ready", &copied), CLEARTTY_OK);
        for (index = 0u; index < 5u; ++index) {
            marker[8] = (char)('0' + index);
            check_equal(cleartty_termio_enqueue_input(queued_termio, input, sizeof(input) - 1u), CLEARTTY_OK);
            check_equal(wait_for_text(queued_termio, &queued_state, marker, &copied), CLEARTTY_OK);
        }
        check_equal(settle_terminal(queued_termio, &queued_state), CLEARTTY_OK);
        check_equal(cleartty_termio_history_info(queued_termio, &info), CLEARTTY_OK);
        check_true(info.retained_rows > 0u && info.retained_rows <= 32u);
        check_equal(info.capacity, UINT32_C(32));
        check_equal(info.view_offset, UINT32_C(0));
        check_true(render_contains(&queued_state, "history-4"));
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_false(queued_state.cursor_visible);
        check_true(render_contains(&queued_state, "cleartty-ready"));
        check_equal(cleartty_termio_selection_begin(queued_termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(queued_termio, 0u, 7u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(queued_termio, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "cleartty");
        check_equal(cleartty_termio_scroll_view(queued_termio, -1), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(queued_termio, &selection), CLEARTTY_OK);
        check_false(selection.active);
        check_equal(cleartty_termio_scroll_view(queued_termio, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(queued_termio, &queued_state, &copied), CLEARTTY_OK);
        check_true(queued_state.cursor_visible);
        check_true(render_contains(&queued_state, "history-4"));
    }
}
