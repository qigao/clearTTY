#ifndef CLEARTTY_QUICK_TERMINAL_H
#define CLEARTTY_QUICK_TERMINAL_H
#include <cleartty/config.h>
#include <cleartty/input.h>

enum { CLEARTTY_QUICK_TOGGLE, CLEARTTY_QUICK_SHOW, CLEARTTY_QUICK_HIDE, CLEARTTY_QUICK_KEY_COUNT };
/* Parse three startup chords without allocation or retained views. Absent/none
 * disables a slot. Requires Ctrl/Alt/Super, optional Shift; Prefix/F12 and equal
 * chords reject. No global registration or window mutation. Invalid args/views
 * -> INVALID_ARGUMENT, outputs unchanged. Invalid/duplicate chord -> INVALID_DATA
 * and static qualified field name; keys unchanged. Success copies all slots,
 * leaves field unchanged. Sources may retire immediately after return.
 * Example: quick_keys(&config.quick_terminal,keys,&field) before OS admission. */
cleartty_status cleartty_quick_keys(const cleartty_quick_terminal_config *config,
    cleartty_key_chord keys[CLEARTTY_QUICK_KEY_COUNT], vstr *field);
#endif
