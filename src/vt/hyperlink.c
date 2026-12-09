#include "hyperlink_internal.h"
#include "../common/allocation_internal.h"
#include <string.h>

struct cleartty_hyperlinks { stl_allocator allocator; vstr urls[CLEARTTY_LINK_MAX_SLOTS]; };
_Static_assert(sizeof(cleartty_cell) == 16u, "URL handles preserve cell/history budget");

static bool link_valid(vstr uri) {
    size_t i;
    if (!vstr_is_valid(uri) || !vstr_utf8_valid(uri)) return false;
    for (i = 0u; i < uri.len; ++i) {
        unsigned char c = (unsigned char)uri.data[i];
        if (c < 0x20u || c == 0x7fu || (c == 0xc2u && i + 1u < uri.len &&
            (unsigned char)uri.data[i + 1u] >= 0x80u &&
            (unsigned char)uri.data[i + 1u] <= 0x9fu)) return false;
    }
    return true;
}

void hyperlinks_destroy(struct cleartty_hyperlinks *links) {
    size_t i;
    if (links == NULL) return;
    for (i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) if (links->urls[i].data!=NULL)
        links->allocator.deallocate(links->allocator.context,(void *)links->urls[i].data,links->urls[i].len+1u);
    stl_allocator allocator = links->allocator;
    allocator.deallocate(allocator.context, links, sizeof(*links));
}

/* Valid immutable URI,1..1024 bytes. The table owns this allocation; its vstr
 * is read-only. Never grow/mutate it or free through a borrowing consumer. */
static cleartty_status links_copy_bytes(stl_allocator allocator,vstr uri,vstr *out) {
    void *storage=NULL; size_t bytes=0u;
    cleartty_status status=array_allocate(allocator,uri.len+1u,1u,&storage,&bytes);
    if (status!=CLEARTTY_OK) return status;
    char *data=storage; memcpy(data,uri.data,uri.len); data[uri.len]='\0';
    *out=vstr_from_buf(data,uri.len); return CLEARTTY_OK;
}

