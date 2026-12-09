#include <cleartty/font_discovery.h>
#include "../../font/asset_internal.h"
#include "../../common/allocation_internal.h"
#include <windows.h>
#include <string.h>

static cleartty_status font_asset_family_native(stl_allocator allocator, vstr family,
    uint32_t weight, cleartty_font_asset *out);

#ifdef CLEARTTY_GCANVAS_FONT_DISCOVERY
#include <gcanvas/font_discovery.h>

typedef struct discovery_heap {
    stl_allocator allocator;
    cleartty_status failure;
} discovery_heap;

static void *discovery_allocate(void *context, size_t size) {
    discovery_heap *heap = context;
    void *memory = NULL;
    const stl_status status = heap->allocator.allocate(heap->allocator.context, size, &memory);
    if (status != STL_OK) {
        heap->failure = status_from_allocation(status);
        return NULL;
    }
    if (memory == NULL) heap->failure = CLEARTTY_INVALID_DATA;
    return memory;
}

static void discovery_deallocate(void *context, void *memory, size_t size) {
    const discovery_heap *heap = context;
    heap->allocator.deallocate(heap->allocator.context, memory, size);
}

static cleartty_status discovery_status(gcanvas_font_status status) {
    switch (status) {
    case GCANVAS_FONT_OK: return CLEARTTY_OK;
    case GCANVAS_FONT_INVALID_ARGUMENT: return CLEARTTY_INVALID_ARGUMENT;
    case GCANVAS_FONT_INVALID_STATE: return CLEARTTY_INVALID_STATE;
    case GCANVAS_FONT_INVALID_DATA: return CLEARTTY_INVALID_DATA;
    case GCANVAS_FONT_CAPACITY_EXCEEDED: return CLEARTTY_CAPACITY_EXCEEDED;
    case GCANVAS_FONT_OUT_OF_MEMORY: return CLEARTTY_OUT_OF_MEMORY;
    case GCANVAS_FONT_IO_ERROR: return CLEARTTY_IO_ERROR;
    case GCANVAS_FONT_DEPENDENCY_ERROR: return CLEARTTY_DEPENDENCY_ERROR;
    }
    return CLEARTTY_DEPENDENCY_ERROR;
}

static cleartty_status font_asset_family_gcanvas(stl_allocator allocator, vstr family,
    uint32_t weight, cleartty_font_asset *out) {

    discovery_heap heap = {allocator, CLEARTTY_OK};
    const gcanvas_font_allocator discovery_allocator = {
        &heap, discovery_allocate, discovery_deallocate
    };
    gcanvas_font_asset asset = {0};
    const gcanvas_font_status status = gcanvas_font_discover(
        discovery_allocator, family.data, family.len, weight, &asset);
    if (heap.failure != CLEARTTY_OK) return heap.failure;
    /* gCanvas requires the requested spelling to match GetTextFaceW.
     * Windows can report the localized name of an accepted family such as
     * SimSun. For a discovery rejection, check the selected native face
     * and exact name table through the existing ClearTTY admission path. */
    if (status == GCANVAS_FONT_INVALID_DATA)
        return font_asset_family_native(allocator, family, weight, out);
    if (status != GCANVAS_FONT_OK) return discovery_status(status);

    /* Discovery returns length+1 bytes from the original allocator. Transfer
     * ownership without retaining the stack-local callback context. */
    *out = (cleartty_font_asset){
        vstr_from_buf((const char *)asset.data, asset.size), allocator,
        asset.face_index, asset.weight
    };
    return CLEARTTY_OK;
}

#endif

enum { FONT_MAX_NAME_BYTES = 1024 * 1024, FONT_MAX_ENUM = 1024 };

typedef struct family_search {
    LOGFONTW selected;
    uint32_t weight, distance, callbacks;
    bool found, exhausted;
} family_search;

static int CALLBACK family_candidate(const LOGFONTW *font, const TEXTMETRICW *metrics,
    DWORD type, LPARAM parameter) {
    family_search *search = (family_search *)parameter;
    uint32_t weight, distance;
    (void)metrics;
    if (++search->callbacks > FONT_MAX_ENUM) { search->exhausted = true; return 0; }
    if ((type & TRUETYPE_FONTTYPE) == 0u || font->lfItalic || font->lfFaceName[0] == L'@' ||
        font->lfWeight < 100 || font->lfWeight > 1000) return 1;
    weight = (uint32_t)font->lfWeight;
    distance = font_weight_distance(weight, search->weight);
    if (!search->found || distance < search->distance ||
        (distance == search->distance && font->lfWeight < search->selected.lfWeight)) {
        search->selected = *font; search->found = true; search->distance = distance;
    }
    return 1;
}

