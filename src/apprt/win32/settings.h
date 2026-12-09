#ifndef CLEARTTY_APP_SETTINGS_H
#define CLEARTTY_APP_SETTINGS_H
#include "../font_config.h"

/* Required explicit owner for relative paths; no search. On failure out stays
 * empty. name/origin borrow only through return; output owns exact selected UTF8
 * bytes. Names and consumed relative origins reject embedded NUL/invalid UTF8;
 * paths<=MAX_PATH_BYTES. Absolute names do not consume origin contents.
 * Destroy through cleartty_owned_bytes_destroy before retiring allocator context. */
cleartty_status app_owned_path(stl_allocator allocator,vstr name,vstr owner,cleartty_owned_bytes *out);
/* Reader context is a borrowed complete stl_allocator, as config_load. */
cleartty_status app_config_reader(void *context, vstr parent, vstr name,
    size_t max_bytes, cleartty_config_file *out);
/* Validate every explicitly configured command executable before admitting
 * native startup/reload/restore. No launch. On error rule_id borrows source's
 * named rule; on success it is unchanged. Original native/allocation status
 * propagates; no disabled rule or alternate executable is published. */
cleartty_status app_hint_rules_admit(stl_allocator allocator,const cleartty_config_source *source,vstr *rule_id);
#endif
