#ifndef CLEARTTY_NOTIFICATION_H
#define CLEARTTY_NOTIFICATION_H
#include <cleartty/status.h>
#include <core/vstr.h>
#include <stdbool.h>
#include <stdint.h>

enum { CLEARTTY_NOTIFICATION_TITLE_UNITS=63, CLEARTTY_NOTIFICATION_BODY_UNITS=255,
    CLEARTTY_NOTIFICATION_TITLE_BYTES=252, CLEARTTY_NOTIFICATION_BODY_BYTES=1020,
    CLEARTTY_NOTIFICATION_QUEUE_SLOTS=32, CLEARTTY_NOTIFICATION_MAX_DURATION_MS=86400000 };
typedef enum cleartty_notification_mode {
    CLEARTTY_NOTIFICATION_NEVER, CLEARTTY_NOTIFICATION_UNFOCUSED, CLEARTTY_NOTIFICATION_ALWAYS
} cleartty_notification_mode;
typedef struct cleartty_notification_policy {
    bool desktop;
    cleartty_notification_mode command_finished;
    uint32_t command_min_duration_ms;
} cleartty_notification_policy;
typedef enum cleartty_notification_kind { CLEARTTY_NOTIFICATION_DESKTOP, CLEARTTY_NOTIFICATION_COMMAND } cleartty_notification_kind;
/* Complete value, no borrowed pointers. Title/body must be valid UTF-8 without
 * C0/C1 controls/NUL, fit their byte AND UTF-16-unit limits; body is nonempty
 * (Windows uses an empty native body to cancel a balloon).
 * Length excludes NUL. Command metadata is independent of its display text.
 * Queued copies retain the originating Session's immutable policy. */
typedef struct cleartty_notification {
    char title[CLEARTTY_NOTIFICATION_TITLE_BYTES+1],body[CLEARTTY_NOTIFICATION_BODY_BYTES+1];
    uint16_t title_length,body_length;
    cleartty_notification_kind kind;
    bool unfocused_only,exit_known;
    int64_t exit_status;
    uint64_t duration_ms;
} cleartty_notification;
bool cleartty_notification_policy_valid(const cleartty_notification_policy *policy);
/* Empty/never, unfocused, always (case-sensitive). Invalid data/argument
 * preserves out. Pure, no allocation. Empty is the documented disabled default. */
cleartty_status cleartty_notification_mode_parse(vstr text,cleartty_notification_mode *out);
bool cleartty_notification_valid(const cleartty_notification *value);
/* Complete OSC payload without ESC]/terminator. Supports9;<body> and
 *777;notify;<title>;<body>; body preserves remaining semicolons. OSC9;4 is
 * progress and rejects here. Other numeric ConEmu subcommands are not desktop
 * notification bodies. Malformed/overlong/control/empty-body text => INVALID_DATA,
 * invalid pointers/views => INVALID_ARGUMENT. Errors preserve out, no clipping,
 * allocation or retained input. OSC9's caption is the application's ClearTTY
 * identity. Example: decode("777;notify;Build;Done",&value). */
cleartty_status cleartty_notification_decode(vstr payload,cleartty_notification *out);
/* Construct bounded command-finished text using the existing formatter.
 * Policy must be enabled and duration admitted; otherwise INVALID_ARGUMENT.
 * Error preserves out. No allocation, callback or retained input. */
cleartty_status cleartty_notification_command(const cleartty_notification_policy *policy,
    uint64_t duration_ms,bool exit_known,int64_t exit_status,cleartty_notification *out);
/* Synchronous borrow while parser feeds; host copies before returning. No
 * reentry/binding mutation. Callback error propagates through feed; never retry
 * an event whose sink may already have committed its copy. */
typedef cleartty_status (*cleartty_vt_notification_fn)(void *context,const cleartty_notification *value);
#endif
