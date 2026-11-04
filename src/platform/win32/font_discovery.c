#include <cleartty/font_discovery.h>
#include "file_win32.h"
#include "../../font/legacy_internal.h"
#include "../../font/source_internal.h"
#include "../../font/ft_memory.h"
#include <salts_unicode.h>
#include <windows.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_TRUETYPE_TABLES_H
#include <string.h>

enum { GTY_FONT_MAX_BYTES = 64 * 1024 * 1024, GTY_FONT_MAX_NAME_BYTES = 1024 * 1024,
       GTY_FONT_MAX_FACES = 256, GTY_FONT_MAX_ENUM = 1024, GTY_FONT_MAX_STRIKES = 256 };

static uint32_t gty_weight_distance(uint32_t weight, uint32_t requested) {
    return weight > requested ? weight - requested : requested - weight;
}

static gty_status gty_asset_exact_strike(FT_Face face, uint32_t pixels, bool *matches) {
    *matches = true;
    if (FT_IS_SCALABLE(face) && !FT_HAS_SBIX(face)) return GTY_OK;
    if (!FT_HAS_FIXED_SIZES(face) || face->num_fixed_sizes <= 0) return GTY_INVALID_DATA;
    if (face->num_fixed_sizes > GTY_FONT_MAX_STRIKES) return GTY_CAPACITY_EXCEEDED;
    unsigned count = 0u;
    for (int i = 0; i < face->num_fixed_sizes; ++i)
        if (face->available_sizes[i].y_ppem == (FT_Pos)pixels*64) ++count;
    if (count > 1u) return GTY_INVALID_DATA;
    *matches = count == 1u; return GTY_OK;
}
/* name_table identifies a GDI face. Empty names retain face0's family/style.
 * pixels0 is the explicit legacy weight-only operation, not a default size. */
