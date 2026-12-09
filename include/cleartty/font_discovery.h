#ifndef CLEARTTY_FONT_DISCOVERY_H
#define CLEARTTY_FONT_DISCOVERY_H

#include <cleartty/font.h>
#include <cleartty/allocation.h>
#include <core/vstr.h>

/* Control-plane font input owner. Initialize to {0}; do not copy
 * a live asset. bytes borrows asset-owned selected storage, at most64MiB decoded
 * content plus a NUL beyond bytes.len. Move only by clearing the source value;
 * copied allocator context/code outlive destroy. Source views
 * expire at destroy. Selected physical default weight is100..1000, index0..255.
 * Variable instances retain the file's default weight here; create_configured
 * resolves their requested weight/axes, rather than modifying asset bytes. */
typedef struct cleartty_font_asset {
    vstr bytes;
    stl_allocator allocator;
    uint32_t face_index, weight;
} cleartty_font_asset;

/* GUI-controller synchronous operations; output must be zero/empty.
 * Required explicit allocator owns retained bytes and file/name-table/FT scratch;
 * context/code live through asset destruction. The FT domain is128MiB including prefixes
 * and realloc overlap; exact OOM/capacity propagates without substitution/retry.
 * Returned immutable asset content retains its copied allocator descriptor.
 * Requests
 * borrow only during the call. Success transfers one asset; failure preserves
 * the output. Static faces require the exact weight. Variable coordinates are validated
 * by create_configured. File selection stays
 * within the first face's family/italic style; no adjacent files are searched.
 * File paths are strict UTF-8, opened with native Windows Unicode or POSIX
 * exact-file APIs. Explicit file selection is available on Windows, Linux and
 * macOS; no adjacent files or family fallback are searched.
 * A gzip/bzip2 member sequence is decoded before selection (encoded/aggregate
 * decoded each<=64MiB, at most4096 same-codec members,32KiB validation window,
 *1/8MiB gzip/bzip2 workspace). Every member validates;
 * empty aggregate/trailing/mixed/nested transport fails.
 * Unix compress .Z admits one physical-EOF9..16-bit block/nonblock LZW stream,
 * with CLEAR/growth/full dictionaries and768KiB per-phase metadata. It has no
 * checksum/member count; valid changed/shortened streams cannot be distinguished
 * from corruption. Invalid headers/codes/incomplete bytes and the same64MiB
 * encoded/decoded bounds fail before publication. Permitted padding is ignored.
 * Published assets contain decoded bytes, not the
 * envelope/filename metadata. CRC/ISIZE/trailing/nested input failures preserve
 * output. Other compressed transports fail; there is no decoder retry.
 * File selection also admits BDF/PCF physical WEIGHT_NAME Regular/Medium400 or Bold700;
 * PCF queries validate the explicit registry/encoding and its raw charmap;
 * complete code-unit/collision/pixel admission remains constructor-owned.
 * full raw bitmap/profile admission is performed by create_configured.
 * Single-byte FNT2/3 and NE/PE-FON use their explicit CP1250..CP1258/CP874/Mac
 * Roman declaration and numeric header weight100..1000. All resources and their
 * default/break mappings validate before selection; no system-codepage guesses.
 * PE32/PE32+ collection indices flatten resource type/name/language leaf order.
 * Each language's FONTDIR validates independently. Only the selected raw FNT
 * slice reaches FreeType; assets preserve the full decoded original container.
 * Repeated equal-weight/size language leaves remain ambiguous for sized queries;
 * weight-only selection keeps its existing first matching leaf rule.
 * Their raw resource/header/name/range checks run before native FreeType loading.
 * The weight-only file query does not preselect a pixel size. Constructor source
 * indices and exact nominal strike requirements remain fixed.
 * Installed family input is strict UTF-8, no NUL/control, at most31 UTF-16
 * units. Native GDI, Fontconfig or CoreText selects an upright scalable face
 * of the requested real family. The physical font is verified by exact
 * name table or PostScript identity, not a substituted default family.
 * Linux requires a physical FC_INDEX (named-instance indices are rejected);
 * CoreText resolves the unique PostScript name in a bounded collection.
 * Native style ranking is not a substitute for actual physical weight.
 * Explicit file assets also admit fixed-strike SFNT faces; exact size/bitmap
 * availability is checked by create_configured. Other non-SFNT bitmap files fail.
 * Unknown family/data -> INVALID_DATA; file errors -> IO_ERROR; bad arguments
 * -> INVALID_ARGUMENT; bounds -> CAPACITY_EXCEEDED; allocation -> OUT_OF_MEMORY;
 * native service failure -> DEPENDENCY_ERROR; nonempty output -> INVALID_STATE.
 * No font registration, disk write, synthesis or retained GDI/FT handle.
 * Example: cleartty_font_asset a={0}; cleartty_font_asset_file(allocator,"primary.ttf",
 * 400u,&a); create with {a.bytes,a.face_index}; destroy(a). */
cleartty_status cleartty_font_asset_file(stl_allocator allocator, const char *path, uint32_t weight, cleartty_font_asset *out);
/* File selection with an explicit4..128 pixel-height request. Static bitmap
 * candidates require one exact nominal y_ppem strike; absent or ambiguous final
 * selection -> INVALID_DATA. At most256 strikes per face; excess -> CAPACITY_EXCEEDED.
 * Equal best candidates involving a bitmap face fail rather than choosing by order.
 * Scalable/variable faces retain the existing family/weight selection policy.
 * Ownership/errors/output preservation match file(); no construction retry.
 * Example: file_sized(allocator,"primary.fon",400u,20u,&asset), then create_configured with
 * {asset.bytes,asset.face_index} and pixel_height20; destroy(asset). */
cleartty_status cleartty_font_asset_file_sized(stl_allocator allocator, const char *path, uint32_t weight, uint32_t pixel_height, cleartty_font_asset *out);
cleartty_status cleartty_font_asset_family(stl_allocator allocator, vstr family, uint32_t weight, cleartty_font_asset *out);
void cleartty_font_asset_destroy(cleartty_font_asset *asset);

#endif
