#ifndef CLEARTTY_TEST_TERMIO_OUTPUT_FIXTURE_H
#define CLEARTTY_TEST_TERMIO_OUTPUT_FIXTURE_H

/* Inject VT output at the native parser boundary for sequences the system
 * console host can consume. The real reader and renderer share this lock. */
static cleartty_status termio_fixture_feed_output(cleartty_termio *io, const char *text) {
    uint32_t delay;
    EnterCriticalSection(&io->terminal_lock);
    cleartty_status status = cleartty_terminal_advance_time(&io->terminal, GetTickCount64(), &delay);
    if (status == CLEARTTY_OK)
        status = cleartty_terminal_feed(&io->terminal, (const uint8_t *)text, strlen(text));
    LeaveCriticalSection(&io->terminal_lock);
    if (status == CLEARTTY_OK && !SetEvent(io->damage_event)) return CLEARTTY_DEPENDENCY_ERROR;
    return status;
}

#endif
