#include "drop_native_fixture.h"
typedef struct startup_drop_switch { gty_app *app; bool switched; gty_status status; } startup_drop_switch;
static cmeta_status startup_drop_before(void *context,const gty_action_request *request,bool *proceed) {
    startup_drop_switch *state=context; *proceed=true;
    if (request->action==GTY_ACTION_PASTE && !state->switched) {
        state->switched=true; state->status=gty_app_select_tab(state->app,1u);
        if (state->status!=GTY_OK) return CMETA_CALLBACK_ERROR;
    }
    return CMETA_OK;
}
static gty_status startup_drop_send(gty_app *app,const wchar_t *const *paths,size_t count) {
    HDROP drop=drop_fixture_make(paths,count);
    if (drop==NULL) return GTY_OUT_OF_MEMORY;
    /* SendMessage transfers this handle to production WM_DROPFILES. */
    (void)SendMessageW(app->window,WM_DROPFILES,(WPARAM)drop,0);
    return app->drop_status;
}
