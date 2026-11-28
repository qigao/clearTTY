#ifndef CLEARTTY_NOTIFICATION_H
#define CLEARTTY_NOTIFICATION_H
#include <cleartty/status.h>
#include <core/vstr.h>
#include <stdbool.h>
#include <stdint.h>

enum { GTY_NOTIFICATION_TITLE_UNITS=63, GTY_NOTIFICATION_BODY_UNITS=255,
    GTY_NOTIFICATION_TITLE_BYTES=252, GTY_NOTIFICATION_BODY_BYTES=1020,
    GTY_NOTIFICATION_QUEUE_SLOTS=32, GTY_NOTIFICATION_MAX_DURATION_MS=86400000 };
typedef enum gty_notification_mode {
    GTY_NOTIFICATION_NEVER, GTY_NOTIFICATION_UNFOCUSED, GTY_NOTIFICATION_ALWAYS
} gty_notification_mode;
typedef struct gty_notification_policy {
    bool desktop;
    gty_notification_mode command_finished;
    uint32_t command_min_duration_ms;
} gty_notification_policy;
typedef enum gty_notification_kind { GTY_NOTIFICATION_DESKTOP, GTY_NOTIFICATION_COMMAND } gty_notification_kind;
/* Complete value, no borrowed pointers. Title/body must be valid UTF-8 without
 * C0/C1 controls/NUL, fit their byte AND UTF-16-unit limits; body is nonempty
 * (Windows uses an empty native body to cancel a balloon).
 * Length excludes NUL. Command metadata is independent of its display text.
 * Queued copies retain the originating Session's immutable policy. */
typedef struct gty_notification {
    char title[GTY_NOTIFICATION_TITLE_BYTES+1],body[GTY_NOTIFICATION_BODY_BYTES+1];
    uint16_t title_length,body_length;
    gty_notification_kind kind;
    bool unfocused_only,exit_known;
    int64_t exit_status;
    uint64_t duration_ms;
} gty_notification;
bool gty_notification_policy_valid(const gty_notification_policy *policy);
/* Empty/never, unfocused, always (case-sensitive). Invalid data/argument
 * preserves out. Pure, no allocation. Empty is the documented disabled default. */
gty_status gty_notification_mode_parse(vstr text,gty_notification_mode *out);
bool gty_notification_valid(const gty_notification *value);
/* Complete OSC payload without ESC]/terminator. Supports9;<body> and
 *777;notify;<title>;<body>; body preserves remaining semicolons. OSC9;4 is
 * progress and rejects here. Other numeric ConEmu subcommands are not desktop
 * notification bodies. Malformed/overlong/control/empty-body text => INVALID_DATA,
 * invalid pointers/views => INVALID_ARGUMENT. Errors preserve out, no clipping,
 * allocation or retained input. OSC9's caption is the application's ClearTTY
 * identity. Example: decode("777;notify;Build;Done",&value). */
gty_status gty_notification_decode(vstr payload,gty_notification *out);
/* Construct bounded command-finished text using the existing formatter.
 * Policy must be enabled and duration admitted; otherwise INVALID_ARGUMENT.
 * Error preserves out. No allocation, callback or retained input. */
gty_status gty_notification_command(const gty_notification_policy *policy,
    uint64_t duration_ms,bool exit_known,int64_t exit_status,gty_notification *out);
/* Synchronous borrow while parser feeds; host copies before returning. No
 * reentry/binding mutation. Callback error propagates through feed; never retry
 * an event whose sink may already have committed its copy. */
typedef gty_status (*gty_vt_notification_fn)(void *context,const gty_notification *value);
#endif
