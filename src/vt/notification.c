#include <cleartty/notification.h>
#include <core/fmt.h>
#include <string.h>

bool cleartty_notification_policy_valid(const cleartty_notification_policy *policy) {
    return policy != NULL && (unsigned)policy->command_finished <= (unsigned)CLEARTTY_NOTIFICATION_ALWAYS &&
        policy->command_min_duration_ms <= CLEARTTY_NOTIFICATION_MAX_DURATION_MS;
}
cleartty_status cleartty_notification_mode_parse(vstr text,cleartty_notification_mode *out) {
    if (!vstr_is_valid(text) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_notification_mode mode;
    if (text.len==0u || vstr_eq(text,vstr_from_cstr("never"))) mode=CLEARTTY_NOTIFICATION_NEVER;
    else if (vstr_eq(text,vstr_from_cstr("unfocused"))) mode=CLEARTTY_NOTIFICATION_UNFOCUSED;
    else if (vstr_eq(text,vstr_from_cstr("always"))) mode=CLEARTTY_NOTIFICATION_ALWAYS;
    else return CLEARTTY_INVALID_DATA;
    *out=mode; return CLEARTTY_OK;
}
static bool notification_text(vstr text,size_t byte_limit,unsigned unit_limit) {
    if (!vstr_is_valid(text) || text.len>byte_limit || !vstr_utf8_valid(text)) return false;
    unsigned units=0u;
    for (size_t i=0u;i<text.len;++i) {
        unsigned byte=(unsigned char)text.data[i];
        if (byte<0x20u || byte==0x7fu ||
            (byte==0xc2u && i+1u<text.len && (unsigned char)text.data[i+1u]>=0x80u && (unsigned char)text.data[i+1u]<=0x9fu)) return false;
        if ((byte&0xc0u)!=0x80u) units+=byte>=0xf0u?2u:1u;
    }
    return units<=unit_limit;
}
bool cleartty_notification_valid(const cleartty_notification *value) {
    if (value==NULL || (unsigned)value->kind>(unsigned)CLEARTTY_NOTIFICATION_COMMAND ||
        value->title_length>CLEARTTY_NOTIFICATION_TITLE_BYTES || value->body_length>CLEARTTY_NOTIFICATION_BODY_BYTES ||
        value->title[value->title_length]!='\0' || value->body[value->body_length]!='\0' ||
        value->body_length==0u || (!value->exit_known && value->exit_status!=0)) return false;
    if (value->kind==CLEARTTY_NOTIFICATION_DESKTOP &&
        (value->duration_ms!=0u || value->exit_known || value->unfocused_only)) return false;
    return notification_text(vstr_from_buf(value->title,value->title_length),CLEARTTY_NOTIFICATION_TITLE_BYTES,CLEARTTY_NOTIFICATION_TITLE_UNITS) &&
        notification_text(vstr_from_buf(value->body,value->body_length),CLEARTTY_NOTIFICATION_BODY_BYTES,CLEARTTY_NOTIFICATION_BODY_UNITS);
}
cleartty_status cleartty_notification_decode(vstr payload,cleartty_notification *out) {
    if (!vstr_is_valid(payload) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    vstr title={0},body={0};
    if (payload.len>=2u && memcmp(payload.data,"9;",2u)==0) {
        if (payload.len==3u && payload.data[2]=='4') return CLEARTTY_INVALID_DATA;
        size_t numeric=2u;
        while (numeric<payload.len && payload.data[numeric]>='0' && payload.data[numeric]<='9') ++numeric;
        if (numeric>2u && numeric<payload.len && payload.data[numeric]==';') return CLEARTTY_INVALID_DATA;
        if (payload.len==4u && payload.data[2]=='1' && payload.data[3]>='0' && payload.data[3]<='2') return CLEARTTY_INVALID_DATA;
        title=vstr_from_cstr("ClearTTY"); body=vstr_from_buf(payload.data+2u,payload.len-2u);
        if (body.len==0u) return CLEARTTY_INVALID_DATA;
    } else if (payload.len>=11u && memcmp(payload.data,"777;notify;",11u)==0) {
        size_t split=11u;
        while (split<payload.len && payload.data[split]!=';') ++split;
        if (split==payload.len) return CLEARTTY_INVALID_DATA;
        title=vstr_from_buf(payload.data+11u,split-11u); body=vstr_from_buf(payload.data+split+1u,payload.len-split-1u);
        if (body.len==0u) return CLEARTTY_INVALID_DATA;
    } else return CLEARTTY_INVALID_DATA;
    if (!notification_text(title,CLEARTTY_NOTIFICATION_TITLE_BYTES,CLEARTTY_NOTIFICATION_TITLE_UNITS) ||
        !notification_text(body,CLEARTTY_NOTIFICATION_BODY_BYTES,CLEARTTY_NOTIFICATION_BODY_UNITS)) return CLEARTTY_INVALID_DATA;
    cleartty_notification next={0}; next.kind=CLEARTTY_NOTIFICATION_DESKTOP;
    next.title_length=(uint16_t)title.len; next.body_length=(uint16_t)body.len;
    if (title.len!=0u) memcpy(next.title,title.data,title.len);
    if (body.len!=0u) memcpy(next.body,body.data,body.len);
    *out=next; return CLEARTTY_OK;
}
cleartty_status cleartty_notification_command(const cleartty_notification_policy *policy,uint64_t duration_ms,
    bool exit_known,int64_t exit_status,cleartty_notification *out) {
    if (!cleartty_notification_policy_valid(policy) || out==NULL || policy->command_finished==CLEARTTY_NOTIFICATION_NEVER ||
        duration_ms<policy->command_min_duration_ms || (!exit_known && exit_status!=0)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_notification next={.kind=CLEARTTY_NOTIFICATION_COMMAND,.duration_ms=duration_ms,
        .exit_known=exit_known,.exit_status=exit_status,.unfocused_only=policy->command_finished==CLEARTTY_NOTIFICATION_UNFOCUSED};
    static const char title[]="Command finished";
    memcpy(next.title,title,sizeof(title)); next.title_length=sizeof(title)-1u;
    int length=exit_known ? fmt(next.body,sizeof(next.body),"Exit status: {}. Duration: {} ms.",exit_status,duration_ms) :
        fmt(next.body,sizeof(next.body),"Exit status unavailable. Duration: {} ms.",duration_ms);
    if (length<0 || (size_t)length>=sizeof(next.body)) return CLEARTTY_INVALID_STATE;
    next.body_length=(uint16_t)length; *out=next; return CLEARTTY_OK;
}
