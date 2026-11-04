#include <cleartty/quick_terminal.h>
#include <tinytest.h>

suite("quick-terminal chord admission") {
    it("copies explicit-length chords and keeps disabled slots empty") {
        char text[] = {'C','t','r','l','+','X','!'};
        gty_quick_terminal_config config = {.toggle_key=vstr_from_buf(text,6u),.show_key=vstr_from_cstr("none")};
        gty_key_chord keys[GTY_QUICK_KEY_COUNT]; vstr field = vstr_from_cstr("unchanged");
        check_equal(gty_quick_keys(&config,keys,&field),GTY_OK); text[5] = 'Y';
        check_equal(keys[0].key,(uint32_t)'X'); check_equal(keys[0].mods,(uint32_t)GTY_MOD_CONTROL);
        check_equal(keys[1].key,0u); check_equal(keys[2].key,0u);
        check_true(vstr_eq(field,vstr_from_cstr("unchanged")) != 0);
    }
    it("rejects malformed reserved duplicate and non-global chords without publishing a partial plan") {
        const char *bad[] = {"A","Shift+A","Ctrl+F12","Prefix+Ctrl+A","ctrl+A","Ctrl+","NONE"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            gty_quick_terminal_config config = {.toggle_key=vstr_from_cstr("Ctrl+Alt+F11"),.show_key=vstr_from_cstr(bad[i])};
            gty_key_chord keys[GTY_QUICK_KEY_COUNT] = {{99u,88u},{77u,66u},{55u,44u}}; vstr field = {0};
            check_equal(gty_quick_keys(&config,keys,&field),GTY_INVALID_DATA);
            check_true(vstr_eq(field,vstr_from_cstr("quick_terminal.show_key")) != 0);
            check_equal(keys[0].key,99u); check_equal(keys[1].mods,66u); check_equal(keys[2].key,55u);
        }
        gty_quick_terminal_config config = {.toggle_key=vstr_from_cstr("Alt+Ctrl+F11"),.hide_key=vstr_from_cstr("Ctrl+Alt+F11")};
        gty_key_chord keys[GTY_QUICK_KEY_COUNT] = {0}; vstr field = {0};
        check_equal(gty_quick_keys(&config,keys,&field),GTY_INVALID_DATA);
        check_true(vstr_eq(field,vstr_from_cstr("quick_terminal.hide_key")) != 0);
        check_equal(keys[0].key,0u);
    }
    it("checks pointers and all borrowed views before changing either output") {
        gty_quick_terminal_config config = {0}; gty_key_chord keys[GTY_QUICK_KEY_COUNT] = {{99u,88u}};
        vstr field = vstr_from_cstr("unchanged");
        check_equal(gty_quick_keys(NULL,keys,&field),GTY_INVALID_ARGUMENT);
        check_equal(gty_quick_keys(&config,NULL,&field),GTY_INVALID_ARGUMENT);
        check_equal(gty_quick_keys(&config,keys,NULL),GTY_INVALID_ARGUMENT);
        config.hide_key = (vstr){.data=NULL,.len=1u};
        check_equal(gty_quick_keys(&config,keys,&field),GTY_INVALID_ARGUMENT);
        check_equal(keys[0].key,99u); check_true(vstr_eq(field,vstr_from_cstr("unchanged")) != 0);
    }
}
