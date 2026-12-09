#include "settings.h"
#include "../../common/owned_bytes_internal.h"
#include "../../platform/config_path_internal.h"
#include "../../platform/win32/file_win32.h"
#include <cleartty/hint_command.h>
#include <file/fs.h>
#include <string.h>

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
    const stl_allocator *allocator = context;
    if (allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_owned_bytes path={0};
    cleartty_status status;
    if (parent.len!=0u) status=app_owned_path(*allocator,name,parent,&path);
    else {
        status=config_path_admit(name);
        if (status==CLEARTTY_OK) status=cleartty_owned_bytes_copy(*allocator,name,CLEARTTY_CONFIG_MAX_PATH_BYTES,&path);
    }
    if (status != CLEARTTY_OK) return status;
    win32_source source = {0};
    status = win32_read_source(*allocator, path.bytes.data, max_bytes, &source);
    cleartty_owned_bytes_destroy(&path);
    if (status == CLEARTTY_OK) {
        *out = (cleartty_config_file){source.path,source.text,source.device,source.object,source.object_high,source.allocator};
        source = (win32_source){0};
    }
    win32_source_destroy(&source);
    return status;
}

