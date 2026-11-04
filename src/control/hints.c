#include <cleartty/hints.h>
#include "../common/owned_bytes_internal.h"
#include <cleartty/hyperlink.h>
#include "hints_internal.h"
#include <string.h>

static bool hint_equal(vstr value,const char *text) { return vstr_eq(value,vstr_from_cstr(text)) != 0; }
static bool hint_text(vstr text) {
    if (!vstr_is_valid(text) || !vstr_utf8_valid(text)) return false;
    while (text.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&text,&scalar) || scalar < 32u || (scalar >= 127u && scalar <= 159u)) return false;
    }
    return true;
}
static bool hint_alphabet(vstr alphabet) {
    if (!vstr_is_valid(alphabet) || alphabet.len < 2u || alphabet.len > 26u) return false;
    uint32_t seen=0u;
    for (size_t i=0u;i<alphabet.len;++i) {
        char c=alphabet.data[i]; if (c<'a' || c>'z') return false;
        uint32_t bit=UINT32_C(1)<<(unsigned)(c-'a'); if ((seen&bit)!=0u) return false; seen|=bit;
    }
    return true;
}
static bool hint_number(vstr text,size_t maximum,size_t *out) {
    if (!vstr_is_valid(text) || text.len==0u) return false;
    size_t value=0u;
    for (size_t i=0u;i<text.len;++i) {
        char c=text.data[i]; if (c<'0'||c>'9') return false;
        size_t digit=(size_t)(c-'0');
        if (digit>maximum || value>(maximum-digit)/10u) return false;
        value=value*10u+digit;
    }
    *out=value; return true;
}
static const vstr *hint_argument(const gty_hint_config *config,size_t index) {
    switch(index) {
    case 0u:return &config->arg1;case 1u:return &config->arg2;case 2u:return &config->arg3;
    case 3u:return &config->arg4;case 4u:return &config->arg5;default:return &config->arg6;
    }
}
/* A single explicit template grammar for validation and expansion. Empty
 * capture views mean nonparticipating groups; there is no substitution policy. */
