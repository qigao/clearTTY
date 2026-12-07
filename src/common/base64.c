#include "base64.h"
#include "owned_bytes_internal.h"
#include <core/base64.h>
#include <string.h>

static tn_base64_error_t decode_payload(vstr encoded,uint8_t *destination,size_t capacity,size_t *length) {
    static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (encoded.len>=4u && encoded.len%4u==0u && encoded.data[encoded.len-1u]=='=') {
        size_t prefix=encoded.len-4u;
        char tail[4];
        memcpy(tail,encoded.data+prefix,sizeof(tail));
        unsigned pad=tail[2]=='=' ? 2u : 1u;
        unsigned digit=3u-pad;
        const char *symbol=tail[digit] ? strchr(alphabet,tail[digit]) : NULL;
        if (symbol!=NULL) {
            unsigned value=(unsigned)(symbol-alphabet);
            unsigned canonical=value & (pad==2u ? 0x30u : 0x3cu);
            if (value!=canonical) {
                /* The former decoder accepted nonzero unused tail bits. Only
                 * canonicalize the last sextet and decode through Salts. */
                tail[digit]=alphabet[canonical];
                size_t used=0u,remaining=0u;
                tn_base64_error_t result=tn_base64_decode_buf_ex(encoded.data,prefix,
                    destination,capacity,&used);
                if (result!=TN_BASE64_OK) return result;
                if (used!=prefix/4u*3u) return TN_BASE64_ERR_INVALID_INPUT;
                result=tn_base64_decode_buf_ex(tail,sizeof(tail),destination+used,capacity-used,&remaining);
                if (result==TN_BASE64_OK) *length=used+remaining;
                return result;
            }
        }
    }
    return tn_base64_decode_buf_ex(encoded.data,encoded.len,destination,capacity,length);
}

gty_status gty_base64_decode(stl_allocator allocator,vstr encoded,size_t max_bytes,
    gty_base64_payload *out) {
    if (!gty_allocator_valid(allocator) || out==NULL || !vstr_is_valid(encoded)) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(&out->storage) || out->bytes.data!=NULL || out->bytes.len!=0u) return GTY_INVALID_STATE;
    if (encoded.len==0u) return GTY_INVALID_DATA;
    size_t groups=encoded.len/4u+(encoded.len%4u!=0u);
    size_t capacity=groups*3u; /* ceil(SIZE_MAX/4)*3 <= SIZE_MAX. */
    if (capacity>max_bytes && capacity-max_bytes>2u) return GTY_CAPACITY_EXCEEDED;
    /* ClearTTY's protocol fields require a contiguous Base64 span. The Salts
     * decoder also accepts MIME folding for callers that allow it. */
    for (size_t i=0u;i<encoded.len;++i) {
        char byte=encoded.data[i];
        if (byte==' ' || byte=='\t' || byte=='\r' || byte=='\n') return GTY_INVALID_DATA;
    }
    gty_base64_payload candidate={0};
    gty_status status=gty_owned_bytes_allocate(allocator,capacity,SIZE_MAX-1u,&candidate.storage);
    if (status!=GTY_OK) return status;
    size_t length=0u;
    tn_base64_error_t result=decode_payload(encoded,(uint8_t *)candidate.storage.bytes.data,capacity,&length);
    if (result!=TN_BASE64_OK) status=result==TN_BASE64_ERR_INVALID_INPUT ? GTY_INVALID_DATA : GTY_DEPENDENCY_ERROR;
    else if (length>capacity) status=GTY_DEPENDENCY_ERROR;
    else if (length>max_bytes) status=GTY_CAPACITY_EXCEEDED;
    if (status!=GTY_OK) { gty_base64_payload_destroy(&candidate); return status; }
    ((char *)candidate.storage.bytes.data)[length]=0;
    candidate.bytes=vstr_from_buf(candidate.storage.bytes.data,length);
    *out=candidate; return GTY_OK;
}

void gty_base64_payload_destroy(gty_base64_payload *payload) {
    if (payload==NULL) return;
    gty_owned_bytes_destroy(&payload->storage); payload->bytes=(vstr){0};
}
