#include "font_family_internal.h"
#include <fontconfig/fontconfig.h>
#include <string.h>

cleartty_status native_font_family_select(vstr family, uint32_t weight, native_font_face *out) {
    char name[125];
    memcpy(name, family.data, family.len);
    name[family.len] = '\0';
    FcConfig *config = FcInitLoadConfigAndFonts();
    if (config == NULL) return CLEARTTY_DEPENDENCY_ERROR;
    FcPattern *request = FcPatternCreate();
    FcPattern *matched = NULL;
    cleartty_status status = CLEARTTY_OUT_OF_MEMORY;
    if (request == NULL) goto cleanup;
    if (!FcPatternAddString(request, FC_FAMILY, (const FcChar8 *)name) ||
        !FcPatternAddInteger(request, FC_WEIGHT, FcWeightFromOpenType((int)weight)) ||
        !FcPatternAddInteger(request, FC_SLANT, FC_SLANT_ROMAN) ||
        !FcPatternAddBool(request, FC_SCALABLE, FcTrue) ||
        !FcConfigSubstitute(config, request, FcMatchPattern)) goto cleanup;
    FcDefaultSubstitute(request);
    FcResult result;
    matched = FcFontMatch(config, request, &result);
    if (matched == NULL) {
        status = result == FcResultNoMatch ? CLEARTTY_INVALID_DATA : CLEARTTY_DEPENDENCY_ERROR;
        goto cleanup;
    }
    status = CLEARTTY_INVALID_DATA;
    bool exact = false;
    for (int i = 0; i < 256; ++i) {
        FcChar8 *actual;
        if (FcPatternGetString(matched, FC_FAMILY, i, &actual) != FcResultMatch) break;
        if (FcStrCmpIgnoreCase(actual, (const FcChar8 *)name) == 0) { exact = true; break; }
    }
    if (!exact) goto cleanup;
    FcChar8 *path, *postscript;
    FcBool scalable;
    int index, slant;
    if (FcPatternGetBool(matched, FC_SCALABLE, 0, &scalable) != FcResultMatch || !scalable ||
        FcPatternGetInteger(matched, FC_SLANT, 0, &slant) != FcResultMatch || slant != FC_SLANT_ROMAN ||
        FcPatternGetInteger(matched, FC_INDEX, 0, &index) != FcResultMatch || index < 0 ||
        FcPatternGetString(matched, FC_FILE, 0, &path) != FcResultMatch ||
        FcPatternGetString(matched, FC_POSTSCRIPT_NAME, 0, &postscript) != FcResultMatch) goto cleanup;
    /* A named instance index is not a physical collection face. */
    if ((unsigned)index >= FONT_ASSET_MAX_FACES) goto cleanup;
    const size_t path_length = strlen((const char *)path), name_length = strlen((const char *)postscript);
    if (path_length == 0u || name_length == 0u) goto cleanup;
    if (path_length >= sizeof(out->path) || name_length >= sizeof(out->postscript)) {
        status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup;
    }
    memcpy(out->path, path, path_length + 1u);
    memcpy(out->postscript, postscript, name_length + 1u);
    out->index = (uint32_t)index;
    status = CLEARTTY_OK;
cleanup:
    if (matched != NULL) FcPatternDestroy(matched);
    if (request != NULL) FcPatternDestroy(request);
    FcConfigDestroy(config);
    return status;
}
