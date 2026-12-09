#ifndef CLEARTTY_VT_PARSER_H
#define CLEARTTY_VT_PARSER_H

#include <cleartty/screen.h>
#include <cleartty/hyperlink.h>
#include <cleartty/osc52.h>
#include <stddef.h>
#include <stdint.h>

typedef enum cleartty_vt_state {
    CLEARTTY_VT_GROUND = 0, CLEARTTY_VT_ESCAPE, CLEARTTY_VT_CSI,
    CLEARTTY_VT_STRING, CLEARTTY_VT_STRING_ESCAPE, CLEARTTY_VT_ESCAPE_IGNORE, CLEARTTY_VT_CHARSET,
    CLEARTTY_VT_APC_START, CLEARTTY_VT_KITTY, CLEARTTY_VT_KITTY_ESCAPE
} cleartty_vt_state;

/* Bytes are borrowed for this synchronous callback only. Return a real failure
 * if the complete reply cannot be accepted; never reenter or mutate this parser. */
typedef cleartty_status (*cleartty_vt_reply_fn)(void *context, const uint8_t *bytes, size_t length);
enum { CLEARTTY_VT_MAX_TITLE_BYTES = 1024,
       CLEARTTY_VT_MAX_OSC_BYTES = 4 + CLEARTTY_OSC52_MAX_SELECTION_BYTES + CLEARTTY_OSC52_MAX_ENCODED_BYTES };
/* Complete validated UTF-8 title, no C0/C1 controls. Synchronous borrow only;
 * called for OSC 0/2, including an empty title. Same no-reentry/error contract
 * as the reply sink. The parser does not retain the callback's output. */
typedef cleartty_status (*cleartty_vt_title_fn)(void *context, const uint8_t *bytes, size_t length);

#include <cleartty/notification.h>
typedef struct cleartty_vt_parser {
    cleartty_screen *screen;
    cleartty_vt_state state;
    unsigned params[16];
    unsigned param_count;
    unsigned current_param;
    int have_param;
    /* Bit i: parameter i follows ':' / is omitted. Fixed 16-value CSI budget
     * includes subparameters. Only SGR interprets colon groups. */
    uint16_t subparam_mask;
    uint16_t missing_mask;
    uint32_t utf8_codepoint;
    uint32_t utf8_min;
    uint8_t utf8_remaining;
    bool string_is_osc;
    uint8_t csi_leader; /* Zero or one of ? < = >; never an independent mode bit. */
    bool keyboard_available; /* Immutable host capability; reset preserves it. */
    bool csi_invalid;
    bool feeding;
    void *reply_context;
    cleartty_vt_reply_fn reply;
    cleartty_status reply_status;
    uint8_t charset_target;
    uint8_t csi_intermediate; /* Zero, '!' (DECSTR), '$' (DECRQM), SP (DECSCUSR). */
    void *title_context;
    cleartty_vt_title_fn title;
    void *notification_context;
    cleartty_vt_notification_fn notification;
    cleartty_notification_policy notification_policy;
    uint64_t command_started_ms[2];
    bool command_running[2];
    void *clipboard_context;
    cleartty_vt_clipboard_fn clipboard;
    unsigned clipboard_permissions;
    void *image_source_context;
    cleartty_image_read_fn image_source;
    /* Bounded protocol staging. Invalid/overlong titles are ignored whole.
     * Invalid/full OSC 8 closes the active link, counts one rejection, and
     * subsequent characters remain plain. OOM propagates through feed. */
    uint8_t osc_bytes[CLEARTTY_VT_MAX_OSC_BYTES];
    size_t osc_length;
    bool osc_invalid;
    uint8_t image_command[4608]; /* Bounded control header + 4096 encoded bytes. */
    size_t image_length;
} cleartty_vt_parser;