static gty_status gty_asset_select(stl_allocator allocator, gty_font_asset *asset, uint32_t requested, vstr name_table, uint32_t pixels) {
    FT_Library library = NULL;
    FT_Face base = NULL, face = NULL;
    FT_Long index, count;
    uint32_t best_distance = UINT32_MAX, best_weight = UINT32_MAX, best_index = 0u;
    uint8_t *candidate_name = NULL; size_t candidate_bytes = 0u;
    gty_ft_memory memory; gty_ft_memory_init(&memory, allocator);
    gty_font_decoded bdf_backend = {0};
    FT_Error error;
    bool best_bitmap = false, ambiguous = false;
    gty_fnt_container winfonts;
    gty_status status = gty_font_collect_winfont(allocator,asset->bytes,&winfonts);
    if (status != GTY_OK) return status;
    status = gty_font_prepare_bdf(allocator,asset->bytes,&bdf_backend);
    if (status != GTY_OK) return status;
    const FT_Byte *decoder_bytes = winfonts.count ? (const FT_Byte *)winfonts.fonts[0].bytes.data : (const FT_Byte *)(bdf_backend.bytes.data != NULL ? bdf_backend.bytes.data : asset->bytes.data);
    size_t decoder_length = winfonts.count ? winfonts.fonts[0].bytes.len : bdf_backend.bytes.data != NULL ? bdf_backend.bytes.len : asset->bytes.len;
    status = GTY_INVALID_DATA;
    error = FT_New_Library(&memory.memory, &library);
    if (error != 0) { status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_DEPENDENCY_ERROR; goto cleanup; }
    FT_Add_Default_Modules(library); if (memory.failure != GTY_OK) goto cleanup;
    FT_Set_Default_Properties(library); if (memory.failure != GTY_OK) goto cleanup;
    error = FT_New_Memory_Face(library, decoder_bytes, (FT_Long)decoder_length, 0, &base);
    if (error != 0) { if (error == FT_Err_Out_Of_Memory) status = GTY_OUT_OF_MEMORY; goto cleanup; }
    if (memory.failure != GTY_OK) goto cleanup;
    count = winfonts.count ? (FT_Long)winfonts.count : base->num_faces;
    if (count <= 0) goto cleanup;
    if (count > GTY_FONT_MAX_FACES) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (name_table.len != 0u) {
        void *storage = NULL;
        status = gty_array_allocate(allocator, name_table.len, 1u, &storage, &candidate_bytes);
        if (status != GTY_OK) goto cleanup;
        candidate_name = storage; status = GTY_INVALID_DATA;
    }
    for (index = 0; index < count; ++index) {
        uint32_t weight, distance;
        bool match;
        const FT_Byte *selected_bytes = winfonts.count ? (const FT_Byte *)winfonts.fonts[index].bytes.data : decoder_bytes;
        size_t selected_length = winfonts.count ? winfonts.fonts[index].bytes.len : decoder_length;
        error = FT_New_Memory_Face(library, selected_bytes, (FT_Long)selected_length, winfonts.count ? 0 : index, &face);
        if (error != 0) { if (error == FT_Err_Out_Of_Memory) status = GTY_OUT_OF_MEMORY; goto cleanup; }
        if (memory.failure != GTY_OK) goto cleanup;
        const char *format = FT_Get_Font_Format(face);
        if (format && strcmp(format,"PCF") == 0) {
            gty_font_charset charset = {0}; status = gty_font_pcf_charset(allocator,face,&charset); if (status != GTY_OK) goto cleanup;
            (void)gty_font_charset_close(&charset); status = GTY_INVALID_DATA;
        }
        match = FT_IS_SCALABLE(face) != 0 || ((FT_IS_SFNT(face) || gty_font_is_legacy(face)) && FT_HAS_FIXED_SIZES(face));
        weight = gty_font_physical_weight(face);
        if (weight == 0u) goto cleanup;
        if (name_table.len != 0u) {
            FT_ULong length = 0u;
            /* GDI can expose a variable wght instance while its unmodified
             * OS/2 table still reports the physical default. The exact name
             * table admits the collection face; the font owner applies axes. */
            match = match && (weight == requested || FT_HAS_MULTIPLE_MASTERS(face)) &&
                FT_Load_Sfnt_Table(face, FT_MAKE_TAG('n','a','m','e'), 0, NULL, &length) == 0 && length == name_table.len;
            if (match) match = FT_Load_Sfnt_Table(face, FT_MAKE_TAG('n','a','m','e'), 0,
                (FT_Byte *)candidate_name, &length) == 0 && length == name_table.len &&
                memcmp(candidate_name, name_table.data, length) == 0;
        } else {
            match = match && face->family_name != NULL && base->family_name != NULL &&
                vstr_ieq(vstr_from_cstr(face->family_name), vstr_from_cstr(base->family_name)) &&
                (face->style_flags & FT_STYLE_FLAG_ITALIC) == (base->style_flags & FT_STYLE_FLAG_ITALIC);
        }
        if (memory.failure != GTY_OK) goto cleanup;
        if (weight != requested && !FT_HAS_MULTIPLE_MASTERS(face)) match = false;
        bool bitmap = !FT_IS_SCALABLE(face) || FT_HAS_SBIX(face);
        if (match && pixels != 0u) {
            gty_status admission = gty_asset_exact_strike(face,pixels,&match);
            if (admission != GTY_OK) { status = admission; goto cleanup; }
        }
        distance = gty_weight_distance(weight, requested);
        if (match && (distance < best_distance || (distance == best_distance && weight < best_weight))) {
            best_distance = distance; best_weight = weight; best_index = (uint32_t)index;
            best_bitmap = bitmap; ambiguous = false;
        } else if (match && pixels != 0u && distance == best_distance && weight == best_weight && (bitmap || best_bitmap)) {
            ambiguous = true;
        }
        (void)FT_Done_Face(face); face = NULL;
    }
    if (best_distance == UINT32_MAX || ambiguous) goto cleanup;
    asset->face_index = best_index; asset->weight = best_weight;
    status = GTY_OK;
cleanup:
    if (candidate_name != NULL) allocator.deallocate(allocator.context, candidate_name, candidate_bytes);
    if (face != NULL) (void)FT_Done_Face(face);
    if (base != NULL) (void)FT_Done_Face(base);
    gty_font_source_close(&bdf_backend);
    if (library != NULL) (void)FT_Done_Library(library);
    if (memory.bytes != 0u) abort();
    if (memory.failure != GTY_OK) status = memory.failure;
    return status;
}

