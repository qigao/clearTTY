#ifndef CLEARTTY_BDF_FONT_FIXTURE_H
#define CLEARTTY_BDF_FONT_FIXTURE_H
#include <cmeta/compiler.h>
#include <hb.h>
#include <core/fmt.h>
enum { TEST_BDF_REGULAR,TEST_BDF_BOLD,TEST_BDF_UNKNOWN_WEIGHT,TEST_BDF_UNKNOWN_CHARSET,
    TEST_BDF_SHORT_ROW,TEST_BDF_MISSING_ROW,TEST_BDF_BAD_PADDING,TEST_BDF_DUPLICATE,
    TEST_BDF_BAD_COUNT,TEST_BDF_BAD_ADVANCE,TEST_BDF_NF,TEST_BDF_SURROGATE,
    TEST_BDF_GRAY,TEST_BDF_TRUNCATED,TEST_BDF_BAD_PROPERTY_COUNT,TEST_BDF_DUPLICATE_PROPERTY,
    TEST_BDF_MISSING_M,TEST_BDF_BAD_ASCENT,TEST_BDF_BAD_RESOLUTION,TEST_BDF_BAD_HEX,TEST_BDF_EXTRA_ROW };
/* Authored glyphs, no host font. Exact16ppem; A=(1,4)..(6,9), M advance8,
 * U+4E00 width9/advance16; combining acute width2/advance0 and supplementary smile. */
