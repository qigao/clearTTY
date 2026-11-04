#include <cleartty/quick_terminal.h>

gty_status gty_quick_keys(const gty_quick_terminal_config *config,
    gty_key_chord keys[GTY_QUICK_KEY_COUNT], vstr *field) {
    if (config == NULL || keys == NULL || field == NULL) return GTY_INVALID_ARGUMENT;
    const vstr texts[] = {config->toggle_key,config->show_key,config->hide_key};
    static const char *const names[] = {"quick_terminal.toggle_key","quick_terminal.show_key","quick_terminal.hide_key"};
    gty_key_chord plan[GTY_QUICK_KEY_COUNT] = {0};
    for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i) if (!vstr_is_valid(texts[i])) return GTY_INVALID_ARGUMENT;
    for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i) {
        if (texts[i].len == 0u || vstr_eq(texts[i],vstr_from_cstr("none"))) continue;
        gty_status status = gty_input_parse_chord(texts[i],&plan[i]);
        if (status == GTY_OK && ((plan[i].mods & ~(uint32_t)(GTY_MOD_CONTROL|GTY_MOD_ALT|GTY_MOD_SHIFT|GTY_MOD_SUPER)) != 0u ||
            (plan[i].mods & (GTY_MOD_CONTROL|GTY_MOD_ALT|GTY_MOD_SUPER)) == 0u || plan[i].key == 0x7bu)) status = GTY_INVALID_DATA; /* Reserved F12. */
        for (unsigned j = 0u; status == GTY_OK && j < i; ++j)
            if (plan[j].key == plan[i].key && plan[j].mods == plan[i].mods) status = GTY_INVALID_DATA;
        if (status != GTY_OK) { *field = vstr_from_cstr(names[i]); return status; }
    }
    for (unsigned i = 0u; i < GTY_QUICK_KEY_COUNT; ++i) keys[i] = plan[i];
    return GTY_OK;
}