static cleartty_status font_asset_family_native(stl_allocator allocator, vstr family,
    uint32_t weight, cleartty_font_asset *out) {
    LOGFONTW query = {0};
    family_search search = {0};
    HDC dc = NULL;
    HFONT font = NULL;
    HGDIOBJ previous = NULL;
    wchar_t actual[LF_FACESIZE];
    cleartty_font_asset candidate = {0};
    uint8_t *names = NULL; size_t names_bytes = 0u;
    DWORD tag, length, names_length;
    int units;
    cleartty_status status;
    units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family.data, (int)family.len,
        query.lfFaceName, LF_FACESIZE - 1);
    if (units == 0) return GetLastError() == ERROR_INSUFFICIENT_BUFFER ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA;
    query.lfFaceName[units] = L'\0'; query.lfCharSet = DEFAULT_CHARSET;
    dc = CreateCompatibleDC(NULL);
    if (dc == NULL) return CLEARTTY_DEPENDENCY_ERROR;
    search.weight = weight;
    (void)EnumFontFamiliesExW(dc, &query, family_candidate, (LPARAM)&search, 0u);
    status = CLEARTTY_INVALID_DATA;
    if (search.exhausted) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (!search.found) goto cleanup;
    search.selected.lfHeight = -16;
    search.selected.lfOutPrecision = OUT_TT_ONLY_PRECIS;
    font = CreateFontIndirectW(&search.selected);
    if (font == NULL) { status = CLEARTTY_DEPENDENCY_ERROR; goto cleanup; }
    previous = SelectObject(dc, font);
    if (previous == NULL || previous == HGDI_ERROR) { status = CLEARTTY_DEPENDENCY_ERROR; goto cleanup; }
    if (GetTextFaceW(dc, LF_FACESIZE, actual) <= 0 ||
        CompareStringOrdinal(actual, -1, search.selected.lfFaceName, -1, TRUE) != CSTR_EQUAL) goto cleanup;
    /* Probe TTC storage explicitly; a plain SFNT has no ttcf table. GetFontData0
     * on a TTC starts at the selected face, whose offsets still reference TTC. */
    tag = 0x66637474u;
    length = GetFontData(dc, tag, 0u, NULL, 0u);
    if (length == GDI_ERROR) { tag = 0u; length = GetFontData(dc, tag, 0u, NULL, 0u); }
    if (length == GDI_ERROR || length == 0u) goto cleanup;
    if (length > FONT_SOURCE_BYTES) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    names_length = GetFontData(dc, 0x656d616eu, 0u, NULL, 0u);
    if (names_length == GDI_ERROR || names_length == 0u) goto cleanup;
    if (names_length > FONT_MAX_NAME_BYTES) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    void *face_storage = NULL; size_t face_bytes = 0u;
    status = array_allocate(allocator,(size_t)length+1u,1u,&face_storage,&face_bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    candidate.bytes = vstr_from_buf(face_storage,length); candidate.allocator = allocator;
    void *storage = NULL;
    status = array_allocate(allocator, names_length, 1u, &storage, &names_bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    names = storage; status = CLEARTTY_INVALID_DATA;
    if (GetFontData(dc, tag, 0u, face_storage, length) != length ||
        GetFontData(dc, 0x656d616eu, 0u, names, names_length) != names_length) goto cleanup;
    const font_face_query face = {.match=FONT_FACE_NAME_TABLE,.weight=weight,
        .identity=vstr_from_buf((const char *)names,names_length)};
    status = font_asset_select(allocator, &candidate, &face);
cleanup:
    if (previous != NULL && previous != HGDI_ERROR) (void)SelectObject(dc, previous);
    if (font != NULL) (void)DeleteObject(font);
    (void)DeleteDC(dc);
    if (names != NULL) allocator.deallocate(allocator.context, names, names_bytes);
    if (status == CLEARTTY_OK) *out = candidate;
    else cleartty_font_asset_destroy(&candidate);
    return status;
}

cleartty_status cleartty_font_asset_family(stl_allocator allocator, vstr family, uint32_t weight, cleartty_font_asset *out) {
    const cleartty_status admission = font_asset_family_admit(allocator, family, weight, out);
    if (admission != CLEARTTY_OK) return admission;
#ifdef CLEARTTY_GCANVAS_FONT_DISCOVERY
    return font_asset_family_gcanvas(allocator, family, weight, out);
#else
    return font_asset_family_native(allocator, family, weight, out);
#endif
}
