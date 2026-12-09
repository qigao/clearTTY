#include "asset_internal.h"
#include "legacy_internal.h"
#include "ft_memory.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_TRUETYPE_TABLES_H
#include <string.h>

static cleartty_status asset_exact_strike(FT_Face face, uint32_t pixels, bool *matches) {
    *matches = true;
    if (FT_IS_SCALABLE(face) && !FT_HAS_SBIX(face)) return CLEARTTY_OK;
    if (!FT_HAS_FIXED_SIZES(face) || face->num_fixed_sizes <= 0) return CLEARTTY_INVALID_DATA;
    if (face->num_fixed_sizes > FONT_ASSET_MAX_STRIKES) return CLEARTTY_CAPACITY_EXCEEDED;
    unsigned count = 0u;
    for (int i = 0; i < face->num_fixed_sizes; ++i)
        if (face->available_sizes[i].y_ppem == (FT_Pos)pixels*64) ++count;
    if (count > 1u) return CLEARTTY_INVALID_DATA;
    *matches = count == 1u; return CLEARTTY_OK;
}
cleartty_status font_asset_select(stl_allocator allocator, cleartty_font_asset *asset,
    const font_face_query *query) {
    const uint32_t requested = query->weight, pixels = query->pixels;
    const vstr name_table = query->match == FONT_FACE_NAME_TABLE ? query->identity : (vstr){0};
    bool postscript_seen = false;
    FT_Library library = NULL;
    FT_Face base = NULL, face = NULL;
    FT_Long index, count;
    uint32_t best_distance = UINT32_MAX, best_weight = UINT32_MAX, best_index = 0u;
    uint8_t *candidate_name = NULL; size_t candidate_bytes = 0u;
    ft_memory_owner memory; ft_memory_init(&memory, allocator);
    font_decoded bdf_backend = {0};
    FT_Error error;
    bool best_bitmap = false, ambiguous = false;
    fnt_container winfonts;
    cleartty_status status = font_collect_winfont(allocator,asset->bytes,&winfonts);
    if (status != CLEARTTY_OK) return status;
    status = font_prepare_bdf(allocator,asset->bytes,&bdf_backend);
    if (status != CLEARTTY_OK) return status;
    const FT_Byte *decoder_bytes = winfonts.count ? (const FT_Byte *)winfonts.fonts[0].bytes.data : (const FT_Byte *)(bdf_backend.bytes.data != NULL ? bdf_backend.bytes.data : asset->bytes.data);
    size_t decoder_length = winfonts.count ? winfonts.fonts[0].bytes.len : bdf_backend.bytes.data != NULL ? bdf_backend.bytes.len : asset->bytes.len;
    status = CLEARTTY_INVALID_DATA;
    error = FT_New_Library(&memory.memory, &library);
    if (error != 0) { status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_DEPENDENCY_ERROR; goto cleanup; }
    FT_Add_Default_Modules(library); if (memory.failure != CLEARTTY_OK) goto cleanup;
    FT_Set_Default_Properties(library); if (memory.failure != CLEARTTY_OK) goto cleanup;
    error = FT_New_Memory_Face(library, decoder_bytes, (FT_Long)decoder_length, 0, &base);
    if (error != 0) { if (error == FT_Err_Out_Of_Memory) status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
    if (memory.failure != CLEARTTY_OK) goto cleanup;
    count = winfonts.count ? (FT_Long)winfonts.count : base->num_faces;
    if (count <= 0) goto cleanup;
    if (count > FONT_ASSET_MAX_FACES) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (query->match == FONT_FACE_POSTSCRIPT && query->index != UINT32_MAX && query->index >= (uint32_t)count) goto cleanup;
    if (name_table.len != 0u) {
        void *storage = NULL;
        status = array_allocate(allocator, name_table.len, 1u, &storage, &candidate_bytes);
        if (status != CLEARTTY_OK) goto cleanup;
        candidate_name = storage; status = CLEARTTY_INVALID_DATA;
    }
    for (index = 0; index < count; ++index) {
        uint32_t weight, distance;
        bool match;
        if (query->match == FONT_FACE_POSTSCRIPT && query->index != UINT32_MAX && (uint32_t)index != query->index) continue;
        const FT_Byte *selected_bytes = winfonts.count ? (const FT_Byte *)winfonts.fonts[index].bytes.data : decoder_bytes;
        size_t selected_length = winfonts.count ? winfonts.fonts[index].bytes.len : decoder_length;
        error = FT_New_Memory_Face(library, selected_bytes, (FT_Long)selected_length, winfonts.count ? 0 : index, &face);
        if (error != 0) { if (error == FT_Err_Out_Of_Memory) status = CLEARTTY_OUT_OF_MEMORY; goto cleanup; }
        if (memory.failure != CLEARTTY_OK) goto cleanup;
        if (query->match == FONT_FACE_POSTSCRIPT) {
            const char *name = FT_Get_Postscript_Name(face);
            if (name == NULL || !vstr_eq(vstr_from_cstr(name), query->identity)) {
                (void)FT_Done_Face(face); face = NULL;
                continue;
            }
            if (postscript_seen || !FT_IS_SFNT(face) || !FT_IS_SCALABLE(face) ||
                (face->style_flags & FT_STYLE_FLAG_ITALIC)) {
                status = CLEARTTY_INVALID_DATA; goto cleanup;
            }
            postscript_seen = true;
        }
        const char *format = FT_Get_Font_Format(face);
        if (format && strcmp(format,"PCF") == 0) {
            font_charset charset = {0}; status = font_pcf_charset(allocator,face,&charset); if (status != CLEARTTY_OK) goto cleanup;
            (void)font_charset_close(&charset); status = CLEARTTY_INVALID_DATA;
        }
        match = FT_IS_SCALABLE(face) != 0 || ((FT_IS_SFNT(face) || font_is_legacy(face)) && FT_HAS_FIXED_SIZES(face));
        weight = font_physical_weight(face);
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
        } else if (query->match == FONT_FACE_FILE) {
            match = match && face->family_name != NULL && base->family_name != NULL &&
                vstr_ieq(vstr_from_cstr(face->family_name), vstr_from_cstr(base->family_name)) &&
                (face->style_flags & FT_STYLE_FLAG_ITALIC) == (base->style_flags & FT_STYLE_FLAG_ITALIC);
        }
        if (memory.failure != CLEARTTY_OK) goto cleanup;
        if (weight != requested && !FT_HAS_MULTIPLE_MASTERS(face)) match = false;
        bool bitmap = !FT_IS_SCALABLE(face) || FT_HAS_SBIX(face);
        if (match && pixels != 0u) {
            cleartty_status admission = asset_exact_strike(face,pixels,&match);
            if (admission != CLEARTTY_OK) { status = admission; goto cleanup; }
        }
        distance = font_weight_distance(weight, requested);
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
    status = CLEARTTY_OK;
cleanup:
    if (candidate_name != NULL) allocator.deallocate(allocator.context, candidate_name, candidate_bytes);
    if (face != NULL) (void)FT_Done_Face(face);
    if (base != NULL) (void)FT_Done_Face(base);
    font_source_close(&bdf_backend);
    if (library != NULL) (void)FT_Done_Library(library);
    if (memory.bytes != 0u) abort();
    if (memory.failure != CLEARTTY_OK) status = memory.failure;
    return status;
}

cleartty_status font_asset_admit(stl_allocator allocator, uint32_t weight, const cleartty_font_asset *out) {
    if (!allocator_valid(allocator) || out == NULL || weight < 100u || weight > 1000u) return CLEARTTY_INVALID_ARGUMENT;
    if (out->bytes.data != NULL || out->bytes.len != 0u || out->face_index != 0u || out->weight != 0u ||
        out->allocator.context != NULL || out->allocator.allocate != NULL || out->allocator.deallocate != NULL) return CLEARTTY_INVALID_STATE;
    return CLEARTTY_OK;
}

cleartty_status font_asset_family_admit(stl_allocator allocator, vstr family,
    uint32_t weight, const cleartty_font_asset *out) {
    cleartty_status status = font_asset_admit(allocator, weight, out);
    if (status != CLEARTTY_OK) return status;
    if (!vstr_is_valid(family) || family.len == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (family.len > 124u) return CLEARTTY_CAPACITY_EXCEEDED;
    vstr remaining = family;
    unsigned units = 0u;
    while (remaining.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&remaining, &scalar) || scalar < 32u ||
            (scalar >= 0x7fu && scalar <= 0x9fu)) return CLEARTTY_INVALID_DATA;
        units += scalar >= 0x10000u ? 2u : 1u;
    }
    return units > 31u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK;
}

void cleartty_font_asset_destroy(cleartty_font_asset *asset) {
    if (asset == NULL) return;
    if (asset->bytes.data != NULL)
        asset->allocator.deallocate(asset->allocator.context,(void *)asset->bytes.data,asset->bytes.len+1u);
    *asset = (cleartty_font_asset){0};
}
