#include "drop_native_fixture.h"
typedef struct startup_drop_switch { win32_app *app; bool switched; cleartty_status status; } startup_drop_switch;
static cmeta_status startup_drop_before(void *context,const cleartty_action_request *request,bool *proceed) {
    startup_drop_switch *state=context; *proceed=true;
    if (request->action==CLEARTTY_ACTION_PASTE && !state->switched) {
        state->switched=true; state->status=app_select_tab(state->app,1u);
        if (state->status!=CLEARTTY_OK) return CMETA_CALLBACK_ERROR;
    }
    return CMETA_OK;
}
static cleartty_status startup_drop_send(win32_app *app,const wchar_t *const *paths,size_t count) {
    HDROP drop=drop_fixture_make(paths,count);
    if (drop==NULL) return CLEARTTY_OUT_OF_MEMORY;
    /* SendMessage transfers this handle to production WM_DROPFILES. */
    (void)SendMessageW(app->window,WM_DROPFILES,(WPARAM)drop,0);
    return app->drop_status;
}
