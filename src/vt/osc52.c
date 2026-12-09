#include "osc52_internal.h"
#include "../common/owned_bytes_internal.h"
#include <core/base64.h>
#include "../common/base64.h"
#include <string.h>

static bool osc52_text(vstr text) {
    return vstr_is_valid(text) && (text.len == 0u ||
        (memchr(text.data,0,text.len) == NULL && vstr_utf8_valid(text)));
}
cleartty_status cleartty_osc52_reply(stl_allocator allocator,char selection, vstr text, cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || out == NULL || !vstr_is_valid(text) || (selection != 'c' && selection != 's')) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    if (text.len > CLEARTTY_OSC52_MAX_TEXT_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!osc52_text(text)) return CLEARTTY_INVALID_DATA;
    size_t length = ((text.len+2u)/3u)*4u;
    cleartty_owned_bytes result={0};
    cleartty_status status=owned_bytes_allocate(allocator,length+9u,CLEARTTY_OSC52_MAX_ENCODED_BYTES+9u,&result);
    if (status!=CLEARTTY_OK) return status;
    char *frame=(char *)result.bytes.data;
    memcpy(frame,"\x1b]52;",5u); frame[5]=selection; frame[6]=';';
    if (text.len != 0u && tn_base64_encode_buf_ex((const uint8_t *)text.data,text.len,frame+7u,length+1u) != TN_BASE64_OK) {
        cleartty_owned_bytes_destroy(&result); return CLEARTTY_DEPENDENCY_ERROR;
    }
    frame[7u+length]='\x1b'; frame[8u+length]='\\';
    *out = result; return CLEARTTY_OK;
}
cleartty_status osc52_dispatch(stl_allocator allocator,vstr parameters, unsigned permissions,
    cleartty_vt_clipboard_fn sink, void *context) {
    size_t split = 0u; char selection = 0;
    while (split < parameters.len && parameters.data[split] != ';') ++split;
    if (split == parameters.len || split > CLEARTTY_OSC52_MAX_SELECTION_BYTES) return CLEARTTY_OK;
    if (split == 0u) selection = 's';
    for (size_t i = 0u; i < split; ++i) {
        char c = parameters.data[i];
        if (c != 'c' && c != 's' && c != 'p' && c != 'q' && (c < '0' || c > '7')) return CLEARTTY_OK;
        if (selection == 0 && (c == 'c' || c == 's')) selection = c;
    }
    if (selection == 0) return CLEARTTY_OK;
    vstr data = vstr_from_buf(parameters.data+split+1u,parameters.len-split-1u);
    bool query = data.len == 1u && data.data[0] == '?';
    if ((permissions & (query ? CLEARTTY_OSC52_READ : CLEARTTY_OSC52_WRITE)) == 0u) return CLEARTTY_OK;
    if (data.len > CLEARTTY_OSC52_MAX_ENCODED_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (data.len != 0u && memchr(data.data,0,data.len) != NULL) return CLEARTTY_OK;
    if (sink == NULL) return CLEARTTY_DEPENDENCY_ERROR;
    cleartty_osc52_request request = {.selection=selection,.query=query};
    if (query || data.len == 0u) return sink(context,&request);
    base64_payload decoded={0};
    cleartty_status status=base64_decode(allocator,data,CLEARTTY_OSC52_MAX_TEXT_BYTES,&decoded);
    if (status!=CLEARTTY_OK) {
        if (status!=CLEARTTY_INVALID_DATA) return status;
        /* OSC52 explicitly defines non-Base64 Pd as selection clear. */
        return sink(context,&request);
    }
    request.text = decoded.bytes;
    if (request.text.len > CLEARTTY_OSC52_MAX_TEXT_BYTES) status = CLEARTTY_CAPACITY_EXCEEDED;
    else if (!osc52_text(request.text)) status = CLEARTTY_OK;
    else status = sink(context,&request);
    base64_payload_destroy(&decoded); return status;
}
