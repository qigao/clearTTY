#include "settings.h"
#include "../../common/owned_bytes_internal.h"
#include "../../platform/config_path_internal.h"
#include "../../platform/config_file_internal.h"
#include <cleartty/hint_command.h>

cleartty_status app_hint_rules_admit(stl_allocator allocator,const cleartty_config_source *source,vstr *rule_id) {
    if(rule_id==NULL) return CLEARTTY_INVALID_ARGUMENT;
    for(size_t i=0u;i<cleartty_config_hint_count(source);++i) {
        const cleartty_hint_rule *rule;cleartty_status status=cleartty_config_hint_at(source,i,&rule);
        if(status!=CLEARTTY_OK) return status;
        if(rule->action!=CLEARTTY_HINT_COMMAND) continue;
        status=cleartty_hint_command_admit(allocator,rule->config.executable);
        if(status!=CLEARTTY_OK) { *rule_id=rule->config.id;return status; }
    }
    return CLEARTTY_OK;
}

cleartty_status app_owned_path(stl_allocator allocator,vstr name,vstr owner,cleartty_owned_bytes *out) {
    return config_owned_path(allocator,name,owner,out);
}


cleartty_status app_config_reader(void *context, vstr parent, vstr name,
    size_t max_bytes, cleartty_config_file *out) {
    return native_config_read(context, parent, name, max_bytes, out);
}
