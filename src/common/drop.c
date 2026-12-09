#include <cleartty/drop.h>
#include "owned_bytes_internal.h"
#include <string.h>

/* Two-pass quoting encoder. A NULL destination measures without storage.
 * This cursor never owns or grows storage; the completed batch has one owner. */
typedef struct drop_encoding { char *data; size_t length,maximum; } drop_encoding;
static cleartty_status drop_append(drop_encoding *out,vstr part) {
    if (out->length>out->maximum || part.len>out->maximum-out->length) return CLEARTTY_CAPACITY_EXCEEDED;
    if (out->data!=NULL && part.len!=0u) memcpy(out->data+out->length,part.data,part.len);
    out->length+=part.len; return CLEARTTY_OK;
}
static cleartty_status drop_character(drop_encoding *out,char c) {
    return drop_append(out,vstr_from_buf(&c,1u));
}

cleartty_status cleartty_drop_mode_parse(vstr value,cleartty_drop_mode *out) {
    if (!vstr_is_valid(value) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    static const char *const names[]={"none","cmd","powershell","posix","raw"};
    if (value.len==0u) { *out=CLEARTTY_DROP_NONE; return CLEARTTY_OK; }
    for (size_t i=0u;i<sizeof(names)/sizeof(*names);++i)
        if (vstr_ieq(value,vstr_from_cstr(names[i]))) { *out=(cleartty_drop_mode)i; return CLEARTTY_OK; }
    return CLEARTTY_INVALID_DATA;
}
static cleartty_status drop_windows_argument(drop_encoding *out,vstr value) {
    size_t maximum=out->maximum;
    if (!vstr_is_valid(value)) return CLEARTTY_INVALID_ARGUMENT;
    if (value.len>maximum) return CLEARTTY_CAPACITY_EXCEEDED;
    if (value.len!=0u && (!vstr_utf8_valid(value) || memchr(value.data,0,value.len)!=NULL)) return CLEARTTY_INVALID_DATA;
    cleartty_status status=drop_character(out,'"');
    for (size_t at=0u;status==CLEARTTY_OK && at<value.len;) {
        size_t slashes=0u;
        while (at<value.len && value.data[at]=='\\') { ++slashes; ++at; }
        bool twice=at==value.len || value.data[at]=='"';
        if (twice && slashes>maximum/2u) return CLEARTTY_CAPACITY_EXCEEDED;
        size_t emitted=twice?slashes*2u:slashes;
        for (size_t i=0u;status==CLEARTTY_OK && i<emitted;++i) status=drop_character(out,'\\');
        if (status!=CLEARTTY_OK || at==value.len) break;
        if (value.data[at]=='"') status=drop_character(out,'\\');
        if (status==CLEARTTY_OK) status=drop_character(out,value.data[at++]);
    }
    return status==CLEARTTY_OK?drop_character(out,'"'):status;
}
static bool drop_absolute(vstr path) {
    if (path.len>=3u && ((path.data[0]>='A' && path.data[0]<='Z') ||
        (path.data[0]>='a' && path.data[0]<='z')) && path.data[1]==':' &&
        (path.data[2]=='/' || path.data[2]=='\\')) return true;
    if (path.len<5u || path.data[0]!='\\' || path.data[1]!='\\') return false;
    size_t server=2u;
    while (server<path.len && path.data[server]!='\\') ++server;
    return server>2u && server+1u<path.len && path.data[server+1u]!='\\';
}
static cleartty_status drop_validate(cleartty_drop_mode mode,vstr path) {
    if (!vstr_is_valid(path)) return CLEARTTY_INVALID_ARGUMENT;
    if (path.len==0u || !vstr_utf8_valid(path) || !drop_absolute(path)) return CLEARTTY_INVALID_DATA;
    for (size_t i=0u;i<path.len;++i) {
        unsigned char c=(unsigned char)path.data[i];
        if (c<0x20u || c==0x7fu || c=='"' ||
            (c==0xc2u && i+1u<path.len && (unsigned char)path.data[i+1u]>=0x80u && (unsigned char)path.data[i+1u]<=0x9fu))
            return CLEARTTY_INVALID_DATA;
        if (mode==CLEARTTY_DROP_CMD && (c=='%' || c=='!')) return CLEARTTY_INVALID_DATA;
    }
    return CLEARTTY_OK;
}
static cleartty_status drop_encode(drop_encoding *text,cleartty_drop_mode mode,const vstr *paths,size_t count) {
    cleartty_status status=CLEARTTY_OK;
    for (size_t i=0u;status==CLEARTTY_OK && i<count;++i) {
        if (i!=0u) status=drop_character(text,' ');
        if (status!=CLEARTTY_OK) break;
        vstr path=paths[i];
        if (mode==CLEARTTY_DROP_CMD) { status=drop_windows_argument(text,path); continue; }
        if (mode==CLEARTTY_DROP_RAW) { status=drop_append(text,path); continue; }
        status=drop_character(text,'\'');
        for (size_t at=0u;status==CLEARTTY_OK && at<path.len;) {
            size_t units=1u;
            bool quote=path.data[at]=='\'';
            /* PowerShell treats the doubled typographic pair as the second quote. */
            if (mode==CLEARTTY_DROP_POWERSHELL && at+2u<path.len &&
                (unsigned char)path.data[at]==0xe2u && (unsigned char)path.data[at+1u]==0x80u &&
                (unsigned char)path.data[at+2u]>=0x98u && (unsigned char)path.data[at+2u]<=0x9bu) {
                quote=true; units=3u;
            }
            vstr part=vstr_sub(path,at,units);
            if (quote) status=mode==CLEARTTY_DROP_POSIX?drop_append(text,vstr_from_cstr("'\\'")):drop_append(text,part);
            if (status==CLEARTTY_OK) status=drop_append(text,part);
            at+=units;
        }
        if (status==CLEARTTY_OK) status=drop_character(text,'\'');
    }
    return status;
}
/* All input views remain immutable across measurement/allocation/emission. */
static cleartty_status drop_publish(stl_allocator allocator,cleartty_drop_mode mode,const vstr *values,
    size_t count,size_t maximum,cleartty_owned_bytes *out) {
    drop_encoding measured={.maximum=maximum};
    cleartty_status status=drop_encode(&measured,mode,values,count);
    cleartty_owned_bytes selected={0};
    if (status==CLEARTTY_OK) status=owned_bytes_allocate(allocator,measured.length,maximum,&selected);
    if (status==CLEARTTY_OK) {
        drop_encoding emitted={(char *)selected.bytes.data,0u,measured.length};
        status=drop_encode(&emitted,mode,values,count);
        if (status==CLEARTTY_OK && emitted.length!=measured.length) status=CLEARTTY_INVALID_STATE;
    }
    if (status!=CLEARTTY_OK) { cleartty_owned_bytes_destroy(&selected); return status; }
    *out=selected; return CLEARTTY_OK;
}

cleartty_status cleartty_windows_arguments_format(stl_allocator allocator,const vstr *values,size_t count,
    size_t maximum,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || values==NULL || count==0u || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    if (count>CLEARTTY_DROP_MAX_FILES) return CLEARTTY_CAPACITY_EXCEEDED;
    return drop_publish(allocator,CLEARTTY_DROP_CMD,values,count,maximum,out);
}

cleartty_status cleartty_drop_format(stl_allocator allocator,cleartty_drop_mode mode,const vstr *paths,size_t count,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || out==NULL || paths==NULL || count==0u || mode<=CLEARTTY_DROP_NONE || mode>CLEARTTY_DROP_RAW) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    if (count>CLEARTTY_DROP_MAX_FILES) return CLEARTTY_CAPACITY_EXCEEDED;
    size_t bytes=0u;
    for (size_t i=0u;i<count;++i) {
        if (paths[i].len>CLEARTTY_DROP_MAX_BYTES-bytes) return CLEARTTY_CAPACITY_EXCEEDED;
        cleartty_status status=drop_validate(mode,paths[i]); if (status!=CLEARTTY_OK) return status;
        bytes+=paths[i].len;
    }
    return drop_publish(allocator,mode,paths,count,CLEARTTY_DROP_MAX_BYTES,out);
}