static hb_blob_t *test_bdf_font(unsigned kind) {
    tstr bytes = tstr_format(
        "STARTFONT 2.1\nFONT -cleartty-Fixture-Regular-R-Normal--16-160-72-72-C-80-ISO10646-1\n"
        "SIZE 16 72 72{}\nFONTBOUNDINGBOX 16 16 -1 -4\nSTARTPROPERTIES {}\n"
        "FONT_ASCENT {}\nFONT_DESCENT 4\nPIXEL_SIZE 16\nPOINT_SIZE 160\nRESOLUTION_X {}\nRESOLUTION_Y 72\n"
        "FAMILY_NAME \"ClearTTY authored bitmap\"\nWEIGHT_NAME \"{}\"\nCHARSET_REGISTRY \"{}\"\nCHARSET_ENCODING \"1\"\n"
        "SPACING \"C\"\nAVERAGE_WIDTH 80\nDEFAULT_CHAR 65\n{}ENDPROPERTIES\nCHARS {}\n"
        "STARTCHAR space\nENCODING 32\nSWIDTH 500 0\nDWIDTH 8 0\nBBX 0 0 0 0\nBITMAP\nENDCHAR\n"
        "STARTCHAR A\nENCODING 65\nSWIDTH 500 0\nDWIDTH {} 0\nBBX 5 5 1 4\nBITMAP\n{}\n88\n{}F8\n88\n{}ENDCHAR\n"
        "STARTCHAR M\nENCODING {}\nSWIDTH 500 0\nDWIDTH 8 0\nBBX 5 5 0 4\nBITMAP\n88\nD8\nA8\n88\n88\nENDCHAR\n"
        "STARTCHAR wide\nENCODING 19968\nSWIDTH 1000 0\nDWIDTH 16 0\nBBX 9 2 1 4\nBITMAP\nFF80\nFF80\nENDCHAR\n"
        "STARTCHAR acute\nENCODING 769\nSWIDTH 0 0\nDWIDTH 0 0\nBBX 2 2 -1 10\nBITMAP\n40\n80\nENDCHAR\n"
        "STARTCHAR supplementary\nENCODING {}\nSWIDTH 1000 0\nDWIDTH 16 0\nBBX 5 5 1 4\nBITMAP\n70\n88\nA8\nD8\n70\nENDCHAR\n{}",
        kind == TEST_BDF_GRAY ? " 8" : "", kind == TEST_BDF_BAD_PROPERTY_COUNT ? 14 : kind == TEST_BDF_DUPLICATE_PROPERTY ? 14 : 13,
        kind == TEST_BDF_BAD_ASCENT ? 11 : 12,kind == TEST_BDF_BAD_RESOLUTION ? 96 : 72,
        kind == TEST_BDF_BOLD ? "Bold" : kind == TEST_BDF_UNKNOWN_WEIGHT ? "Unknown" : "Regular",
        kind == TEST_BDF_UNKNOWN_CHARSET ? "UNKNOWN" : "ISO10646", kind == TEST_BDF_DUPLICATE_PROPERTY ? "FONT_ASCENT 12\n" : "",
        kind == TEST_BDF_BAD_COUNT ? 7 : 6, kind == TEST_BDF_BAD_ADVANCE ? 9 : 8,
        kind == TEST_BDF_SHORT_ROW ? "7" : kind == TEST_BDF_BAD_PADDING ? "71" : kind == TEST_BDF_BAD_HEX ? "GG" : "70",
        kind == TEST_BDF_MISSING_ROW ? "" : "88\n",kind == TEST_BDF_EXTRA_ROW ? "88\n" : "",
        kind == TEST_BDF_DUPLICATE ? 65 : kind == TEST_BDF_MISSING_M ? 78 : 77,
        kind == TEST_BDF_NF ? 0xe0b0 : kind == TEST_BDF_SURROGATE ? 0xd800 : 0x1f600,
        kind == TEST_BDF_TRUNCATED ? "" : "ENDFONT\n");
    if (bytes == NULL) return NULL;
    hb_blob_t *blob = hb_blob_create(bytes,(unsigned)tstr_len(bytes),HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
    tstr_free(bytes);
    if (hb_blob_get_length(blob) == 0u) { hb_blob_destroy(blob); return NULL; }
    return blob;
}
enum { TEST_BDF_DEPTH_GOOD,TEST_BDF_DEPTH_INVALID,TEST_BDF_DEPTH_EXTRA_SIZE,
    TEST_BDF_DEPTH_PADDING,TEST_BDF_DEPTH_SHORT,TEST_BDF_DEPTH_LONG,
    TEST_BDF_DEPTH_MISSING_ROW,TEST_BDF_DEPTH_EXTRA_ROW,TEST_BDF_DEPTH_PROPERTY,
    TEST_BDF_DEPTH_DUPLICATE_GLOBAL,TEST_BDF_DEPTH_MISSING_METRIC,
    TEST_BDF_DEPTH_VERTICAL,TEST_BDF_DEPTH_VERSION,TEST_BDF_DEPTH_GLOBAL_WIDTH,
    TEST_BDF_DEPTH_DUPLICATE_METADATA,TEST_BDF_DEPTH_DUPLICATE_LOCAL,
    TEST_BDF_DEPTH_METRIC_ORDER,TEST_BDF_DEPTH_GLOBAL_VECTOR,
    TEST_BDF_DEPTH_GLOBAL_NEGATIVE,TEST_BDF_DEPTH_GLOBAL_LARGE,TEST_BDF_DEPTH_CONTENT_MIN };
static bool test_bdf_text(tstr *bytes,const char *text) {
    tstr next = tstr_cat(*bytes,text); if (!next) return false; *bytes = next; return true;
}
static bool test_bdf_row(tstr *bytes,const unsigned char *samples,unsigned width,unsigned bpp,unsigned fault) {
    static const char hex[] = "0123456789ABCDEF";
    unsigned count = (width*bpp+7u)/8u;
    for (unsigned i = 0; i < count; ++i) {
        unsigned value = 0u;
        for (unsigned j = 0; j < 8u/bpp; ++j) { unsigned x = i*(8u/bpp)+j; value = (value<<bpp)|(x < width ? samples[x] : 0u); }
        if (fault == TEST_BDF_DEPTH_PADDING && i+1u == count) value |= 1u;
        if (fault == TEST_BDF_DEPTH_SHORT && i+1u == count) break;
        char pair[2] = {hex[value>>4u],hex[value&15u]};
        tstr next = tstr_cat_v(*bytes,vstr_from_buf(pair,2u)); if (!next) return false; *bytes = next;
    }
    return (fault != TEST_BDF_DEPTH_LONG || test_bdf_text(bytes,"00")) && test_bdf_text(bytes,"\n");
}
/* layout0: local metrics;1: both global;2/3: only scalable/device global.
 * Sample values are authored independently of the decoded R8 test oracles. */
static hb_blob_t *test_bdf_depth_font(unsigned bpp,unsigned version,unsigned layout,unsigned fault) {
    static const unsigned char values[4][15] = {
        {0,1,0,1,1,1,0,1,0,0,1,1,0,0,1},
        {0,1,2,3,1,3,2,1,0,2,1,0,3,2,3},
        {0,1,7,15,14,15,8,3,0,2,1,14,15,9,4},
        {0,1,127,255,254,255,128,3,0,2,1,254,255,129,4}};
    unsigned depth = bpp == 1u ? 0u : bpp == 2u ? 1u : bpp == 4u ? 2u : 3u,max = (1u<<bpp)-1u;
    tstr bytes = tstr_format("STARTFONT 2.{}\n{}FONT -cleartty-Fixture-Regular-R-Normal--16-160-72-72-C-80-ISO10646-1\nSIZE 16 72 72 {}{}\nFONTBOUNDINGBOX 16 16 -1 -4\n{}{}{}{}STARTPROPERTIES 14\nFONT_ASCENT 12\nFONT_DESCENT 4\nPIXEL_SIZE 16\nPOINT_SIZE 160\nRESOLUTION_X 72\nRESOLUTION_Y 72\nFAMILY_NAME \"ClearTTY authored grayscale\"\nWEIGHT_NAME \"Regular\"\nCHARSET_REGISTRY \"ISO10646\"\nCHARSET_ENCODING \"1\"\nSPACING \"C\"\nAVERAGE_WIDTH 80\nDEFAULT_CHAR 65\nBITS_PER_PIXEL {}\nENDPROPERTIES\nCHARS 6\n",
        fault == TEST_BDF_DEPTH_VERSION ? 4u : version,version >= 2u ? fault == TEST_BDF_DEPTH_CONTENT_MIN ? "CONTENTVERSION -2147483648\n" : "CONTENTVERSION 42\n" : "",fault == TEST_BDF_DEPTH_INVALID ? 3u : bpp,fault == TEST_BDF_DEPTH_EXTRA_SIZE ? " 1" : "",
        version >= 2u ? fault == TEST_BDF_DEPTH_VERTICAL ? "METRICSSET 2\n" : "METRICSSET 0\n" : "",
        layout == 1u || layout == 2u ? "SWIDTH 500 0\n" : "",layout == 1u || layout == 3u ? fault == TEST_BDF_DEPTH_GLOBAL_WIDTH ? "DWIDTH 9 0\n" : fault == TEST_BDF_DEPTH_GLOBAL_VECTOR ? "DWIDTH 8 1\n" : fault == TEST_BDF_DEPTH_GLOBAL_NEGATIVE ? "DWIDTH -8 0\n" : fault == TEST_BDF_DEPTH_GLOBAL_LARGE ? "DWIDTH 4097 0\n" : "DWIDTH 8 0\n" : "",
        fault == TEST_BDF_DEPTH_DUPLICATE_GLOBAL ? "DWIDTH 8 0\n" : fault == TEST_BDF_DEPTH_DUPLICATE_METADATA ? "CONTENTVERSION 43\n" : "",fault == TEST_BDF_DEPTH_PROPERTY ? 3u : bpp);
    if (!bytes) return NULL;
    static const unsigned encodings[] = {32u,65u,77u,19968u,769u,128512u};
    static const char *const boxes[] = {"BBX 0 0 0 0\nBITMAP\n","BBX 5 3 1 4\nBITMAP\n","BBX 5 1 0 4\nBITMAP\n","BBX 9 1 1 4\nBITMAP\n","BBX 2 1 -1 10\nBITMAP\n","BBX 5 3 1 4\nBITMAP\n"};
    for (unsigned glyph = 0; glyph < 6u; ++glyph) {
        tstr declaration = tstr_format("STARTCHAR glyph{}\nENCODING {}\n",glyph,encodings[glyph]);
        if (!declaration) goto fail;
        bool appended = test_bdf_text(&bytes,declaration); tstr_free(declaration); if (!appended) goto fail;
        bool special = glyph >= 3u;
        const char *scalable = glyph == 4u ? "SWIDTH 0 0\n" : special ? "SWIDTH 1000 0\n" : "SWIDTH 500 0\n";
        const char *device = glyph == 4u ? "DWIDTH 0 0\n" : special ? "DWIDTH 16 0\n" : "DWIDTH 8 0\n";
        if (fault == TEST_BDF_DEPTH_METRIC_ORDER && glyph == 1u && !test_bdf_text(&bytes,device)) goto fail;
        if ((special || layout == 0u || layout == 3u) && !(fault == TEST_BDF_DEPTH_MISSING_METRIC && glyph == 1u) && !test_bdf_text(&bytes,scalable)) goto fail;
        if ((special || layout == 0u || layout == 2u) && !test_bdf_text(&bytes,device)) goto fail;
        if (fault == TEST_BDF_DEPTH_DUPLICATE_LOCAL && glyph == 1u && !test_bdf_text(&bytes,device)) goto fail;
        if (!test_bdf_text(&bytes,boxes[glyph])) goto fail;
        unsigned char full[9]; for (unsigned i = 0; i < 9u; ++i) full[i] = (unsigned char)max;
        if (glyph == 1u || glyph == 5u) {
            for (unsigned row = 0; row < 3u; ++row) {
                if (glyph == 1u && row == 1u && fault == TEST_BDF_DEPTH_MISSING_ROW) continue;
                if (!test_bdf_row(&bytes,values[depth]+row*5u,5u,bpp,glyph == 1u && row == 0u ? fault : TEST_BDF_DEPTH_GOOD)) goto fail;
            }
            if (glyph == 1u && fault == TEST_BDF_DEPTH_EXTRA_ROW && !test_bdf_row(&bytes,values[depth],5u,bpp,TEST_BDF_DEPTH_GOOD)) goto fail;
        } else if (glyph && !test_bdf_row(&bytes,full,glyph == 3u ? 9u : glyph == 4u ? 2u : 5u,bpp,TEST_BDF_DEPTH_GOOD)) goto fail;
        if (!test_bdf_text(&bytes,"ENDCHAR\n")) goto fail;
    }
    if (!test_bdf_text(&bytes,"ENDFONT\n")) goto fail;
    hb_blob_t *blob = hb_blob_create(bytes,(unsigned)tstr_len(bytes),HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
    tstr_free(bytes); if (!hb_blob_get_length(blob)) { hb_blob_destroy(blob); return NULL; } return blob;
fail:
    tstr_free(bytes); return NULL;
}
enum {
    TEST_BDF_DUAL_GOOD,TEST_BDF_DUAL_MISSING_SCALABLE,TEST_BDF_DUAL_MISSING_DEVICE,
    TEST_BDF_DUAL_MISSING_VECTOR,TEST_BDF_DUAL_DUPLICATE_SCALABLE,
    TEST_BDF_DUAL_DUPLICATE_DEVICE,TEST_BDF_DUAL_DUPLICATE_VECTOR,
    TEST_BDF_DUAL_DUPLICATE_GLOBAL,TEST_BDF_DUAL_BAD_SCALABLE,
    TEST_BDF_DUAL_BAD_DEVICE,TEST_BDF_DUAL_BAD_VECTOR,TEST_BDF_DUAL_FRACTION_DEVICE,
    TEST_BDF_DUAL_OVERFLOW,TEST_BDF_DUAL_EXTRA,TEST_BDF_DUAL_MODE_ZERO,
    TEST_BDF_DUAL_MODE_ONE,TEST_BDF_DUAL_MODE_UNKNOWN,TEST_BDF_DUAL_DUPLICATE_MODE,
    TEST_BDF_DUAL_AFTER_BOX,TEST_BDF_DUAL_BEFORE_ENCODING,TEST_BDF_DUAL_PARTIAL_OVERRIDE,
    TEST_BDF_DUAL_UNSELECTED_BAD,TEST_BDF_DUAL_BAD_GLOBAL,TEST_BDF_DUAL_BAD_VERSION,
    TEST_BDF_DUAL_ANISOTROPIC,TEST_BDF_DUAL_ORIGIN_EDGE
};
/* Bits0..2 select global scalable/device/origin values. Layout8 overrides all
 * three on individual glyphs, including oblique and zero advances. Only vertical
 * records differ from the independent authored horizontal/depth fixture. */
static hb_blob_t *test_bdf_dual_font(unsigned bpp,unsigned version,unsigned layout,unsigned fault) {
    hb_blob_t *base = test_bdf_depth_font(bpp,version,layout%4u,TEST_BDF_DEPTH_GOOD); if (!base) return NULL;
    unsigned length; const char *data = hb_blob_get_data(base,&length); vstr rest = vstr_from_buf(data,length); tstr bytes = tstr_new(); if (!bytes) { hb_blob_destroy(base); return NULL; }
    unsigned globals = layout == 8u ? 7u : layout,glyph = 0u; bool inside = false;
    if (fault >= TEST_BDF_DUAL_MISSING_SCALABLE && fault <= TEST_BDF_DUAL_MISSING_VECTOR) globals &= ~(1u<<(fault-TEST_BDF_DUAL_MISSING_SCALABLE));
    while (rest.len) {
        vstr line = vstr_split_next(&rest,vstr_from_cstr("\n"));
        if (fault == TEST_BDF_DUAL_ANISOTROPIC) {
            if (vstr_starts_with(line,vstr_from_cstr("SIZE "))) { tstr size = tstr_format("SIZE 16 144 72 {}\n",bpp); if (!size) goto fail; bool appended = test_bdf_text(&bytes,size); tstr_free(size); if (!appended) goto fail; continue; }
            if (vstr_eq(line,vstr_from_cstr("RESOLUTION_X 72"))) line = vstr_from_cstr("RESOLUTION_X 144");
            if (vstr_eq(line,vstr_from_cstr("SWIDTH 500 0"))) line = vstr_from_cstr("SWIDTH 250 0");
            if (vstr_eq(line,vstr_from_cstr("SWIDTH 1000 0"))) line = vstr_from_cstr("SWIDTH 500 0");
        }
        if (vstr_starts_with(line,vstr_from_cstr("METRICSSET "))) {
            const char *mode = fault == TEST_BDF_DUAL_MODE_ZERO ? "METRICSSET 0\n" : fault == TEST_BDF_DUAL_MODE_ONE ? "METRICSSET 1\n" : fault == TEST_BDF_DUAL_MODE_UNKNOWN ? "METRICSSET 3\n" : "METRICSSET 2\n";
            if (!test_bdf_text(&bytes,mode) || (fault == TEST_BDF_DUAL_DUPLICATE_MODE && !test_bdf_text(&bytes,mode))) goto fail;
            static const char *values[] = {"SWIDTH1 0 -1000\n","DWIDTH1 0 -16\n","VVECTOR 4 12\n"};
            for (unsigned i = 0u; i < 3u; ++i) if (globals&(1u<<i)) { if (!test_bdf_text(&bytes,fault == TEST_BDF_DUAL_BAD_GLOBAL && i == 1u ? "DWIDTH1 0 -4097\n" : values[i])) goto fail; }
            if (fault == TEST_BDF_DUAL_DUPLICATE_GLOBAL && !test_bdf_text(&bytes,"VVECTOR 4 12\nVVECTOR 4 12\n")) goto fail;
            continue;
        }
        if (vstr_starts_with(line,vstr_from_cstr("STARTFONT ")) && fault == TEST_BDF_DUAL_BAD_VERSION) line = vstr_from_cstr("STARTFONT 2.1");
        bool box = vstr_starts_with(line,vstr_from_cstr("BBX "));
        bool early = fault == TEST_BDF_DUAL_BEFORE_ENCODING && vstr_starts_with(line,vstr_from_cstr("ENCODING "));
        if (box && fault == TEST_BDF_DUAL_AFTER_BOX) { tstr after = tstr_cat_v(bytes,line); if (!after) goto fail; bytes = after; if (!test_bdf_text(&bytes,"\nSWIDTH1 0 -1000\n")) goto fail; continue; }
        if (inside && (box || early)) {
            bool override = layout == 8u && (glyph == 1u || glyph == 4u || fault == TEST_BDF_DUAL_BAD_GLOBAL),bad = glyph == (fault == TEST_BDF_DUAL_UNSELECTED_BAD ? 5u : 1u);
            const char *values[] = {"SWIDTH1 0 -1000\n","DWIDTH1 0 -16\n","VVECTOR 4 12\n"};
            if (override) {
                values[0] = glyph == 4u ? "SWIDTH1 0 0\n" : fault == TEST_BDF_DUAL_ANISOTROPIC ? version == 3u ? "SWIDTH1 -94 -1063\n" : "SWIDTH1 94 -1063\n" : version == 3u ? "SWIDTH1 -188 -1063\n" : "SWIDTH1 188 -1063\n";
                values[1] = glyph == 4u ? "DWIDTH1 0 0\n" : version == 3u ? "DWIDTH1 -3 -17\n" : "DWIDTH1 3 -17\n";
                values[2] = fault == TEST_BDF_DUAL_ORIGIN_EDGE ? "VVECTOR -4096 4096\n" : "VVECTOR -4 14\n";
            }
            if (bad) {
                if (fault == TEST_BDF_DUAL_BAD_SCALABLE || fault == TEST_BDF_DUAL_UNSELECTED_BAD) values[0] = "SWIDTH1 0 -999\n";
                if (fault == TEST_BDF_DUAL_BAD_DEVICE) values[1] = "DWIDTH1 0 -4097\n";
                if (fault == TEST_BDF_DUAL_BAD_VECTOR) values[2] = "VVECTOR -4097 12\n";
                if (fault == TEST_BDF_DUAL_FRACTION_DEVICE) values[1] = "DWIDTH1 0 -16.5\n";
                if (fault == TEST_BDF_DUAL_OVERFLOW) values[2] = "VVECTOR 2147483648 12\n";
                if (fault == TEST_BDF_DUAL_EXTRA) values[2] = "VVECTOR 4 12 0\n";
            }
            for (unsigned i = 0u; i < 3u; ++i) {
                if (fault == TEST_BDF_DUAL_MISSING_SCALABLE+i) continue;
                if (!(globals&(1u<<i)) || override || (bad && fault >= TEST_BDF_DUAL_BAD_SCALABLE && fault <= TEST_BDF_DUAL_EXTRA) || (bad && fault == TEST_BDF_DUAL_UNSELECTED_BAD)) {
                    if (!test_bdf_text(&bytes,values[i])) goto fail;
                    if (bad && fault == TEST_BDF_DUAL_DUPLICATE_SCALABLE+i && !test_bdf_text(&bytes,values[i])) goto fail;
                }
            }
            if (bad && fault == TEST_BDF_DUAL_PARTIAL_OVERRIDE && !test_bdf_text(&bytes,"DWIDTH1 0 -18\n")) goto fail;
        }
        tstr next = tstr_cat_v(bytes,line); if (!next) goto fail; bytes = next; if (!test_bdf_text(&bytes,"\n")) goto fail;
        if (vstr_starts_with(line,vstr_from_cstr("STARTCHAR "))) inside = true;
        if (vstr_eq(line,vstr_from_cstr("ENDCHAR"))) { inside = false; ++glyph; }
    }
    hb_blob_destroy(base); base = NULL; hb_blob_t *blob = hb_blob_create(bytes,(unsigned)tstr_len(bytes),HB_MEMORY_MODE_DUPLICATE,NULL,NULL); tstr_free(bytes); if (!hb_blob_get_length(blob)) { hb_blob_destroy(blob); return NULL; } return blob;
fail:
    hb_blob_destroy(base); tstr_free(bytes); return NULL;
}
/* Profiles0..2 are horizontal2.1/2.2/2.3;3..5 exercise dual-writing
 * local/default/override and anisotropic source declarations. The integer
 * fixture remains the independent device/bitmap reference. */
static hb_blob_t *test_bdf_decimal_base(unsigned bpp,unsigned profile) {
    return profile < 3u ? test_bdf_depth_font(bpp,profile+1u,profile,TEST_BDF_DEPTH_GOOD) : test_bdf_dual_font(bpp,profile == 3u ? 2u : 3u,profile == 3u ? 0u : 8u,profile == 5u ? TEST_BDF_DUAL_ANISOTROPIC : TEST_BDF_DUAL_GOOD);
}
static hb_blob_t *test_bdf_decimal_font(unsigned bpp,unsigned profile,unsigned variant) {
    static const char *keys[] = {"SWIDTH 500 0","SWIDTH 1000 0","SWIDTH 250 0","SWIDTH 0 0","SWIDTH1 0 -1000","SWIDTH1 0 0","SWIDTH1 -188 -1063","SWIDTH1 188 -1063","SWIDTH1 -94 -1063","SWIDTH1 94 -1063"};
    static const char *values[][10] = {
        {"SWIDTH 500.25 -0.000","SWIDTH 1000.25 0.0","SWIDTH 250.25 0.0","SWIDTH .125 0.000","SWIDTH1 .25 -1000.25","SWIDTH1 -.25 .25","SWIDTH1 -187.5 -1062.5","SWIDTH1 187.5 -1062.5","SWIDTH1 -93.5 -1062.5","SWIDTH1 93.5 -1062.5"},
        {"SWIDTH 499.5 0.","SWIDTH 999.5 0.","SWIDTH 249.5 0.","SWIDTH 0. -0.","SWIDTH1 0. -999.5","SWIDTH1 0. -0.","SWIDTH1 -187.500 -1062.500","SWIDTH1 187.500 -1062.500","SWIDTH1 -93.500 -1062.500","SWIDTH1 93.500 -1062.500"},
        {"SWIDTH 500.499999999999999999999999999999999 0.0000000000000000000000000000","SWIDTH 1000.499999999999999999999999999999999 0.0","SWIDTH 250.49999999999999999999999999999 -0.0","SWIDTH .4999999999999999999999999999999 0","SWIDTH1 .49999999999999999999999999999999 -1000.4999999999999999999999999999999","SWIDTH1 -.4999999999999999999999999999999 .4999999999999999999999999999","SWIDTH1 -187.500000000000000000000000000000001 -1062.50000000000000000000000000000001","SWIDTH1 187.500000000000000000000000000000001 -1062.50000000000000000000000000000001","SWIDTH1 -93.500000000000000000000000000000001 -1062.50000000000000000000000000000001","SWIDTH1 93.500000000000000000000000000000001 -1062.50000000000000000000000000000001"},
        {"SWIDTH +000500.000 -000.000","SWIDTH +001000.000 000.000","SWIDTH +000250.000 000.000","SWIDTH -000.000 +000.000","SWIDTH1 +000.000 -001000.000","SWIDTH1 -000.000 +000.000","SWIDTH1 -000188.000 -001063.000","SWIDTH1 +000188.000 -001063.000","SWIDTH1 -000094.000 -001063.000","SWIDTH1 +000094.000 -001063.000"}
    };
    hb_blob_t *base = test_bdf_decimal_base(bpp,profile); if (!base) return NULL; unsigned length; const char *data = hb_blob_get_data(base,&length); vstr rest = vstr_from_buf(data,length); tstr bytes = tstr_new(); if (!bytes) { hb_blob_destroy(base); return NULL; }
    while (rest.len) {
        vstr line = vstr_split_next(&rest,vstr_from_cstr("\n"));
        for (unsigned i = 0u; i < sizeof(keys)/sizeof(*keys); ++i) if (vstr_eq(line,vstr_from_cstr(keys[i]))) { line = vstr_from_cstr(values[variant][i]); break; }
        tstr next = tstr_cat_v(bytes,line); if (!next) goto fail; bytes = next; if (!test_bdf_text(&bytes,"\n")) goto fail;
    }
    hb_blob_destroy(base); base = NULL; hb_blob_t *result = hb_blob_create(bytes,(unsigned)tstr_len(bytes),HB_MEMORY_MODE_DUPLICATE,NULL,NULL); tstr_free(bytes); if (!hb_blob_get_length(result)) { hb_blob_destroy(result); return NULL; } return result;
fail:
    hb_blob_destroy(base); tstr_free(bytes); return NULL;
}
/* where0 inserts an otherwise overridden global;1/2/3 replace space/A/smile. */
CMETA_LOCAL hb_blob_t *test_bdf_decimal_fault(const char *replacement,bool vertical,unsigned where) {
    hb_blob_t *base = test_bdf_decimal_font(4u,3u,0u); if (!base) return NULL; unsigned length; const char *data = hb_blob_get_data(base,&length); vstr rest = vstr_from_buf(data,length); tstr bytes = tstr_new(); if (!bytes) { hb_blob_destroy(base); return NULL; }
    unsigned glyph = 0u; bool changed = false;
    while (rest.len) {
        vstr line = vstr_split_next(&rest,vstr_from_cstr("\n"));
        if (!where && vstr_starts_with(line,vstr_from_cstr("CHARS "))) { if (!test_bdf_text(&bytes,replacement) || !test_bdf_text(&bytes,"\n")) goto fail; changed = true; }
        if (where && glyph == (where == 1u ? 0u : where == 2u ? 1u : 5u) && vstr_starts_with(line,vstr_from_cstr(vertical ? "SWIDTH1 " : "SWIDTH "))) { line = vstr_from_cstr(replacement); changed = true; }
        tstr next = tstr_cat_v(bytes,line); if (!next) goto fail; bytes = next; if (!test_bdf_text(&bytes,"\n")) goto fail;
        if (vstr_eq(line,vstr_from_cstr("ENDCHAR"))) ++glyph;
    }
    if (!changed) goto fail;
    hb_blob_destroy(base); base = NULL; hb_blob_t *result = hb_blob_create(bytes,(unsigned)tstr_len(bytes),HB_MEMORY_MODE_DUPLICATE,NULL,NULL); tstr_free(bytes); if (!hb_blob_get_length(result)) { hb_blob_destroy(result); return NULL; } return result;
fail:
    hb_blob_destroy(base); tstr_free(bytes); return NULL;
}
#endif