cleartty_status cleartty_vt_parser_init(cleartty_vt_parser *parser, cleartty_screen *screen);
void cleartty_vt_parser_reset(cleartty_vt_parser *parser);
/* Bind/clear a borrowed sink while feed is quiescent. NULL/NULL clears it unless
 * keyboard availability was admitted (then clearing returns INVALID_STATE).
 * Without a sink queries are consumed with no reply. reset preserves the sink.
 * Context must outlive its binding; binding during feed returns INVALID_STATE.
 * reset is a no-op while feeding; neither API is safe for concurrent mutation. */
cleartty_status cleartty_vt_parser_set_reply(cleartty_vt_parser *parser, void *context, cleartty_vt_reply_fn reply);
/* Admit a host that supplies the full keyboard encoder before feeding PTY data.
 * Requires initialized/quiescent parser and a bound reply sink. INVALID_ARGUMENT
 * for NULL/uninitialized, INVALID_STATE for active feed or no sink. No callback,
 * allocation or retained borrow; idempotent and cannot be downgraded. Reset
 * preserves availability; RIS resets application flags, not host capability.
 * Once enabled set_reply cannot remove the sink. Example: set_reply(...);
 * enable_keyboard(&parser); feed(...). Frontends must not claim this until their
 * input/IME path handles all requested flags. */
cleartty_status cleartty_vt_parser_enable_keyboard(cleartty_vt_parser *parser);
/* Same binding/reset lifetime as set_reply. Unsupported OSCs, malformed UTF-8,
 * controls and titles exceeding 1024 bytes are ignored without invoking a sink. */
cleartty_status cleartty_vt_parser_set_title(cleartty_vt_parser *parser, void *context, cleartty_vt_title_fn title);
/* Quiescent synchronous binding, same lifetime/error/no-reentry as set_title.
 * Zero policy consumes notifications without external access. Enabled policy
 * without a sink rejects at binding. Reset preserves binding/policy and cancels
 * incomplete commands; RIS also cancels commands. Call advance_time with the
 * monotonic host clock BEFORE feed for accurate C->D duration. Two bank-local
 * command trackers survive resize/reflow with this parser. Repeated C does not
 * restart an OUTPUT command; A cancels, valid D completes once. Malformed OSCs
 * invoke no sink and commit nothing. Example: bind before starting PTY reader. */
cleartty_status cleartty_vt_parser_set_notification(cleartty_vt_parser *parser,cleartty_notification_policy policy,
    void *context,cleartty_vt_notification_fn sink);
/* Quiescent synchronous binding, like set_reply; READ/WRITE bits only. Reset
 * preserves both policy and sink. Zero permissions consume OSC52 without access
 * or reply. Enabled requests without a sink fail DEPENDENCY_ERROR. The sink must
 * copy retained request text before returning; no parser reentry. */
cleartty_status cleartty_vt_parser_set_clipboard(cleartty_vt_parser *parser, unsigned permissions,
    void *context, cleartty_vt_clipboard_fn sink);
/* Bind the external image reader before feed, with the same lifetime/reset and
 * no-reentry contract as set_reply. NULL/NULL clears it. External media without
 * a binding fail with DEPENDENCY_ERROR; direct images need no reader.
 * Example: cleartty_vt_parser_set_image_source(parser, owner, read_image_source). */
cleartty_status cleartty_vt_parser_set_image_source(cleartty_vt_parser *parser, void *context, cleartty_image_read_fn reader);
/* bytes are borrowed only for this synchronous call; partial UTF-8 state is retained.
 * Malformed UTF-8 and unsupported UTF-8-encoded C1 controls return INVALID_DATA
 * before insertion into the screen. Existing C0/DEL and 7-bit escape handling applies.
 * A sink failure stops after the failed query, returns its status and discards
 * the unprocessed suffix of this call. Earlier screen edits/replies stay committed;
 * do not retry the whole input. Recursive feed is rejected. */
cleartty_status cleartty_vt_parser_feed(cleartty_vt_parser *parser, const uint8_t *bytes, size_t length);

#endif
