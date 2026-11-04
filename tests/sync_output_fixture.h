#ifndef CLEARTTY_TEST_SYNC_OUTPUT_FIXTURE_H
#define CLEARTTY_TEST_SYNC_OUTPUT_FIXTURE_H
#include <cleartty/termio.h>
#include <windows.h>
#include <string.h>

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
