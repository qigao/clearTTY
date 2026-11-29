#include <cleartty/font_discovery.h>
#include "file_win32.h"
#include "../font_file_internal.h"
#include "../../font/asset_internal.h"
#include "../../common/allocation_internal.h"
#include <unicode.h>
#include <windows.h>
#include <string.h>

enum { GTY_FONT_MAX_NAME_BYTES = 1024 * 1024, GTY_FONT_MAX_ENUM = 1024 };

gty_status gty_native_font_file_read(stl_allocator allocator, const char *path,
    gty_owned_bytes *out) {
    gty_win32_file file = {0};
    const gty_status status = gty_win32_read_file(allocator, path, GTY_FONT_SOURCE_BYTES, &file);
    if (status == GTY_OK) *out = (gty_owned_bytes){file.bytes, file.allocator};
    return status;
}

typedef struct gty_family_search {
    LOGFONTW selected;
    uint32_t weight, distance, callbacks;
    bool found, exhausted;
} gty_family_search;

static int CALLBACK gty_family_candidate(const LOGFONTW *font, const TEXTMETRICW *metrics,
    DWORD type, LPARAM parameter) {
    gty_family_search *search = (gty_family_search *)parameter;
    uint32_t weight, distance;
    (void)metrics;
    if (++search->callbacks > GTY_FONT_MAX_ENUM) { search->exhausted = true; return 0; }
    if ((type & TRUETYPE_FONTTYPE) == 0u || font->lfItalic || font->lfFaceName[0] == L'@' ||
        font->lfWeight < 100 || font->lfWeight > 1000) return 1;
    weight = (uint32_t)font->lfWeight;
    distance = gty_font_weight_distance(weight, search->weight);
    if (!search->found || distance < search->distance ||
        (distance == search->distance && font->lfWeight < search->selected.lfWeight)) {
        search->selected = *font; search->found = true; search->distance = distance;
    }
    return 1;
}

gty_status gty_font_asset_family(stl_allocator allocator, vstr family, uint32_t weight, gty_font_asset *out) {
    LOGFONTW query = {0};
    gty_family_search search = {0};
    HDC dc = NULL;
    HFONT font = NULL;
    HGDIOBJ previous = NULL;
    wchar_t actual[LF_FACESIZE];
    gty_font_asset candidate = {0};
    uint8_t *names = NULL; size_t names_bytes = 0u;
    size_t cursor = 0u;
    DWORD tag, length, names_length;
    int units;
    gty_status status = gty_font_asset_admit(allocator, weight, out);
    if (status != GTY_OK) return status;
    if (!vstr_is_valid(family) || family.len == 0u) return GTY_INVALID_ARGUMENT;
    if (family.len > 4u * (LF_FACESIZE - 1u)) return GTY_CAPACITY_EXCEEDED;
    while (cursor < family.len) {
        unicode_scalar scalar;
        if (unicode_utf8_next(family, &cursor, &scalar) != SALTS_UNICODE_OK ||
            scalar.value < 32u || (scalar.value >= 0x7fu && scalar.value <= 0x9fu)) return GTY_INVALID_DATA;
    }
    units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family.data, (int)family.len,
        query.lfFaceName, LF_FACESIZE - 1);
    if (units == 0) return GetLastError() == ERROR_INSUFFICIENT_BUFFER ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA;
    query.lfFaceName[units] = L'\0'; query.lfCharSet = DEFAULT_CHARSET;
    dc = CreateCompatibleDC(NULL);
    if (dc == NULL) return GTY_DEPENDENCY_ERROR;
    search.weight = weight;
    (void)EnumFontFamiliesExW(dc, &query, gty_family_candidate, (LPARAM)&search, 0u);
    status = GTY_INVALID_DATA;
    if (search.exhausted) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (!search.found) goto cleanup;
    search.selected.lfHeight = -16;
    search.selected.lfOutPrecision = OUT_TT_ONLY_PRECIS;
    font = CreateFontIndirectW(&search.selected);
    if (font == NULL) { status = GTY_DEPENDENCY_ERROR; goto cleanup; }
    previous = SelectObject(dc, font);
    if (previous == NULL || previous == HGDI_ERROR) { status = GTY_DEPENDENCY_ERROR; goto cleanup; }
    if (GetTextFaceW(dc, LF_FACESIZE, actual) <= 0 ||
        CompareStringOrdinal(actual, -1, search.selected.lfFaceName, -1, TRUE) != CSTR_EQUAL) goto cleanup;
    /* Probe TTC storage explicitly; a plain SFNT has no ttcf table. GetFontData0
     * on a TTC starts at the selected face, whose offsets still reference TTC. */
    tag = 0x66637474u;
    length = GetFontData(dc, tag, 0u, NULL, 0u);
    if (length == GDI_ERROR) { tag = 0u; length = GetFontData(dc, tag, 0u, NULL, 0u); }
    if (length == GDI_ERROR || length == 0u) goto cleanup;
    if (length > GTY_FONT_SOURCE_BYTES) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    names_length = GetFontData(dc, 0x656d616eu, 0u, NULL, 0u);
    if (names_length == GDI_ERROR || names_length == 0u) goto cleanup;
    if (names_length > GTY_FONT_MAX_NAME_BYTES) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    void *face_storage = NULL; size_t face_bytes = 0u;
    status = gty_array_allocate(allocator,(size_t)length+1u,1u,&face_storage,&face_bytes);
    if (status != GTY_OK) goto cleanup;
    candidate.bytes = vstr_from_buf(face_storage,length); candidate.allocator = allocator;
    void *storage = NULL;
    status = gty_array_allocate(allocator, names_length, 1u, &storage, &names_bytes);
    if (status != GTY_OK) goto cleanup;
    names = storage; status = GTY_INVALID_DATA;
    if (GetFontData(dc, tag, 0u, face_storage, length) != length ||
        GetFontData(dc, 0x656d616eu, 0u, names, names_length) != names_length) goto cleanup;
    status = gty_font_asset_select(allocator, &candidate, weight, vstr_from_buf((const char *)names,names_length),0u);
cleanup:
    if (previous != NULL && previous != HGDI_ERROR) (void)SelectObject(dc, previous);
    if (font != NULL) (void)DeleteObject(font);
    (void)DeleteDC(dc);
    if (names != NULL) allocator.deallocate(allocator.context, names, names_bytes);
    if (status == GTY_OK) *out = candidate;
    else gty_font_asset_destroy(&candidate);
    return status;
}