static gty_status hint_template(vstr text,size_t captures,const vstr *groups,vstr cwd,char *result,size_t capacity,size_t *charged) {
    if (!hint_text(text) || text.len==0u) return GTY_INVALID_DATA;
    size_t offset=0u;
    for (size_t at=0u;at<text.len;) {
        vstr part; size_t first=at;
        if (text.data[at]=='{' && at+1u<text.len && text.data[at+1u]=='{') { part=vstr_from_buf(text.data+at,1u);at+=2u; }
        else if (text.data[at]=='}' && at+1u<text.len && text.data[at+1u]=='}') { part=vstr_from_buf(text.data+at,1u);at+=2u; }
        else if (text.data[at]=='{') {
            if (at+2u<text.len && text.data[at+1u]>='0' && text.data[at+1u]<='8' && text.data[at+2u]=='}') {
                size_t group=(size_t)(text.data[at+1u]-'0'); if (group>captures) return GTY_INVALID_DATA;
                part=groups==NULL ? (vstr){0}:groups[group]; at+=3u;
                if (charged!=NULL && part.len==0u) return GTY_INVALID_DATA;
            } else if (text.len-at>=5u && memcmp(text.data+at,"{cwd}",5u)==0) { part=cwd;at+=5u; }
            else return GTY_INVALID_DATA;
        } else if (text.data[at]=='}') return GTY_INVALID_DATA;
        else {
            while (at<text.len && text.data[at]!='{' && text.data[at]!='}') ++at;
            part=vstr_from_buf(text.data+first,at-first);
        }
        if (charged!=NULL) {
            if (!hint_text(part)) return GTY_INVALID_DATA;
            if (part.len>GTY_HINT_MAX_EXPANSION-*charged) return GTY_CAPACITY_EXCEEDED;
            if (result!=NULL) {
                if (offset>capacity || part.len>capacity-offset) return GTY_INVALID_STATE;
                if (part.len!=0u) memcpy(result+offset,part.data,part.len);
            }
            offset+=part.len; *charged+=part.len;
        }
    }
    return GTY_OK;
}
gty_status gty_hint_value_admit(stl_allocator allocator,vstr field,vstr value) {
    if (!gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    if(!hint_text(value) || value.len==0u) return GTY_INVALID_DATA;
    if(hint_equal(field,"source")) return hint_equal(value,"regex") || hint_equal(value,"hyperlink") ? GTY_OK:GTY_INVALID_DATA;
    if(hint_equal(field,"action")) return hint_equal(value,"copy") || hint_equal(value,"open") || hint_equal(value,"command") ? GTY_OK:GTY_INVALID_DATA;
    if(hint_equal(field,"alphabet")) return hint_alphabet(value) ? GTY_OK:GTY_INVALID_DATA;
    if(hint_equal(field,"pattern")) {
        uint32_t pattern[GTY_SEARCH_MAX_CODEPOINTS];size_t count=0u,captures;
        while(value.len!=0u) {
            if(count==GTY_SEARCH_MAX_CODEPOINTS) return GTY_CAPACITY_EXCEEDED;
            if(!vstr_utf8_next(&value,&pattern[count++])) return GTY_INVALID_DATA;
        }
        return gty_regex_pattern_validate(allocator,pattern,count,&captures);
    }
    if(hint_equal(field,"executable")) {
        bool absolute=value.data[0]=='/' || (value.len>=3u && value.data[1]==':' && (value.data[2]=='/' || value.data[2]=='\\')) ||
            (value.len>=2u && value.data[0]=='\\' && value.data[1]=='\\');
        return absolute ? GTY_OK:GTY_INVALID_DATA;
    }
    if(field.len==4u && memcmp(field.data,"arg",3u)==0 && field.data[3]>='1' && field.data[3]<='6')
        return hint_template(value,GTY_REGEX_MAX_CAPTURES,NULL,(vstr){0},NULL,0u,NULL);
    size_t maximum;
    if(hint_equal(field,"target")) maximum=GTY_REGEX_MAX_CAPTURES;
    else if(hint_equal(field,"matches")) maximum=GTY_REGEX_MAX_MATCHES;
    else if(hint_equal(field,"work")) maximum=GTY_REGEX_MAX_WORK;
    else if(hint_equal(field,"text_bytes")) maximum=GTY_REGEX_SNAPSHOT_MAX_TEXT;
    else if(hint_equal(field,"storage_bytes")) maximum=GTY_REGEX_SNAPSHOT_MAX_STORAGE;
    else return GTY_INVALID_ARGUMENT;
    size_t number;
    return hint_number(value,maximum,&number) && (number!=0u || hint_equal(field,"target") || hint_equal(field,"text_bytes")) ? GTY_OK:GTY_INVALID_DATA;
}
gty_status gty_hint_rule_compile(stl_allocator allocator,const gty_hint_config *config,gty_hint_rule *out,vstr *field) {
    if (!gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    if (config==NULL || out==NULL || field==NULL) return GTY_INVALID_ARGUMENT;
    gty_hint_rule rule={.config=*config};
#define HINT_ADMIT(member, maximum) \
    if (!hint_text(config->member)) { *field=vstr_from_cstr(#member);return GTY_INVALID_DATA; } \
    if (config->member.len>maximum) { *field=vstr_from_cstr(#member);return GTY_CAPACITY_EXCEEDED; }
    Replay(GTY_HINT_CONFIG_SCHEMA,HINT_ADMIT)
#undef HINT_ADMIT
#define HINT_REQUIRE(member) if (config->member.len==0u) { *field=vstr_from_cstr(#member);return GTY_INVALID_DATA; }
    HINT_REQUIRE(source) HINT_REQUIRE(action) HINT_REQUIRE(target) HINT_REQUIRE(alphabet)
    HINT_REQUIRE(matches)
#undef HINT_REQUIRE
#define HINT_FAIL(member) do { *field=vstr_from_cstr(#member); return GTY_INVALID_DATA; } while(0)
    if (hint_equal(config->source,"regex")) rule.source=GTY_HINT_REGEX;
    else if (hint_equal(config->source,"hyperlink")) rule.source=GTY_HINT_HYPERLINK; else HINT_FAIL(source);
    if (hint_equal(config->action,"copy")) rule.action=GTY_HINT_COPY;
    else if (hint_equal(config->action,"open")) rule.action=GTY_HINT_OPEN;
    else if (hint_equal(config->action,"command")) rule.action=GTY_HINT_COMMAND; else HINT_FAIL(action);
    if (!hint_alphabet(config->alphabet)) HINT_FAIL(alphabet);
    if (!hint_number(config->matches,GTY_REGEX_MAX_MATCHES,&rule.limits.matches) || rule.limits.matches==0u) HINT_FAIL(matches);
    if (rule.source==GTY_HINT_REGEX) {
        if (!hint_number(config->work,GTY_REGEX_MAX_WORK,&rule.limits.work) || rule.limits.work==0u) HINT_FAIL(work);
        if (!hint_number(config->text_bytes,GTY_REGEX_SNAPSHOT_MAX_TEXT,&rule.limits.text_bytes)) HINT_FAIL(text_bytes);
        if (!hint_number(config->storage_bytes,GTY_REGEX_SNAPSHOT_MAX_STORAGE,&rule.limits.storage_bytes) || rule.limits.storage_bytes==0u) HINT_FAIL(storage_bytes);
        vstr pattern=config->pattern;
        if (pattern.len==0u || !hint_text(pattern)) HINT_FAIL(pattern);
        while (pattern.len!=0u) {
            if (rule.pattern_length==GTY_SEARCH_MAX_CODEPOINTS) { *field=vstr_from_cstr("pattern");return GTY_CAPACITY_EXCEEDED; }
            if (!vstr_utf8_next(&pattern,&rule.pattern[rule.pattern_length++])) HINT_FAIL(pattern);
        }
        gty_status status=gty_regex_pattern_validate(allocator,rule.pattern,rule.pattern_length,&rule.captures);
        if (status!=GTY_OK) { *field=vstr_from_cstr("pattern");return status; }
    } else {
        if(config->pattern.len!=0u) HINT_FAIL(pattern);
        if(config->work.len!=0u) HINT_FAIL(work);
        if(config->text_bytes.len!=0u) HINT_FAIL(text_bytes);
        if(config->storage_bytes.len!=0u) HINT_FAIL(storage_bytes);
        if(rule.limits.matches>GTY_LINK_MAX_VISIBLE_TARGETS) HINT_FAIL(matches);
    }
    if (!hint_number(config->target,rule.captures,&rule.target)) HINT_FAIL(target);
    if (rule.action==GTY_HINT_COMMAND) {
        vstr exe=config->executable;
        /* Platform-specific absolute-path admission is repeated by the native
         * launcher. A leading slash admits native POSIX configurations too. */
        bool absolute=exe.len!=0u && (exe.data[0]=='/' || (exe.len>=3u && exe.data[1]==':' &&
            (exe.data[2]=='/' || exe.data[2]=='\\')) || (exe.len>=2u && exe.data[0]=='\\' && exe.data[1]=='\\'));
        if (!absolute || !hint_text(exe)) HINT_FAIL(executable);
    } else if (config->executable.len!=0u) HINT_FAIL(executable);
    bool gap=false;
    for (size_t i=0u;i<GTY_HINT_MAX_ARGUMENTS;++i) {
        vstr value=*hint_argument(config,i);
        if (value.len==0u) { gap=true;continue; }
        if (gap || rule.action!=GTY_HINT_COMMAND) { *field=vstr_from_cstr("arguments");return GTY_INVALID_DATA; }
        gty_status status=hint_template(value,rule.captures,NULL,(vstr){0},NULL,0u,NULL);
        if (status!=GTY_OK) { *field=vstr_from_cstr("arguments");return status; }
        ++rule.argument_count;
    }
#undef HINT_FAIL
    *out=rule; return GTY_OK;
}
static size_t hint_width(size_t radix,size_t count) {
    size_t width=1u, space=radix;
    while(space<count) { space*=radix;++width; } return width;
}
gty_status gty_hint_label(vstr alphabet,size_t count,size_t index,char out[GTY_HINT_MAX_LABEL+1]) {
    if (out==NULL || count==0u || count>GTY_REGEX_MAX_MATCHES || index>=count) return GTY_INVALID_ARGUMENT;
    if (!hint_alphabet(alphabet)) return GTY_INVALID_DATA;
    char label[GTY_HINT_MAX_LABEL+1];size_t width=hint_width(alphabet.len,count);label[width]='\0';
    for(size_t i=width;i!=0u;) { label[--i]=alphabet.data[index%alphabet.len];index/=alphabet.len; }
    memcpy(out,label,width+1u); return GTY_OK;
}
gty_status gty_hint_label_resolve(vstr alphabet,size_t count,vstr prefix,gty_hint_label_state *out) {
    if(out==NULL || !vstr_is_valid(prefix) || count==0u || count>GTY_REGEX_MAX_MATCHES) return GTY_INVALID_ARGUMENT;
    if(!hint_alphabet(alphabet)) return GTY_INVALID_DATA;
    size_t width=hint_width(alphabet.len,count),value=0u;
    if(prefix.len>width) return GTY_INVALID_DATA;
    for(size_t i=0u;i<prefix.len;++i) {
        size_t digit=0u;while(digit<alphabet.len && alphabet.data[digit]!=prefix.data[i]) ++digit;
        if(digit==alphabet.len) return GTY_INVALID_DATA;
        value=value*alphabet.len+digit;
    }
    size_t start=value;for(size_t i=prefix.len;i<width;++i) start*=alphabet.len;
    *out=(gty_hint_label_state){start<count,prefix.len==width && value<count,value};return GTY_OK;
}
void gty_hint_plan_reset(gty_hint_plan *plan) {
    if(plan==NULL) return;
    gty_owned_bytes_destroy(&plan->target);gty_owned_bytes_destroy(&plan->executable);gty_owned_bytes_destroy(&plan->directory);
    for(size_t i=0u;i<GTY_HINT_MAX_ARGUMENTS;++i) gty_owned_bytes_destroy(&plan->arguments[i]);
    *plan=(gty_hint_plan){0};
}
gty_status gty_hint_plan_create(stl_allocator allocator,const gty_hint_rule *rule,const vstr groups[GTY_REGEX_MAX_CAPTURES+1],vstr directory,gty_hint_plan *out) {
    if(!gty_allocator_valid(allocator) || rule==NULL || groups==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    if(!gty_owned_bytes_empty(&out->target) || !gty_owned_bytes_empty(&out->executable) || !gty_owned_bytes_empty(&out->directory) || out->argument_count!=0u) return GTY_INVALID_STATE;
    for(size_t i=0u;i<GTY_HINT_MAX_ARGUMENTS;++i) if(!gty_owned_bytes_empty(&out->arguments[i])) return GTY_INVALID_STATE;
    if(rule->target>GTY_REGEX_MAX_CAPTURES || rule->captures>GTY_REGEX_MAX_CAPTURES || rule->argument_count>GTY_HINT_MAX_ARGUMENTS) return GTY_INVALID_DATA;
    vstr target=groups[rule->target];
    if(target.len==0u || !hint_text(target)) return GTY_INVALID_DATA;
    if(target.len>GTY_HINT_MAX_EXPANSION) return GTY_CAPACITY_EXCEEDED;
    if(rule->action==GTY_HINT_OPEN && !gty_hyperlink_uri_allowed(target)) return GTY_INVALID_DATA;
    gty_hint_plan plan={.action=rule->action};
    gty_status status=gty_owned_bytes_copy(allocator,target,GTY_HINT_MAX_EXPANSION,&plan.target);
    if(status!=GTY_OK) return status;
    if(rule->action==GTY_HINT_COMMAND) {
        if(directory.len==0u || directory.len>4096u || !hint_text(directory)) status=GTY_INVALID_DATA;
        if(status==GTY_OK) {
            status=gty_owned_bytes_copy(allocator,rule->config.executable,4096u,&plan.executable);
            if(status==GTY_OK) status=gty_owned_bytes_copy(allocator,directory,4096u,&plan.directory);
        }
        size_t charged=0u;plan.argument_count=rule->argument_count;
        for(size_t i=0u;status==GTY_OK && i<plan.argument_count;++i) {
            size_t before=charged;
            vstr argument=*hint_argument(&rule->config,i);
            status=hint_template(argument,rule->captures,groups,directory,NULL,0u,&charged);
            if(status==GTY_OK) status=gty_owned_bytes_allocate(allocator,charged-before,GTY_HINT_MAX_EXPANSION,&plan.arguments[i]);
            if(status==GTY_OK) {
                size_t emitted=before;
                status=hint_template(argument,rule->captures,groups,directory,(char *)plan.arguments[i].bytes.data,plan.arguments[i].bytes.len,&emitted);
                if(status==GTY_OK && emitted!=charged) status=GTY_INVALID_STATE;
            }
        }
    } else if(rule->action!=GTY_HINT_COPY && rule->action!=GTY_HINT_OPEN) status=GTY_INVALID_DATA;
    if(status!=GTY_OK) { gty_hint_plan_reset(&plan);return status; }
    *out=plan;return GTY_OK;
}
gty_status gty_hint_plan_execute(const gty_hint_plan *plan,gty_hint_port port) {
    if(plan==NULL || plan->target.bytes.data==NULL || !gty_hint_port_valid(&port)) return GTY_INVALID_ARGUMENT;
    switch(plan->action) {
    case GTY_HINT_COPY:return gty_hint_port_copy(&port,plan->target.bytes);
    case GTY_HINT_OPEN:return gty_hint_port_open(&port,plan->target.bytes);
    case GTY_HINT_COMMAND:return gty_hint_port_command(&port,plan);
    default:return GTY_INVALID_DATA;
    }
}
