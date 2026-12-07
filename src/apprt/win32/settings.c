#include "settings.h"
#include "../../common/owned_bytes_internal.h"
#include "../../platform/config_path_internal.h"
#include "../../platform/win32/file_win32.h"
#include <cleartty/hint_command.h>
#include <file/fs.h>
#include <string.h>

gty_status gty_app_hint_rules_admit(stl_allocator allocator,const gty_config_source *source,vstr *rule_id) {
    if(rule_id==NULL) return GTY_INVALID_ARGUMENT;
    for(size_t i=0u;i<gty_config_hint_count(source);++i) {
        const gty_hint_rule *rule;gty_status status=gty_config_hint_at(source,i,&rule);
        if(status!=GTY_OK) return status;
        if(rule->action!=GTY_HINT_COMMAND) continue;
        status=gty_hint_command_admit(allocator,rule->config.executable);
        if(status!=GTY_OK) { *rule_id=rule->config.id;return status; }
    }
    return GTY_OK;
}

gty_status gty_app_owned_path(stl_allocator allocator,vstr name,vstr owner,gty_owned_bytes *out) {
    return gty_config_owned_path(allocator,name,owner,out);
}


gty_status gty_app_config_reader(void *context, vstr parent, vstr name,
    size_t max_bytes, gty_config_file *out) {
    const stl_allocator *allocator = context;
    if (allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL) return GTY_INVALID_ARGUMENT;
    gty_owned_bytes path={0};
    gty_status status;
    if (parent.len!=0u) status=gty_app_owned_path(*allocator,name,parent,&path);
    else {
        status=gty_config_path_admit(name);
        if (status==GTY_OK) status=gty_owned_bytes_copy(*allocator,name,GTY_CONFIG_MAX_PATH_BYTES,&path);
    }
    if (status != GTY_OK) return status;
    gty_win32_source source = {0};
    status = gty_win32_read_source(*allocator, path.bytes.data, max_bytes, &source);
    gty_owned_bytes_destroy(&path);
    if (status == GTY_OK) {
        *out = (gty_config_file){source.path,source.text,source.device,source.object,source.object_high,source.allocator};
        source = (gty_win32_source){0};
    }
    gty_win32_source_destroy(&source);
    return status;
}

