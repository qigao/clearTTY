#include "charset_internal.h"
#include "../common/allocation_internal.h"
#include <iconv.h>
#include <errno.h>
#include <string.h>
#include <ft2build.h>
#include FT_WINFONTS_H

enum { CHARSET_UNICODE,CHARSET_BYTE,CHARSET_MULTIBYTE,CHARSET_GL94,CHARSET_GL94_SS3 };
typedef struct charset_entry { const char *registry,*encoding,*codec; unsigned packing; } charset_entry;
_Static_assert(sizeof(iconv_allocation_t) <= 1024u,"Bounded GNU iconv descriptor");
/* Exact X11 identities. Only these constant codec names reach iconv_open;
 * arbitrary labels/options, host locale and alias guessing are not admitted. */
static const charset_entry charsets[] = {
    {"ISO10646","1",NULL,CHARSET_UNICODE},
    {"ISO646.1991","IRV","ASCII",CHARSET_BYTE},
    {"ISO8859","1","ISO-8859-1",CHARSET_BYTE},
    {"ISO8859","2","ISO-8859-2",CHARSET_BYTE},
    {"ISO8859","3","ISO-8859-3",CHARSET_BYTE},
    {"ISO8859","4","ISO-8859-4",CHARSET_BYTE},
    {"ISO8859","5","ISO-8859-5",CHARSET_BYTE},
    {"ISO8859","6","ISO-8859-6",CHARSET_BYTE},
    {"ISO8859","7","ISO-8859-7",CHARSET_BYTE},
    {"ISO8859","8","ISO-8859-8",CHARSET_BYTE},
    {"ISO8859","9","ISO-8859-9",CHARSET_BYTE},
    {"ISO8859","10","ISO-8859-10",CHARSET_BYTE},
    {"ISO8859","11","ISO-8859-11",CHARSET_BYTE},
    {"ISO8859","13","ISO-8859-13",CHARSET_BYTE},
    {"ISO8859","14","ISO-8859-14",CHARSET_BYTE},
    {"ISO8859","15","ISO-8859-15",CHARSET_BYTE},
    {"ISO8859","16","ISO-8859-16",CHARSET_BYTE},
    {"KOI8","R","KOI8-R",CHARSET_BYTE},
    {"KOI8","U","KOI8-U",CHARSET_BYTE},
    {"MICROSOFT","CP1250","CP1250",CHARSET_BYTE},
    {"MICROSOFT","CP1251","CP1251",CHARSET_BYTE},
    {"MICROSOFT","CP1252","CP1252",CHARSET_BYTE},
    {"MICROSOFT","CP1253","CP1253",CHARSET_BYTE},
    {"MICROSOFT","CP1254","CP1254",CHARSET_BYTE},
    {"MICROSOFT","CP1255","CP1255",CHARSET_BYTE},
    {"MICROSOFT","CP1256","CP1256",CHARSET_BYTE},
    {"MICROSOFT","CP1257","CP1257",CHARSET_BYTE},
    {"MICROSOFT","CP1258","CP1258",CHARSET_BYTE},
    {"IBM","CP437","CP437",CHARSET_BYTE},
    {"IBM","CP850","CP850",CHARSET_BYTE},
    {"IBM","CP866","CP866",CHARSET_BYTE},
    {"TIS620.2533","1","TIS-620",CHARSET_BYTE},
    {"BIG5","0","BIG5",CHARSET_MULTIBYTE},
    {"GBK","0","GBK",CHARSET_MULTIBYTE},
    {"MICROSOFT","CP932","CP932",CHARSET_MULTIBYTE},
    {"MICROSOFT","CP936","CP936",CHARSET_MULTIBYTE},
    {"MICROSOFT","CP949","CP949",CHARSET_MULTIBYTE},
    {"MICROSOFT","CP950","CP950",CHARSET_MULTIBYTE},
    {"JISX0201.1976","0","JIS_X0201",CHARSET_BYTE},
    {"JISX0208.1983","0","EUC-JP",CHARSET_GL94},
    {"JISX0208.1990","0","EUC-JP",CHARSET_GL94},
    {"JISX0212.1990","0","EUC-JP",CHARSET_GL94_SS3},
    {"GB2312.1980","0","EUC-CN",CHARSET_GL94},
    {"KSC5601.1987","0","EUC-KR",CHARSET_GL94}
};
static bool charset_find(vstr registry,vstr encoding,unsigned *out) {
    for (unsigned i = 0; i < sizeof(charsets)/sizeof(charsets[0]); ++i) if (vstr_ieq(registry,vstr_from_cstr(charsets[i].registry)) && vstr_ieq(encoding,vstr_from_cstr(charsets[i].encoding))) { *out = i; return true; } return false;
}
static cleartty_status charset_decoder(stl_allocator allocator,const char *codec,void **out) {
    void *storage=NULL; size_t bytes=0u;
    cleartty_status status=array_allocate(allocator,1u,sizeof(iconv_allocation_t),&storage,&bytes);
    if (status!=CLEARTTY_OK) return status;
    iconv_allocation_t *decoder=storage;
    if (iconv_open_into("UTF-32LE",codec,decoder)) { allocator.deallocate(allocator.context,storage,bytes); return CLEARTTY_DEPENDENCY_ERROR; }
    *out = decoder; return CLEARTTY_OK;
}
cleartty_status font_charset_open(stl_allocator allocator,vstr registry,vstr encoding,font_charset *out) {
    if (!allocator_valid(allocator) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    font_charset result = {0}; if (!charset_find(registry,encoding,&result.id)) return CLEARTTY_INVALID_DATA;
    if (charsets[result.id].codec) {
        cleartty_status status = charset_decoder(allocator,charsets[result.id].codec,&result.decoder); if (status != CLEARTTY_OK) return status;
        result.allocator=allocator;
    }
    *out = result; return CLEARTTY_OK;
}
bool font_charset_matches(const font_charset *charset,vstr registry,vstr encoding) { unsigned id; return !charset->byte_map && charset_find(registry,encoding,&id) && id == charset->id; }

static cleartty_status charset_unit(void *decoder,unsigned char *input,size_t size,uint32_t *out,bool *present) {
    unsigned char output[4];
    if (iconv((iconv_t)decoder,NULL,NULL,NULL,NULL) != 0u) return CLEARTTY_DEPENDENCY_ERROR;
    char *from = (char *)input,*to = (char *)output; size_t left = size,room = sizeof(output);
    size_t result = iconv((iconv_t)decoder,&from,&left,&to,&room);
    if (result == (size_t)-1) {
        if (errno == EILSEQ && left == size && room == sizeof(output)) { *present = false; return CLEARTTY_OK; }
        return errno == EILSEQ || errno == EINVAL || errno == E2BIG ? CLEARTTY_INVALID_DATA : CLEARTTY_DEPENDENCY_ERROR;
    }
    if (result || left) return CLEARTTY_INVALID_DATA;
    /* Complete this cell; Hebrew/Vietnamese decoders can retain a base until
     * end-of-input. Adjacent font cells must never combine. */
    result = iconv((iconv_t)decoder,NULL,NULL,&to,&room);
    if (result == (size_t)-1) return errno == EILSEQ || errno == EINVAL || errno == E2BIG ? CLEARTTY_INVALID_DATA : CLEARTTY_DEPENDENCY_ERROR;
    if (result || room) return CLEARTTY_INVALID_DATA;
    uint32_t scalar = (uint32_t)output[0]|((uint32_t)output[1]<<8u)|((uint32_t)output[2]<<16u)|((uint32_t)output[3]<<24u);
    if (scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu)) return CLEARTTY_INVALID_DATA;
    *out = scalar; *present = true; return CLEARTTY_OK;
}
cleartty_status font_charset_open_fnt(stl_allocator allocator,uint32_t id,font_charset *out) {
    if (!allocator_valid(allocator) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    static const struct { uint32_t id; const char *codec; } encodings[] = {
        {FT_WinFNT_ID_CP1250,"CP1250"},{FT_WinFNT_ID_CP1251,"CP1251"},{FT_WinFNT_ID_CP1252,"CP1252"},
        {FT_WinFNT_ID_CP1253,"CP1253"},{FT_WinFNT_ID_CP1254,"CP1254"},{FT_WinFNT_ID_CP1255,"CP1255"},
        {FT_WinFNT_ID_CP1256,"CP1256"},{FT_WinFNT_ID_CP1257,"CP1257"},{FT_WinFNT_ID_CP1258,"CP1258"},
        {FT_WinFNT_ID_CP874,"CP874"},{FT_WinFNT_ID_MAC,"MACINTOSH"}
    };
    const char *codec = NULL; for (unsigned i = 0; i < sizeof(encodings)/sizeof(encodings[0]); ++i) if (encodings[i].id == id) { codec = encodings[i].codec; break; }
    if (!codec) return CLEARTTY_INVALID_DATA;
    void *decoder = NULL; cleartty_status status = charset_decoder(allocator,codec,&decoder); if (status != CLEARTTY_OK) return status;
    font_charset result = {.byte_map = true};
    for (unsigned i = 0; i < 256u; ++i) {
        unsigned char input = (unsigned char)i; uint32_t scalar = 0u; bool present = false;
        status = charset_unit(decoder,&input,1u,&scalar,&present); if (status != CLEARTTY_OK) break;
        if (present) { result.bytes[i] = scalar; result.defined[i/8u] |= (uint8_t)(1u<<(i%8u)); }
    }
    allocator.deallocate(allocator.context,decoder,sizeof(iconv_allocation_t));
    if (status == CLEARTTY_OK) *out = result; return status;
}
cleartty_status font_charset_scalar(font_charset *charset,uint32_t code,uint32_t *out) {
    if (charset->byte_map) {
        if (code > 255u || !(charset->defined[code/8u]&(1u<<(code%8u)))) return CLEARTTY_INVALID_DATA;
        *out = charset->bytes[code]; return CLEARTTY_OK;
    }
    const charset_entry *entry = &charsets[charset->id]; uint32_t scalar = code;
    if (entry->packing != CHARSET_UNICODE) {
        unsigned char input[3]; size_t in_size;
        if (entry->packing == CHARSET_BYTE) { if (code > 255u) return CLEARTTY_INVALID_DATA; input[0] = (unsigned char)code; in_size = 1u; }
        else if (entry->packing == CHARSET_MULTIBYTE) { if (code > 65535u) return CLEARTTY_INVALID_DATA; in_size = code > 255u ? 2u : 1u; input[0] = (unsigned char)(in_size == 2u ? code>>8u : code); if (in_size == 2u) input[1] = (unsigned char)code; }
        else {
            if (code > 65535u || code/256u < 0x21u || code/256u > 0x7eu || code%256u < 0x21u || code%256u > 0x7eu) return CLEARTTY_INVALID_DATA;
            in_size = entry->packing == CHARSET_GL94_SS3 ? 3u : 2u; input[in_size-2u] = (unsigned char)((code>>8u)|128u); input[in_size-1u] = (unsigned char)(code|128u); if (in_size == 3u) input[0] = 0x8fu;
        }
        bool present = false; cleartty_status status = charset_unit(charset->decoder,input,in_size,&scalar,&present); if (status != CLEARTTY_OK) return status; if (!present) return CLEARTTY_INVALID_DATA;
    }
    if (scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu)) return CLEARTTY_INVALID_DATA;
    *out = scalar; return CLEARTTY_OK;
}
cleartty_status font_charset_lookup(font_charset *charset,uint32_t code,uint32_t *out,bool *present) {
    if (charset->byte_map && code <= 255u && !(charset->defined[code/8u]&(1u<<(code%8u)))) { *present = false; return CLEARTTY_OK; }
    cleartty_status status = font_charset_scalar(charset,code,out); if (status == CLEARTTY_OK) *present = true; return status;
}
void font_charset_close(font_charset *charset) {
    /* open_into stores all state in our fixed allocation. No other decoder
     * resource is acquired; release storage through its original owner. */
    if (charset->decoder!=NULL) charset->allocator.deallocate(charset->allocator.context,charset->decoder,sizeof(iconv_allocation_t));
    *charset = (font_charset){0};
}
