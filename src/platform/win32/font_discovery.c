#include <cleartty/font_discovery.h>
#include <gcanvas/font_discovery.h>
#include "file_win32.h"
#include "../../font/legacy_internal.h"
#include "../../font/source_internal.h"
#include "../../font/ft_memory.h"
#include <windows.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include <string.h>

enum { GTY_FONT_MAX_BYTES = 64 * 1024 * 1024,
       GTY_FONT_MAX_FACES = 256, GTY_FONT_MAX_STRIKES = 256,
       GTY_FONT_ALIAS_BYTES = 4 * (LF_FACESIZE - 1) + 1, GTY_FONT_MAX_ENUM = 1024 };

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
/* A zero pixel height requests weight-only file selection. */
static gty_status gty_asset_select(stl_allocator allocator, gty_font_asset *asset,
    uint32_t requested, uint32_t pixels) {
    FT_Library library = NULL;
    FT_Face base = NULL, face = NULL;
    FT_Long index, count;
    uint32_t best_distance = UINT32_MAX, best_weight = UINT32_MAX, best_index = 0u;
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
        match = match && face->family_name != NULL && base->family_name != NULL &&
            vstr_ieq(vstr_from_cstr(face->family_name), vstr_from_cstr(base->family_name)) &&
            (face->style_flags & FT_STYLE_FLAG_ITALIC) == (base->style_flags & FT_STYLE_FLAG_ITALIC);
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
    if (status == GTY_OK) status = gty_asset_select(allocator, &candidate, weight,pixels);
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

typedef struct gty_font_allocator_bridge {
    stl_allocator allocator;
    gty_status failure;
} gty_font_allocator_bridge;

static void *gty_font_discovery_allocate(void *context, size_t size) {
    gty_font_allocator_bridge *bridge = context;
    void *storage = NULL;
    size_t allocated = 0u;
    if (bridge->failure == GTY_OK)
        bridge->failure = gty_array_allocate(bridge->allocator, size, 1u, &storage, &allocated);
    return storage;
}

static void gty_font_discovery_deallocate(void *context, void *data, size_t size) {
    gty_font_allocator_bridge *bridge = context;
    bridge->allocator.deallocate(bridge->allocator.context, data, size);
}

static gty_status gty_font_discovery_status(gcanvas_font_status status) {
    switch (status) {
    case GCANVAS_FONT_OK: return GTY_OK;
    case GCANVAS_FONT_INVALID_ARGUMENT: return GTY_INVALID_ARGUMENT;
    case GCANVAS_FONT_INVALID_STATE: return GTY_INVALID_STATE;
    case GCANVAS_FONT_INVALID_DATA: return GTY_INVALID_DATA;
    case GCANVAS_FONT_CAPACITY_EXCEEDED: return GTY_CAPACITY_EXCEEDED;
    case GCANVAS_FONT_OUT_OF_MEMORY: return GTY_OUT_OF_MEMORY;
    case GCANVAS_FONT_IO_ERROR: return GTY_IO_ERROR;
    case GCANVAS_FONT_DEPENDENCY_ERROR: return GTY_DEPENDENCY_ERROR;
    }
    return GTY_DEPENDENCY_ERROR;
}

typedef struct gty_font_family_search {
    wchar_t family[LF_FACESIZE];
    uint32_t requested, selected;
    unsigned callbacks;
} gty_font_family_search;

static int CALLBACK gty_font_family_candidate(const LOGFONTW *font, const TEXTMETRICW *metrics,
    DWORD type, LPARAM parameter) {
    gty_font_family_search *search = (gty_font_family_search *)parameter;
    (void)metrics;
    if (++search->callbacks > GTY_FONT_MAX_ENUM) return 0;
    if ((type & TRUETYPE_FONTTYPE) == 0u || font->lfItalic || font->lfFaceName[0] == L'@' ||
        font->lfWeight < 100 || font->lfWeight > 1000) return 1;
    uint32_t weight = (uint32_t)font->lfWeight;
    uint32_t distance = gty_weight_distance(weight, search->requested);
    uint32_t best = gty_weight_distance(search->selected, search->requested);
    if (search->selected == 0u || distance < best || (distance == best && weight < search->selected)) {
        memcpy(search->family, font->lfFaceName, sizeof(search->family));
        search->family[LF_FACESIZE - 1] = L'\0';
        search->selected = weight;
    }
    return 1;
}

/* GDI may report a localized family name or a different weight for a variable
 * face. Enumerate the exact family using ClearTTY's established weight order. */
static size_t gty_font_native_family(vstr family, uint32_t weight, char native[GTY_FONT_ALIAS_BYTES],
    bool *alias, uint32_t *native_weight) {
    if (family.len >= GTY_FONT_ALIAS_BYTES) return 0u;
    LOGFONTW query = {0};
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family.data,
        (int)family.len, query.lfFaceName, LF_FACESIZE - 1);
    if (units <= 0 || query.lfFaceName[0] == L'@') return 0u;
    for (int i = 0; i < units; ++i) {
        wchar_t unit = query.lfFaceName[i];
        if (unit < 32 || (unit >= 0x7f && unit <= 0x9f)) return 0u;
    }
    query.lfCharSet = DEFAULT_CHARSET;
    HDC dc = CreateCompatibleDC(NULL);
    if (dc == NULL) return 0u;
    gty_font_family_search search = {.requested = weight};
    (void)EnumFontFamiliesExW(dc, &query, gty_font_family_candidate, (LPARAM)&search, 0u);
    (void)DeleteDC(dc);
    if (search.callbacks > GTY_FONT_MAX_ENUM || search.family[0] == L'\0') return 0u;
    int comparison = CompareStringOrdinal(search.family, -1, query.lfFaceName, -1, TRUE);
    if (comparison == 0) return 0u;
    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, search.family, -1,
        native, GTY_FONT_ALIAS_BYTES, NULL, NULL);
    *alias = comparison != CSTR_EQUAL;
    *native_weight = search.selected;
    return bytes > 1 ? (size_t)(bytes - 1) : 0u;
}

