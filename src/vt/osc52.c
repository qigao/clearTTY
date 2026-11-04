#include "osc52_internal.h"
#include "../common/owned_bytes_internal.h"
#include <base64_utils.h>
#include "../common/base64.h"
#include <string.h>

static bool osc52_text(vstr text) {
    return vstr_is_valid(text) && (text.len == 0u ||
        (memchr(text.data,0,text.len) == NULL && vstr_utf8_valid(text)));
}
gty_status gty_osc52_reply(stl_allocator allocator,char selection, vstr text, gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || out == NULL || !vstr_is_valid(text) || (selection != 'c' && selection != 's')) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (text.len > GTY_OSC52_MAX_TEXT_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (!osc52_text(text)) return GTY_INVALID_DATA;
    size_t length = ((text.len+2u)/3u)*4u;
    gty_owned_bytes result={0};
    gty_status status=gty_owned_bytes_allocate(allocator,length+9u,GTY_OSC52_MAX_ENCODED_BYTES+9u,&result);
    if (status!=GTY_OK) return status;
    char *frame=(char *)result.bytes.data;
    memcpy(frame,"\x1b]52;",5u); frame[5]=selection; frame[6]=';';
    if (text.len != 0u && tn_base64_encode_buf_ex((const uint8_t *)text.data,text.len,frame+7u,length+1u) != TN_BASE64_OK) {
        gty_owned_bytes_destroy(&result); return GTY_DEPENDENCY_ERROR;
    }
    frame[7u+length]='\x1b'; frame[8u+length]='\\';
    *out = result; return GTY_OK;
}
gty_status gty_osc52_dispatch(stl_allocator allocator,vstr parameters, unsigned permissions,
    gty_vt_clipboard_fn sink, void *context) {
    size_t split = 0u; char selection = 0;
    while (split < parameters.len && parameters.data[split] != ';') ++split;
    if (split == parameters.len || split > GTY_OSC52_MAX_SELECTION_BYTES) return GTY_OK;
    if (split == 0u) selection = 's';
    for (size_t i = 0u; i < split; ++i) {
        char c = parameters.data[i];
        if (c != 'c' && c != 's' && c != 'p' && c != 'q' && (c < '0' || c > '7')) return GTY_OK;
        if (selection == 0 && (c == 'c' || c == 's')) selection = c;
    }
    if (selection == 0) return GTY_OK;
    vstr data = vstr_from_buf(parameters.data+split+1u,parameters.len-split-1u);
    bool query = data.len == 1u && data.data[0] == '?';
    if ((permissions & (query ? GTY_OSC52_READ : GTY_OSC52_WRITE)) == 0u) return GTY_OK;
    if (data.len > GTY_OSC52_MAX_ENCODED_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (data.len != 0u && memchr(data.data,0,data.len) != NULL) return GTY_OK;
    if (sink == NULL) return GTY_DEPENDENCY_ERROR;
    gty_osc52_request request = {.selection=selection,.query=query};
    if (query || data.len == 0u) return sink(context,&request);
    gty_base64_payload decoded={0};
    gty_status status=gty_base64_decode(allocator,data,GTY_OSC52_MAX_TEXT_BYTES,&decoded);
    if (status!=GTY_OK) {
        if (status!=GTY_INVALID_DATA) return status;
        /* OSC52 explicitly defines non-Base64 Pd as selection clear. */
        return sink(context,&request);
    }
    request.text = decoded.bytes;
    if (request.text.len > GTY_OSC52_MAX_TEXT_BYTES) status = GTY_CAPACITY_EXCEEDED;
    else if (!osc52_text(request.text)) status = GTY_OK;
    else status = sink(context,&request);
    gty_base64_payload_destroy(&decoded); return status;
}