cleartty_status cleartty_link_uri_copy(stl_allocator allocator, vstr uri, cleartty_link_uri *out) {
    if (!allocator_valid(allocator) || out==NULL || !vstr_is_valid(uri)) return CLEARTTY_INVALID_ARGUMENT;
    if (out->uri.data!=NULL || out->uri.len!=0u || out->allocator.context!=NULL ||
        out->allocator.allocate!=NULL || out->allocator.deallocate!=NULL) return CLEARTTY_INVALID_STATE;
    if (uri.len>CLEARTTY_LINK_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (uri.len==0u || !link_valid(uri)) return CLEARTTY_INVALID_DATA;
    vstr copy={0};
    cleartty_status status=links_copy_bytes(allocator,uri,&copy);
    if (status==CLEARTTY_OK) *out=(cleartty_link_uri){copy,allocator};
    return status;
}

void cleartty_link_uri_destroy(cleartty_link_uri *uri) {
    if (uri==NULL) return;
    if (uri->uri.data!=NULL) uri->allocator.deallocate(uri->allocator.context,(void *)uri->uri.data,uri->uri.len+1u);
    *uri=(cleartty_link_uri){0};
}

cleartty_status hyperlinks_clone(stl_allocator allocator, const struct cleartty_hyperlinks *source,
                                struct cleartty_hyperlinks **out) {
    struct cleartty_hyperlinks *copy;
    size_t i;
    if (out == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    *out = NULL;
    if (source == NULL) { *out = NULL; return CLEARTTY_OK; }
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(*copy), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    copy = storage; copy->allocator = allocator;
    for (i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) if (source->urls[i].data != NULL) {
        status=links_copy_bytes(allocator,source->urls[i],&copy->urls[i]);
        if (status!=CLEARTTY_OK) { hyperlinks_destroy(copy); return status; }
    }
    *out = copy;
    return CLEARTTY_OK;
}

static void links_mark(const cleartty_cell *cells, size_t count, uint64_t *used) {
    size_t i;
    for (i = 0u; i < count; ++i) {
        unsigned id = cells[i].attrs >> CLEARTTY_ATTR_LINK_SHIFT;
        used[id / 64u] |= UINT64_C(1) << (id % 64u);
    }
}

static void links_mark_used(const cleartty_screen *screen,uint64_t used[64]) {
    uint32_t row;
    unsigned id = screen->active_hyperlink;
    used[id / 64u] |= UINT64_C(1) << (id % 64u);
    links_mark(screen->cells, (size_t)screen->rows * screen->cols, used);
    links_mark(screen->other_cells, (size_t)screen->rows * screen->cols, used);
    for (row = 0u; row < screen->history_count; ++row) {
        uint32_t slot = (screen->history_start + row) % screen->history_capacity;
        links_mark(screen->history_cells + (size_t)slot * screen->cols, screen->cols, used);
    }
}

static void links_collect(struct cleartty_hyperlinks *links,const uint64_t used[64]) {
    for (size_t i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) {
        unsigned id = (unsigned)i + 1u;
        if ((used[id / 64u] & (UINT64_C(1) << (id % 64u))) == 0u) {
            if (links->urls[i].data!=NULL)
                links->allocator.deallocate(links->allocator.context,(void *)links->urls[i].data,links->urls[i].len+1u);
            links->urls[i]=(vstr){0};
        }
    }
}

cleartty_status screen_admit_hyperlink(cleartty_screen *screen,vstr uri,bool *out_rejected) {
    size_t i, vacant = CLEARTTY_LINK_MAX_SLOTS;
    vstr copy;
    *out_rejected=false;
    if (screen == NULL || screen->cells == NULL || !vstr_is_valid(uri)) return CLEARTTY_INVALID_ARGUMENT;
    if (uri.len > CLEARTTY_LINK_MAX_BYTES) { *out_rejected=true; return CLEARTTY_CAPACITY_EXCEEDED; }
    if (!link_valid(uri)) { *out_rejected=true; return CLEARTTY_INVALID_DATA; }
    if (uri.len == 0u) { screen->active_hyperlink = 0u; return CLEARTTY_OK; }
    struct cleartty_hyperlinks *links=screen->hyperlinks;
    if (links == NULL) {
        void *storage = NULL; size_t bytes;
        cleartty_status status = array_allocate(screen->_allocator, 1u, sizeof(*screen->hyperlinks), &storage, &bytes);
        if (status != CLEARTTY_OK) return status;
        links = storage; links->allocator = screen->_allocator;
    }
    for (i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) {
        vstr existing = links->urls[i];
        if (existing.data == NULL) vacant = i;
        else if (vstr_eq(uri, existing)) {
            screen->active_hyperlink = (uint16_t)(i + 1u); return CLEARTTY_OK;
        }
    }
    bool reclaim=vacant==CLEARTTY_LINK_MAX_SLOTS;
    uint64_t used[64]={0};
    if (reclaim) {
        links_mark_used(screen,used);
        for (i = 0u; i < CLEARTTY_LINK_MAX_SLOTS; ++i) {
            unsigned id=(unsigned)i+1u;
            if ((used[id/64u]&(UINT64_C(1)<<(id%64u)))==0u) { vacant=i; break; }
        }
        if (vacant == CLEARTTY_LINK_MAX_SLOTS) { *out_rejected=true; return CLEARTTY_CAPACITY_EXCEEDED; }
    }
    cleartty_status status=links_copy_bytes(links->allocator,uri,&copy);
    if (status!=CLEARTTY_OK) {
        if (screen->hyperlinks==NULL) hyperlinks_destroy(links);
        return status;
    }
    if (reclaim) links_collect(links,used);
    links->urls[vacant] = copy;
    screen->hyperlinks=links;
    screen->active_hyperlink = (uint16_t)(vacant + 1u);
    return CLEARTTY_OK;
}

cleartty_status cleartty_screen_set_hyperlink(cleartty_screen *screen,vstr uri) {
    bool rejected;
    return screen_admit_hyperlink(screen,uri,&rejected);
}

cleartty_status cleartty_screen_copy_hyperlink(const cleartty_screen *screen, uint32_t row, uint32_t col,
                                     char *destination, size_t capacity, size_t *out_length) {
    char plain[CLEARTTY_LINK_MAX_BYTES + 1];
    const cleartty_cell *cell;
    const char *uri = "";
    size_t length;
    unsigned id;
    if (screen == NULL || screen->cells == NULL || row >= screen->rows || col >= screen->cols ||
        out_length == NULL || (destination == NULL && capacity != 0u)) return CLEARTTY_INVALID_ARGUMENT;
    cell = cleartty_screen_view_cell(screen, row, col);
    id = cell->attrs >> CLEARTTY_ATTR_LINK_SHIFT;
    if (id != 0u) {
        if (screen->hyperlinks == NULL || screen->hyperlinks->urls[id - 1u].data == NULL) return CLEARTTY_INVALID_STATE;
        uri = screen->hyperlinks->urls[id - 1u].data;
        length = screen->hyperlinks->urls[id - 1u].len;
    } else {
        cleartty_status status = screen_plain_hyperlink(screen, row, col, plain, &length);
        if (status != CLEARTTY_OK) return status;
        if (length != 0u) uri = plain;
    }
    *out_length = length;
    if (capacity <= length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(destination, uri, length + 1u);
    return CLEARTTY_OK;
}

static bool is_hex_digit(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool cleartty_hyperlink_uri_allowed(vstr uri) {
    static const char prefix[] = "https://";
    size_t i, start, authority;
    if (uri.len > CLEARTTY_LINK_MAX_BYTES || !link_valid(uri)) return false;
    start = uri.len >= 8u && (uri.data[4] == 's' || uri.data[4] == 'S') ? 8u : 7u;
    if (uri.len <= start) return false;
    for (i = 0u; i < start; ++i) {
        unsigned char c = (unsigned char)uri.data[i];
        char expected = start == 7u && i >= 4u ? prefix[i + 1u] : prefix[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        if (c != (unsigned char)expected) return false;
    }
    authority = start;
    while (authority < uri.len && uri.data[authority] != '/' && uri.data[authority] != '?' && uri.data[authority] != '#') ++authority;
    if (authority == start) return false;
    for (i = start; i < uri.len; ++i) {
        unsigned char c = (unsigned char)uri.data[i];
        if (c <= 0x20u || c == '"' || c == '\'' || c == '\\' || c == '<' || c == '>' ||
            (i < authority && c == '@')) return false;
        if (c == '%') {
            if (i + 2u >= uri.len || !is_hex_digit((unsigned char)uri.data[i + 1u]) ||
                !is_hex_digit((unsigned char)uri.data[i + 2u]) || i < authority) return false;
            i += 2u;
        }
    }
    return true;
}

cleartty_status cleartty_hyperlink_open(vstr uri, void *context, cleartty_hyperlink_opener opener) {
    if (opener == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!cleartty_hyperlink_uri_allowed(uri)) return CLEARTTY_INVALID_DATA;
    return opener(context, uri);
}