static gty_status gty_font_require_variable(stl_allocator allocator, const gcanvas_font_asset *asset) {
    gty_ft_memory memory;
    gty_ft_memory_init(&memory, allocator);
    FT_Library library = NULL;
    FT_Face face = NULL;
    gty_status status = GTY_DEPENDENCY_ERROR;
    FT_Error error = FT_New_Library(&memory.memory, &library);
    if (error != 0) goto cleanup;
    FT_Add_Default_Modules(library);
    if (memory.failure != GTY_OK) goto cleanup;
    FT_Set_Default_Properties(library);
    if (memory.failure != GTY_OK) goto cleanup;
    error = FT_New_Memory_Face(library, asset->data, (FT_Long)asset->size, (FT_Long)asset->face_index, &face);
    status = error == 0 && FT_HAS_MULTIPLE_MASTERS(face) ? GTY_OK : GTY_INVALID_DATA;
cleanup:
    if (face != NULL) (void)FT_Done_Face(face);
    if (library != NULL) (void)FT_Done_Library(library);
    if (memory.bytes != 0u) abort();
    if (memory.failure != GTY_OK) return memory.failure;
    return error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : status;
}

gty_status gty_font_asset_family(stl_allocator allocator, vstr family, uint32_t weight,
    gty_font_asset *out) {
    gty_status status = gty_asset_admit(allocator, weight, out);
    if (status != GTY_OK) return status;
    if (!vstr_is_valid(family) || family.len == 0u) return GTY_INVALID_ARGUMENT;

    gty_font_allocator_bridge bridge = {allocator, GTY_OK};
    gcanvas_font_allocator discovery_allocator = {
        &bridge, gty_font_discovery_allocate, gty_font_discovery_deallocate
    };
    gcanvas_font_asset asset = {0};
    gcanvas_font_status discovered = gcanvas_font_discover(
        discovery_allocator, family.data, family.len, weight, &asset);
    bool variable_only = false;
    if (discovered == GCANVAS_FONT_INVALID_DATA && bridge.failure == GTY_OK) {
        char native[GTY_FONT_ALIAS_BYTES];
        bool alias = false;
        uint32_t native_weight = 0u;
        size_t bytes = gty_font_native_family(family, weight, native, &alias, &native_weight);
        if (bytes != 0u && alias) discovered = gcanvas_font_discover(
            discovery_allocator, native, bytes, weight, &asset);
        /* The constructor checks the final coordinates, including a wght
         * override. Keep static faces subject to exact weight selection. */
        if (bytes != 0u && native_weight != weight &&
            discovered == GCANVAS_FONT_INVALID_DATA && bridge.failure == GTY_OK) {
            discovered = gcanvas_font_discover(discovery_allocator, native, bytes, native_weight, &asset);
            variable_only = true;
        }
    }
    if (bridge.failure != GTY_OK) {
        gcanvas_font_asset_destroy(&asset);
        return bridge.failure;
    }
    if (discovered != GCANVAS_FONT_OK) return gty_font_discovery_status(discovered);
    if (variable_only) {
        status = gty_font_require_variable(allocator, &asset);
        if (status != GTY_OK) {
            gcanvas_font_asset_destroy(&asset);
            return status;
        }
    }

    /* Transfer the bytes to the original allocator descriptor. The gCanvas
     * callback context only lives through this call. */
    *out = (gty_font_asset){
        vstr_from_buf((const char *)asset.data, asset.size),
        allocator, asset.face_index, asset.weight
    };
    return GTY_OK;
}

void gty_font_asset_destroy(gty_font_asset *asset) {
    if (asset == NULL) return;
    if (asset->bytes.data != NULL)
        asset->allocator.deallocate(asset->allocator.context,(void *)asset->bytes.data,asset->bytes.len+1u);
    *asset = (gty_font_asset){0};
}