static gty_status gty_asset_admit(stl_allocator allocator, uint32_t weight, const gty_font_asset *out) {
    if (!gty_allocator_valid(allocator) || out == NULL || weight < 100u || weight > 1000u) return GTY_INVALID_ARGUMENT;
    if (out->bytes.data != NULL || out->bytes.len != 0u || out->face_index != 0u || out->weight != 0u ||
        out->allocator.context != NULL || out->allocator.allocate != NULL || out->allocator.deallocate != NULL) return GTY_INVALID_STATE;
    return GTY_OK;
}

static gty_status gty_asset_file(stl_allocator allocator, const char *path, uint32_t weight, uint32_t pixels, gty_font_asset *out) {
    gty_font_asset candidate = {0};
    gty_status status = gty_asset_admit(allocator, weight, out);
    const vstr empty = {0};
    if (status != GTY_OK) return status;
    if (path == NULL || path[0] == '\0') return GTY_INVALID_ARGUMENT;
    gty_win32_file file = {0};
    status = gty_win32_read_file(allocator, path, GTY_FONT_MAX_BYTES, &file);
    if (status == GTY_OK) { candidate.bytes = file.bytes; candidate.allocator = file.allocator; file = (gty_win32_file){0}; }
    gty_win32_file_destroy(&file);
    if (status == GTY_OK && candidate.bytes.len == 0u) status = GTY_INVALID_DATA;
    if (status == GTY_OK) {
        gty_font_decoded decoded = {0}; status = gty_font_source_decode(allocator,candidate.bytes,GTY_FONT_SOURCE_BYTES,&decoded);
        if (status == GTY_OK && decoded.bytes.data != NULL) {
            candidate.allocator.deallocate(candidate.allocator.context,(void *)candidate.bytes.data,candidate.bytes.len+1u);
            candidate.bytes = decoded.bytes; candidate.allocator = decoded.allocator;
            decoded = (gty_font_decoded){0};
        }
        gty_font_source_close(&decoded);
    }
    if (status == GTY_OK) status = gty_asset_select(allocator, &candidate, weight, empty,pixels);
    if (status == GTY_OK) *out = candidate;
    else gty_font_asset_destroy(&candidate);
    return status;
}
gty_status gty_font_asset_file(stl_allocator allocator, const char *path, uint32_t weight, gty_font_asset *out) {
    return gty_asset_file(allocator, path,weight,0u,out);
}
gty_status gty_font_asset_file_sized(stl_allocator allocator, const char *path, uint32_t weight, uint32_t pixel_height, gty_font_asset *out) {
    if (pixel_height < 4u || pixel_height > 128u) return GTY_INVALID_ARGUMENT;
    return gty_asset_file(allocator, path,weight,pixel_height,out);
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
    distance = gty_weight_distance(weight, search->weight);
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
    gty_status status = gty_asset_admit(allocator, weight, out);
    if (status != GTY_OK) return status;
    if (!vstr_is_valid(family) || family.len == 0u) return GTY_INVALID_ARGUMENT;
    if (family.len > 4u * (LF_FACESIZE - 1u)) return GTY_CAPACITY_EXCEEDED;
    while (cursor < family.len) {
        salts_unicode_scalar scalar;
        if (salts_unicode_utf8_next(family, &cursor, &scalar) != SALTS_UNICODE_OK ||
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
    if (length > GTY_FONT_MAX_BYTES) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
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
    status = gty_asset_select(allocator, &candidate, weight, vstr_from_buf((const char *)names,names_length),0u);
cleanup:
    if (previous != NULL && previous != HGDI_ERROR) (void)SelectObject(dc, previous);
    if (font != NULL) (void)DeleteObject(font);
    (void)DeleteDC(dc);
    if (names != NULL) allocator.deallocate(allocator.context, names, names_bytes);
    if (status == GTY_OK) *out = candidate;
    else gty_font_asset_destroy(&candidate);
    return status;
}

void gty_font_asset_destroy(gty_font_asset *asset) {
    if (asset == NULL) return;
    if (asset->bytes.data != NULL)
        asset->allocator.deallocate(asset->allocator.context,(void *)asset->bytes.data,asset->bytes.len+1u);
    *asset = (gty_font_asset){0};
}
