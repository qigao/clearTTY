#include "hyperlink_internal.h"
#include "../common/allocation_internal.h"
#include <string.h>

struct gty_hyperlinks { stl_allocator allocator; vstr urls[GTY_LINK_MAX_SLOTS]; };
_Static_assert(sizeof(gty_cell) == 16u, "URL handles preserve cell/history budget");

static bool gty_link_valid(vstr uri) {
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

void gty_hyperlinks_destroy(struct gty_hyperlinks *links) {
    size_t i;
    if (links == NULL) return;
    for (i = 0u; i < GTY_LINK_MAX_SLOTS; ++i) if (links->urls[i].data!=NULL)
        links->allocator.deallocate(links->allocator.context,(void *)links->urls[i].data,links->urls[i].len+1u);
    stl_allocator allocator = links->allocator;
    allocator.deallocate(allocator.context, links, sizeof(*links));
}

/* Valid immutable URI,1..1024 bytes. The table owns this allocation; its vstr
 * is read-only. Never grow/mutate it or free through a borrowing consumer. */
static gty_status gty_links_copy_bytes(stl_allocator allocator,vstr uri,vstr *out) {
    void *storage=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(allocator,uri.len+1u,1u,&storage,&bytes);
    if (status!=GTY_OK) return status;
    char *data=storage; memcpy(data,uri.data,uri.len); data[uri.len]='\0';
    *out=vstr_from_buf(data,uri.len); return GTY_OK;
}

gty_status gty_link_uri_copy(stl_allocator allocator, vstr uri, gty_link_uri *out) {
    if (!gty_allocator_valid(allocator) || out==NULL || !vstr_is_valid(uri)) return GTY_INVALID_ARGUMENT;
    if (out->uri.data!=NULL || out->uri.len!=0u || out->allocator.context!=NULL ||
        out->allocator.allocate!=NULL || out->allocator.deallocate!=NULL) return GTY_INVALID_STATE;
    if (uri.len>GTY_LINK_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (uri.len==0u || !gty_link_valid(uri)) return GTY_INVALID_DATA;
    vstr copy={0};
    gty_status status=gty_links_copy_bytes(allocator,uri,&copy);
    if (status==GTY_OK) *out=(gty_link_uri){copy,allocator};
    return status;
}

void gty_link_uri_destroy(gty_link_uri *uri) {
    if (uri==NULL) return;
    if (uri->uri.data!=NULL) uri->allocator.deallocate(uri->allocator.context,(void *)uri->uri.data,uri->uri.len+1u);
    *uri=(gty_link_uri){0};
}

gty_status gty_hyperlinks_clone(stl_allocator allocator, const struct gty_hyperlinks *source,
                                struct gty_hyperlinks **out) {
    struct gty_hyperlinks *copy;
    size_t i;
    if (out == NULL || !gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    *out = NULL;
    if (source == NULL) { *out = NULL; return GTY_OK; }
    void *storage = NULL; size_t bytes;
    gty_status status = gty_array_allocate(allocator, 1u, sizeof(*copy), &storage, &bytes);
    if (status != GTY_OK) return status;
    copy = storage; copy->allocator = allocator;
    for (i = 0u; i < GTY_LINK_MAX_SLOTS; ++i) if (source->urls[i].data != NULL) {
        status=gty_links_copy_bytes(allocator,source->urls[i],&copy->urls[i]);
        if (status!=GTY_OK) { gty_hyperlinks_destroy(copy); return status; }
    }
    *out = copy;
    return GTY_OK;
}

static void gty_links_mark(const gty_cell *cells, size_t count, uint64_t *used) {
    size_t i;
    for (i = 0u; i < count; ++i) {
        unsigned id = cells[i].attrs >> GTY_ATTR_LINK_SHIFT;
        used[id / 64u] |= UINT64_C(1) << (id % 64u);
    }
}

static void gty_links_mark_used(const gty_screen *screen,uint64_t used[64]) {
    uint32_t row;
    unsigned id = screen->active_hyperlink;
    used[id / 64u] |= UINT64_C(1) << (id % 64u);
    gty_links_mark(screen->cells, (size_t)screen->rows * screen->cols, used);
    gty_links_mark(screen->other_cells, (size_t)screen->rows * screen->cols, used);
    for (row = 0u; row < screen->history_count; ++row) {
        uint32_t slot = (screen->history_start + row) % screen->history_capacity;
        gty_links_mark(screen->history_cells + (size_t)slot * screen->cols, screen->cols, used);
    }
}

static void gty_links_collect(struct gty_hyperlinks *links,const uint64_t used[64]) {
    for (size_t i = 0u; i < GTY_LINK_MAX_SLOTS; ++i) {
        unsigned id = (unsigned)i + 1u;
        if ((used[id / 64u] & (UINT64_C(1) << (id % 64u))) == 0u) {
            if (links->urls[i].data!=NULL)
                links->allocator.deallocate(links->allocator.context,(void *)links->urls[i].data,links->urls[i].len+1u);
            links->urls[i]=(vstr){0};
        }
    }
}

gty_status gty_screen_admit_hyperlink(gty_screen *screen,vstr uri,bool *out_rejected) {
    size_t i, vacant = GTY_LINK_MAX_SLOTS;
    vstr copy;
    *out_rejected=false;
    if (screen == NULL || screen->cells == NULL || !vstr_is_valid(uri)) return GTY_INVALID_ARGUMENT;
    if (uri.len > GTY_LINK_MAX_BYTES) { *out_rejected=true; return GTY_CAPACITY_EXCEEDED; }
    if (!gty_link_valid(uri)) { *out_rejected=true; return GTY_INVALID_DATA; }
    if (uri.len == 0u) { screen->active_hyperlink = 0u; return GTY_OK; }
    struct gty_hyperlinks *links=screen->hyperlinks;
    if (links == NULL) {
        void *storage = NULL; size_t bytes;
        gty_status status = gty_array_allocate(screen->_allocator, 1u, sizeof(*screen->hyperlinks), &storage, &bytes);
        if (status != GTY_OK) return status;
        links = storage; links->allocator = screen->_allocator;
    }
    for (i = 0u; i < GTY_LINK_MAX_SLOTS; ++i) {
        vstr existing = links->urls[i];
        if (existing.data == NULL) vacant = i;
        else if (vstr_eq(uri, existing)) {
            screen->active_hyperlink = (uint16_t)(i + 1u); return GTY_OK;
        }
    }
    bool reclaim=vacant==GTY_LINK_MAX_SLOTS;
    uint64_t used[64]={0};
    if (reclaim) {
        gty_links_mark_used(screen,used);
        for (i = 0u; i < GTY_LINK_MAX_SLOTS; ++i) {
            unsigned id=(unsigned)i+1u;
            if ((used[id/64u]&(UINT64_C(1)<<(id%64u)))==0u) { vacant=i; break; }
        }
        if (vacant == GTY_LINK_MAX_SLOTS) { *out_rejected=true; return GTY_CAPACITY_EXCEEDED; }
    }
    gty_status status=gty_links_copy_bytes(links->allocator,uri,&copy);
    if (status!=GTY_OK) {
        if (screen->hyperlinks==NULL) gty_hyperlinks_destroy(links);
        return status;
    }
    if (reclaim) gty_links_collect(links,used);
    links->urls[vacant] = copy;
    screen->hyperlinks=links;
    screen->active_hyperlink = (uint16_t)(vacant + 1u);
    return GTY_OK;
}

gty_status gty_screen_set_hyperlink(gty_screen *screen,vstr uri) {
    bool rejected;
    return gty_screen_admit_hyperlink(screen,uri,&rejected);
}

gty_status gty_screen_copy_hyperlink(const gty_screen *screen, uint32_t row, uint32_t col,
                                     char *destination, size_t capacity, size_t *out_length) {
    char plain[GTY_LINK_MAX_BYTES + 1];
    const gty_cell *cell;
    const char *uri = "";
    size_t length;
    unsigned id;
    if (screen == NULL || screen->cells == NULL || row >= screen->rows || col >= screen->cols ||
        out_length == NULL || (destination == NULL && capacity != 0u)) return GTY_INVALID_ARGUMENT;
    cell = gty_screen_view_cell(screen, row, col);
    id = cell->attrs >> GTY_ATTR_LINK_SHIFT;
    if (id != 0u) {
        if (screen->hyperlinks == NULL || screen->hyperlinks->urls[id - 1u].data == NULL) return GTY_INVALID_STATE;
        uri = screen->hyperlinks->urls[id - 1u].data;
        length = screen->hyperlinks->urls[id - 1u].len;
    } else {
        gty_status status = gty_screen_plain_hyperlink(screen, row, col, plain, &length);
        if (status != GTY_OK) return status;
        if (length != 0u) uri = plain;
    }
    *out_length = length;
    if (capacity <= length) return GTY_CAPACITY_EXCEEDED;
    memcpy(destination, uri, length + 1u);
    return GTY_OK;
}

static bool gty_hex(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool gty_hyperlink_uri_allowed(vstr uri) {
    static const char prefix[] = "https://";
    size_t i, start, authority;
    if (uri.len > GTY_LINK_MAX_BYTES || !gty_link_valid(uri)) return false;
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
            if (i + 2u >= uri.len || !gty_hex((unsigned char)uri.data[i + 1u]) ||
                !gty_hex((unsigned char)uri.data[i + 2u]) || i < authority) return false;
            i += 2u;
        }
    }
    return true;
}

gty_status gty_hyperlink_open(vstr uri, void *context, gty_hyperlink_opener opener) {
    if (opener == NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_hyperlink_uri_allowed(uri)) return GTY_INVALID_DATA;
    return opener(context, uri);
}
