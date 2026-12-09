#ifndef CLEARTTY_APP_OPTION_FIXTURE_H
#define CLEARTTY_APP_OPTION_FIXTURE_H
/* Consume ordinary formatting scratch even when selected admission fails.
 * Application owners always use the explicit process retained allocator. */
static inline cleartty_status app_fixture_option_take(stl_allocator allocator,tstr text,size_t maximum,cleartty_owned_bytes *out) {
    if (text==NULL) return CLEARTTY_OUT_OF_MEMORY;
    cleartty_status status=app_option_set(allocator,tstr_to_v(text),maximum,out);
    tstr_free(text); return status;
}
static inline uint64_t app_fixture_option_bytes(const win32_app *app) {
    const cleartty_owned_bytes *fields[]={&app->command,&app->config_path,&app->keybind_path,&app->startup_profile};
    uint64_t bytes=0u;
    for (size_t i=0u;i<sizeof(fields)/sizeof(*fields);++i)
        if (fields[i]->bytes.data!=NULL) bytes+=fields[i]->bytes.len+1u;
    return bytes;
}
#endif
