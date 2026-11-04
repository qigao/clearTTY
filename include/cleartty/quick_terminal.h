#ifndef CLEARTTY_QUICK_TERMINAL_H
#define CLEARTTY_QUICK_TERMINAL_H
#include <cleartty/config.h>
#include <cleartty/input.h>

enum { GTY_QUICK_TOGGLE, GTY_QUICK_SHOW, GTY_QUICK_HIDE, GTY_QUICK_KEY_COUNT };
/* Parse three startup chords without allocation or retained views. Absent/none
 * disables a slot. Requires Ctrl/Alt/Super, optional Shift; Prefix/F12 and equal
 * chords reject. No global registration or window mutation. Invalid args/views
 * -> INVALID_ARGUMENT, outputs unchanged. Invalid/duplicate chord -> INVALID_DATA
 * and static qualified field name; keys unchanged. Success copies all slots,
 * leaves field unchanged. Sources may retire immediately after return.
 * Example: quick_keys(&config.quick_terminal,keys,&field) before OS admission. */
gty_status gty_quick_keys(const gty_quick_terminal_config *config,
    gty_key_chord keys[GTY_QUICK_KEY_COUNT], vstr *field);
#endif
