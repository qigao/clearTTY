#include "base64.h"
#include "owned_bytes_internal.h"
#include <libbase64.h>
#include <threads/threads.h>

static cmeta_once_t codec_once=SALTS_ONCE_INIT;
static void codec_initialize(void) {
    struct base64_state state;
    base64_stream_decode_init(&state,0);
}

gty_status gty_base64_decode(stl_allocator allocator,vstr encoded,size_t max_bytes,
    gty_base64_payload *out) {
    if (!gty_allocator_valid(allocator) || out==NULL || !vstr_is_valid(encoded)) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(&out->storage) || out->bytes.data!=NULL || out->bytes.len!=0u) return GTY_INVALID_STATE;
    if (encoded.len==0u) return GTY_INVALID_DATA;
    size_t groups=encoded.len/4u+(encoded.len%4u!=0u);
    size_t capacity=groups*3u; /* ceil(SIZE_MAX/4)*3 <= SIZE_MAX. */
    if (capacity>max_bytes && capacity-max_bytes>2u) return GTY_CAPACITY_EXCEEDED;
    gty_base64_payload candidate={0};
    gty_status status=gty_owned_bytes_allocate(allocator,capacity,SIZE_MAX-1u,&candidate.storage);
    if (status!=GTY_OK) return status;
    cmeta_once(&codec_once,codec_initialize);
    size_t length=0u;
    int result=base64_decode(encoded.data,encoded.len,(char *)candidate.storage.bytes.data,&length,0);
    if (result!=1) status=result==0 ? GTY_INVALID_DATA : GTY_DEPENDENCY_ERROR;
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
