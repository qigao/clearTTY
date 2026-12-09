#include <cleartty/quick_terminal.h>

cleartty_status cleartty_quick_keys(const cleartty_quick_terminal_config *config,
    cleartty_key_chord keys[CLEARTTY_QUICK_KEY_COUNT], vstr *field) {
    if (config == NULL || keys == NULL || field == NULL) return CLEARTTY_INVALID_ARGUMENT;
    const vstr texts[] = {config->toggle_key,config->show_key,config->hide_key};
    static const char *const names[] = {"quick_terminal.toggle_key","quick_terminal.show_key","quick_terminal.hide_key"};
    cleartty_key_chord plan[CLEARTTY_QUICK_KEY_COUNT] = {0};
    for (unsigned i = 0u; i < CLEARTTY_QUICK_KEY_COUNT; ++i) if (!vstr_is_valid(texts[i])) return CLEARTTY_INVALID_ARGUMENT;
    for (unsigned i = 0u; i < CLEARTTY_QUICK_KEY_COUNT; ++i) {
        if (texts[i].len == 0u || vstr_eq(texts[i],vstr_from_cstr("none"))) continue;
        cleartty_status status = cleartty_input_parse_chord(texts[i],&plan[i]);
        if (status == CLEARTTY_OK && ((plan[i].mods & ~(uint32_t)(CLEARTTY_MOD_CONTROL|CLEARTTY_MOD_ALT|CLEARTTY_MOD_SHIFT|CLEARTTY_MOD_SUPER)) != 0u ||
            (plan[i].mods & (CLEARTTY_MOD_CONTROL|CLEARTTY_MOD_ALT|CLEARTTY_MOD_SUPER)) == 0u || plan[i].key == 0x7bu)) status = CLEARTTY_INVALID_DATA; /* Reserved F12. */
        for (unsigned j = 0u; status == CLEARTTY_OK && j < i; ++j)
            if (plan[j].key == plan[i].key && plan[j].mods == plan[i].mods) status = CLEARTTY_INVALID_DATA;
        if (status != CLEARTTY_OK) { *field = vstr_from_cstr(names[i]); return status; }
    }
    for (unsigned i = 0u; i < CLEARTTY_QUICK_KEY_COUNT; ++i) keys[i] = plan[i];
    return CLEARTTY_OK;
}
