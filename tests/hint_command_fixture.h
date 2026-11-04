#ifndef CLEARTTY_TEST_HINT_COMMAND_FIXTURE_H
#define CLEARTTY_TEST_HINT_COMMAND_FIXTURE_H
/* Formal detached-command handshake. Parent owns named objects; child borrows
 * by explicit names, reports PID/result, waits for release, then exits. */
typedef struct hint_command_observation { DWORD pid, result; } hint_command_observation;
#endif
