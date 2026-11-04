#include <cleartty/drop.h>
#include "owned_bytes_internal.h"
#include <string.h>

/* Two-pass quoting encoder. A NULL destination measures without storage.
 * This cursor never owns or grows storage; the completed batch has one owner. */
typedef struct drop_encoding { char *data; size_t length,maximum; } drop_encoding;
static gty_status drop_append(drop_encoding *out,vstr part) {
    if (out->length>out->maximum || part.len>out->maximum-out->length) return GTY_CAPACITY_EXCEEDED;
    if (out->data!=NULL && part.len!=0u) memcpy(out->data+out->length,part.data,part.len);
    out->length+=part.len; return GTY_OK;
}
static gty_status drop_character(drop_encoding *out,char c) {
    return drop_append(out,vstr_from_buf(&c,1u));
}

gty_status gty_drop_mode_parse(vstr value,gty_drop_mode *out) {
    if (!vstr_is_valid(value) || out==NULL) return GTY_INVALID_ARGUMENT;
    static const char *const names[]={"none","cmd","powershell","posix","raw"};
    if (value.len==0u) { *out=GTY_DROP_NONE; return GTY_OK; }
    for (size_t i=0u;i<sizeof(names)/sizeof(*names);++i)
        if (vstr_ieq(value,vstr_from_cstr(names[i]))) { *out=(gty_drop_mode)i; return GTY_OK; }
    return GTY_INVALID_DATA;
}
static gty_status drop_windows_argument(drop_encoding *out,vstr value) {
    size_t maximum=out->maximum;
    if (!vstr_is_valid(value)) return GTY_INVALID_ARGUMENT;
    if (value.len>maximum) return GTY_CAPACITY_EXCEEDED;
    if (value.len!=0u && (!vstr_utf8_valid(value) || memchr(value.data,0,value.len)!=NULL)) return GTY_INVALID_DATA;
    gty_status status=drop_character(out,'"');
    for (size_t at=0u;status==GTY_OK && at<value.len;) {
        size_t slashes=0u;
        while (at<value.len && value.data[at]=='\\') { ++slashes; ++at; }
        bool twice=at==value.len || value.data[at]=='"';
        if (twice && slashes>maximum/2u) return GTY_CAPACITY_EXCEEDED;
        size_t emitted=twice?slashes*2u:slashes;
        for (size_t i=0u;status==GTY_OK && i<emitted;++i) status=drop_character(out,'\\');
        if (status!=GTY_OK || at==value.len) break;
        if (value.data[at]=='"') status=drop_character(out,'\\');
        if (status==GTY_OK) status=drop_character(out,value.data[at++]);
    }
    return status==GTY_OK?drop_character(out,'"'):status;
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
static gty_status drop_validate(gty_drop_mode mode,vstr path) {
    if (!vstr_is_valid(path)) return GTY_INVALID_ARGUMENT;
    if (path.len==0u || !vstr_utf8_valid(path) || !drop_absolute(path)) return GTY_INVALID_DATA;
    for (size_t i=0u;i<path.len;++i) {
        unsigned char c=(unsigned char)path.data[i];
        if (c<0x20u || c==0x7fu || c=='"' ||
            (c==0xc2u && i+1u<path.len && (unsigned char)path.data[i+1u]>=0x80u && (unsigned char)path.data[i+1u]<=0x9fu))
            return GTY_INVALID_DATA;
        if (mode==GTY_DROP_CMD && (c=='%' || c=='!')) return GTY_INVALID_DATA;
    }
    return GTY_OK;
}
static gty_status drop_encode(drop_encoding *text,gty_drop_mode mode,const vstr *paths,size_t count) {
    gty_status status=GTY_OK;
    for (size_t i=0u;status==GTY_OK && i<count;++i) {
        if (i!=0u) status=drop_character(text,' ');
        if (status!=GTY_OK) break;
        vstr path=paths[i];
        if (mode==GTY_DROP_CMD) { status=drop_windows_argument(text,path); continue; }
        if (mode==GTY_DROP_RAW) { status=drop_append(text,path); continue; }
        status=drop_character(text,'\'');
        for (size_t at=0u;status==GTY_OK && at<path.len;) {
            size_t units=1u;
            bool quote=path.data[at]=='\'';
            /* PowerShell treats the doubled typographic pair as the second quote. */
            if (mode==GTY_DROP_POWERSHELL && at+2u<path.len &&
                (unsigned char)path.data[at]==0xe2u && (unsigned char)path.data[at+1u]==0x80u &&
                (unsigned char)path.data[at+2u]>=0x98u && (unsigned char)path.data[at+2u]<=0x9bu) {
                quote=true; units=3u;
            }
            vstr part=vstr_sub(path,at,units);
            if (quote) status=mode==GTY_DROP_POSIX?drop_append(text,vstr_from_cstr("'\\'")):drop_append(text,part);
            if (status==GTY_OK) status=drop_append(text,part);
            at+=units;
        }
        if (status==GTY_OK) status=drop_character(text,'\'');
    }
    return status;
}
/* All input views remain immutable across measurement/allocation/emission. */
static gty_status drop_publish(stl_allocator allocator,gty_drop_mode mode,const vstr *values,
    size_t count,size_t maximum,gty_owned_bytes *out) {
    drop_encoding measured={.maximum=maximum};
    gty_status status=drop_encode(&measured,mode,values,count);
    gty_owned_bytes selected={0};
    if (status==GTY_OK) status=gty_owned_bytes_allocate(allocator,measured.length,maximum,&selected);
    if (status==GTY_OK) {
        drop_encoding emitted={(char *)selected.bytes.data,0u,measured.length};
        status=drop_encode(&emitted,mode,values,count);
        if (status==GTY_OK && emitted.length!=measured.length) status=GTY_INVALID_STATE;
    }
    if (status!=GTY_OK) { gty_owned_bytes_destroy(&selected); return status; }
    *out=selected; return GTY_OK;
}

gty_status gty_windows_arguments_format(stl_allocator allocator,const vstr *values,size_t count,
    size_t maximum,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || values==NULL || count==0u || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (count>GTY_DROP_MAX_FILES) return GTY_CAPACITY_EXCEEDED;
    return drop_publish(allocator,GTY_DROP_CMD,values,count,maximum,out);
}

gty_status gty_drop_format(stl_allocator allocator,gty_drop_mode mode,const vstr *paths,size_t count,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || out==NULL || paths==NULL || count==0u || mode<=GTY_DROP_NONE || mode>GTY_DROP_RAW) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (count>GTY_DROP_MAX_FILES) return GTY_CAPACITY_EXCEEDED;
    size_t bytes=0u;
    for (size_t i=0u;i<count;++i) {
        if (paths[i].len>GTY_DROP_MAX_BYTES-bytes) return GTY_CAPACITY_EXCEEDED;
        gty_status status=drop_validate(mode,paths[i]); if (status!=GTY_OK) return status;
        bytes+=paths[i].len;
    }
    return drop_publish(allocator,mode,paths,count,GTY_DROP_MAX_BYTES,out);
}
