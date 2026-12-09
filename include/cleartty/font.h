#ifndef CLEARTTY_FONT_H
#define CLEARTTY_FONT_H

#include <cleartty/render.h>
#include <cleartty/allocation.h>
#include <cleartty/font_axes.h>
#include <cleartty/font_families.h>
#include <stdbool.h>
#include <core/vstr.h>

typedef struct cleartty_font cleartty_font;
enum { CLEARTTY_FONT_CHAIN_SOURCE_BYTES = 64 * 1024 * 1024 };

typedef struct cleartty_font_options {
    uint32_t pixel_height; /* 4..128 */
    uint32_t atlas_width, atlas_height; /* 1..4096, hard storage limit */
    uint32_t max_columns; /* 1..4096, shaping buffer/input limit */
    bool ligatures;
} cleartty_font_options;

typedef struct cleartty_font_metrics {
    uint32_t cell_width, cell_height;
    int32_t baseline;
} cleartty_font_metrics;

typedef enum cleartty_atlas_format { CLEARTTY_ATLAS_R8 = 0, CLEARTTY_ATLAS_RGBA8 = 1 } cleartty_atlas_format;

typedef struct cleartty_font_atlas {
    const uint8_t *pixels; /* Immutable borrow, valid until font destroy. */
    size_t length;
    uint32_t width, height;
    cleartty_atlas_format format; /* R8 coverage or premultiplied RGBA8; flags/tape select color interpretation. */
} cleartty_font_atlas;

typedef struct cleartty_font_source {
    vstr bytes; /* Borrowed only during create. */
    uint32_t face_index; /* Collection index, 0..255; no named-instance bits. */
} cleartty_font_source;
/* Extra primaries in bold, italic, bold-italic order. Empty source with weight0
 * explicitly leaves that style unavailable (no ink, never another primary).
 * Configured source requires exact physical weight100..1000 and italic flag. */
typedef struct cleartty_font_style_source { cleartty_font_source source; uint32_t weight; } cleartty_font_style_source;

/* One immutable configured face. Bytes borrow only through construction and are
 * copied (<=64MiB decoded); all glyph rasterization occurs here, in a <=4096x4096 atlas
 * (16MiB R8 or64MiB RGBA8 for a color-capable face).
 * Color rendering admits scalable COLRv0/BGRA faces and fixed-strike SFNT
 * CBDT/CBLC, EBDT/EBLC and PNG sbix faces. Bitmap y_ppem must exactly match
 * pixel_height (at most256 strikes); absent/ambiguous strikes or reachable
 * missing bitmaps fail INVALID_DATA. No nearest-size selection, bitmap
 * rescaling or outline repair.
 * sbix overlay flag draws the PNG then the same glyph's outline in terminal
 * foreground, using two immutable linear-color/coverage planes in that atlas.
 * Both components must decode; explicitly empty outlines are valid. Sparse
 * outline-only sbix glyphs remain unsupported. Bounds cover the union rectangle.
 * Non-SFNT BDF2.1/2.2/2.3 admits packed1/2/4/8-bit coverage, an active Unicode
 * charmap, explicit size/
 * resolution/ascent/descent and WEIGHT_NAME Regular/Medium(400) or Bold(700).
 * Integer SIZE/scalable widths, <=256 unique properties and <=65535 distinct encoded scalars
 * are required. Exact decoded rows/boxes/advances must match raw declarations;
 * incomplete/repaired data fails INVALID_DATA. HarfBuzz borrows an immutable
 * <=65536-entry CSTL map and exact glyph metrics, with no retained FreeType face.
 * BITS_PER_PIXEL must agree with SIZE. BDF2.2/2.3 CONTENTVERSION, METRICSSET0/2
 * and global metrics admit per-glyph overrides. Mode2 requires SWIDTH1/DWIDTH1/
 * VVECTOR for every glyph (global or local); integer vertical vectors are bounded
 * to +/-4096 pixels and scalable widths must match signed resolution conversion.
 * Horizontal placement uses the source's explicit mode0 widths and origin.
 * One strict source scanner
 * emits <=64MiB temporary explicit backend metrics; FT faces borrow them only
 * during construction/file selection. Original source/assets stay unchanged.
 * Sources also admit a complete gzip or bzip2 sequence (encoded and aggregate
 * decoded each<=64MiB, at most4096 same-codec members including empty members).
 * A32KiB validation window and1/8MiB gzip/bzip2 workspace validate every member's
 * header/trailer/CRC before exact materialization (including gzip ISIZE).
 * Trailing/mixed/nested transport and empty aggregates fail.
 * Unix compress .Z also admits9..16-bit block/nonblock LZW, CLEAR, width growth
 * and full dictionaries. One physical-EOF bitstream has no checksum or members;
 * valid changed/shortened streams cannot be detected without external integrity.
 * Structural counting precedes exact output allocation; each phase uses at most
 *768KiB dictionary metadata. Invalid headers/codes/incomplete code bytes fail;
 * permitted final0..7 padding bits are ignored. The same64MiB bounds and nested
 * rejection apply. Assets own decoded content, with no decoder retained.
 * Decompression precedes raw font admission and exact face/weight/size selection;
 * no font or decoder retry. Other compressed containers fail.
 * Unsupported axes/weight/encoding and vertical-only(METRICSSET1)
 * BDF layout fails. Decimal SWIDTH/SWIDTH1 Number fields quantize exactly at the
 * integer-scalable backend boundary, with signed half ties away from zero, then
 * match the existing device/scalable profile. Horizontal x is nonnegative and y
 * exactly zero before rounding; other fractional fields/exponents fail.
 * Source bitmap work is bounded to256Mi samples.
 * PCF admits <=65534 physical glyphs,16-bit source encodings,
 * aliases/unencoded glyphs, both integer/bit orders,1/2/4/8-byte row padding,
 * compressed/uncompressed metrics and standard optional tables. Required
 * physical metadata matches the BDF profile. All raw ranges/counts, decoded
 * pixels/metrics and default-character declarations must be valid; no repairs.
 * Swapped scan units require complete2/4-byte units;8-byte swapping fails.
 * Explicit PCF registry/encoding pairs also admit ISO646.1991-IRV,
 * ISO8859-{1..11,13..16}, KOI8-{R,U}, MICROSOFT-CP1250..CP1258/CP932/CP936/CP949/CP950,
 * IBM-CP437/CP850/CP866, TIS620.2533-1, BIG5-0, GBK-0, JISX0201.1976-0,
 * JISX0208.1983/1990-0, JISX0212.1990-0, GB2312.1980-0 and KSC5601.1987-0.
 * Names match case-insensitively with no inferred aliases. A constructor-local
 * GNU libiconv descriptor<=1KiB converts each complete source cell to one
 * Unicode scalar. Invalid/unassigned/multiple-scalar units and unknown/absent
 * identities fail; no locale, transliteration, ignore or replacement behavior.
 * Same-scalar/same-glyph aliases are allowed; conflicting glyph mappings fail.
 * Converted Unicode keys drive nominal lookup and NF handling. PCF cannot carry
 * four-byte source codes; other registry pairs fail. Physical M/space coverage
 * remains required; GL-only fonts lacking these glyphs cannot be main fonts.
 * At most9 known tables,256 unique properties and256Mi sampled pixels per face;
 * table/glyph/work excess -> CAPACITY_EXCEEDED; malformed data -> INVALID_DATA.
 * FNT2/3 and NE/PE-FON admit monochrome explicit CP1250..CP1258, CP874 and
 * Mac Roman charsets, numeric weight100..1000,
 * point size/resolutions and exact nominal ppem; bitmap height/leading are kept.
 * Raw directories/FONTDIR, names, glyph/absolute-space ranges and selected
 * column-major decoded pixels/metrics are checked. Undefined byte slots
 * have no Unicode mapping; missing input never uses default/break glyphs.
 * One constructor-local256-scalar/256-bit-defined table is built through the
 * strict converter and owns no native decoder. Unassigned complete SBCS bytes
 * are normal map holes; default/break declarations must reference assigned bytes.
 * Every physical glyph still validates. Unsupported/DEFAULT/OEM/SYMBOL/DBCS
 * charset IDs fail without locale guesses, substitution or decoder retries.
 * NE limits:256 faces,512 resources,16 resource types; per-face256 glyphs and
 * 256Mi sampled pixels. Containers are preflighted before FreeType opens them.
 * Explicit source face indices are exact; no resource search after size failure.
 * Bitmap1/2/4/8-bit coverage uses R8; premultiplied BGRA uses RGBA8.
 * FreeType construction allocations have a128MiB peak bound, independently of
 * font bytes/atlas. Allocation beyond that -> CAPACITY_EXCEEDED.
 * Foreground-dependent COLRv0 glyphs use <=16 ordered mask/color tiles
 * per glyph in the same atlas; excess layers/tile space -> CAPACITY_EXCEEDED.
 * COLRv1-only glyphs admit solid/linear/radial/sweep paints, layers/references, glyph/box clips,
 * affine/translate/scale/rotate/skew transforms and Porter-Duff modes0..11.
 * Plus and all advanced blend modes12..27 admit currentColor inside any subtree.
 * Nonlinear results compile to immutable paint programs; gradients and maximal
 * affine subtrees are baked during construction, with no retained FreeType state.
 * Blends use premultiplied linear RGB; Plus uses specified component saturation.
 * Dual v0/v1 records select v0 before decoding; errors never try another format.
 * Gradients stable-sort <=64 stops each, interpolate premultiplied linear RGB,
 * and support pad/repeat/reflect. Empty lines/degenerate geometry paint nothing
 * as defined by COLR; malformed stops -> INVALID_DATA. Near-parallel threshold
 * is |cross(u,v)| <= 1e-12*|u|*|v|. Samples are at pixel centers.
 * Radial paints choose the largest real two-circle parameter with positive
 * radius after inverse affine mapping. Identical/zero-radius/singular geometry
 * and uncovered cone/strip regions paint nothing. Singular-transform threshold
 * is |det(M)| <= 1e-12*|row0(M)|*|row1(M)|. A zero-area shared tip is transparent.
 * Nonfinite quadratic arithmetic over the signed16-bit pixel domain, or a
 * nonfinite sampled parameter/radius, fails CAPACITY_EXCEEDED.
 * Sweep paints inverse-map to counter-clockwise angles [0,360) from positive x;
 * endpoint angles retain their full signed range. Equal-angle pad is a first/
 * last stop discontinuity; equal-angle repeat/reflect and singular transforms
 * paint nothing. The zero-area undefined center sample is transparent.
 * Sweep center/inverse coordinates beyond the admitted domain fail capacity.
 * Graph limits: depth32,1024 visits/nodes,16 paint leaves,16 nested clips,
 * signed16-bit pixel coordinates,64MiB temporary masks and64Mi pixel/node
 * evaluation units per glyph (256Mi per face); each gradient charges seven extra
 * binary-search units per pixel, radial/sweep paints another16 solve units.
 * Each fixed-color advanced blend operator charges64 extra units per pixel.
 * Exceeding limits -> CAPACITY_EXCEEDED.
 * V1 uses linear-light RGBA; affine glyphs use at most two tiles. Nonlinear glyphs
 * admit64 instructions/64 planes,65536 tape records (1MiB) per face, additionally
 * bounded by atlas geometry. Limit violations fail CAPACITY_EXCEEDED. Rows only
 * borrow immutable tape/atlas; opacity is applied once after runtime composition.
 * OpenType SVG admits bounded UTF-8 XML/single-member gzip, exact glyphN IDs,
 * paths(M/L/H/V/C/S/Q/T/A/Z), basic filled shapes, affine transforms, viewBox,
 * nonzero/evenodd fill and isolated opacity. Colors:3/4/6/8 hex digits,148 ASCII
 * case-insensitive named colors, transparent/currentColor, legacy comma or modern
 * whitespace/slash rgb()/rgba()/hsl()/hsla(). RGB numbers/percentages retain
 * fractional precision until raster quantization; HSL hue accepts number/deg/
 * grad/rad/turn and wraps modulo one turn. CSS range normalization applies to
 * RGB/alpha/saturation/lightness; malformed syntax and numeric resource excess
 * fail explicitly. Color alpha combines with operation opacity, and stop-color
 * alpha with stop-opacity. Context/CSS inheritance retain that alpha. Missing
 * components, relative/wide-gamut colors, CSS math/escapes/system colors remain
 * unsupported. CPAL v0/v1 palette0 supplies var(--colorN) in fill/stroke/color/
 * stop-color; N is a canonical decimal index and --color is case-sensitive.
 * Function keyword casing/argument-edge whitespace follow CSS. Missing palette,
 * undefined names/indices, custom declarations and comma fallback arguments fail
 * INVALID_DATA; indices beyond uint16 capacity fail CAPACITY_EXCEEDED. A declared
 * malformed CPAL also fails without variable use. The bounded constructor owns a
 * palette copy under its64MiB temporary budget; no FT palette borrow survives.
 * Inherited color/fill/fill-opacity and inline paint style apply.
 * Static paints composite in sRGB. currentColor-only glyphs keep dynamic SGR,
 * inverse and opacity via immutable foreground tiles. Mixed terminal/fixed paints
 * and gradient stops preserve ordered sRGB composition via an immutable two-plane
 * fixed-basis/foreground-fraction tape. Reconstruct sRGB before linear framebuffer
 * blending; terminal alpha applies once to the complete glyph. Surfaces use20 bytes/
 * pixel within the64MiB temporary bound, mixed output uses two atlas planes and
 * two tape records, and runtime sampling charges16 units/pixel under the256Mi-unit
 * draw budget. No terminal color is baked into the atlas. Filters,
 * CSS stylesheets/arbitrary variables,
 * animation/scripts/external data, unknown syntax and SVG+sbix fail INVALID_DATA.
 * DTD/entity declarations/PIs are rejected. No file/network/font lookups. XML/depth/node/
 * point/contour/ID and allocation/work bounds are documented in IMPLEMENTATION;
 * exceeded resource/numeric limits return CAPACITY_EXCEEDED. This is an explicit
 * subset, not full OpenType SVG conformance. A declared SVG error never tries
 * its backing outline; empty SVG ink stays empty, and hmtx/shaping are retained.
 * Image admits complete PNG or8-bit gray/RGB/YCbCr JPEG data URIs, base64 (including
 * XML-normalized whitespace) or percent bytes. href wins before xlink:href. Both
 * dimensions are required; x/y/width/height accept lengths/percentages, nonnegative
 * sizes, transforms and aspect mapping. Zero geometry disables painting but still
 * validates source. No external/recursive/animated image, substituted color or
 * partial decode. CRC/checksum/order/palette errors and JPEG warnings fail.
 * Image-rendering auto/optimizeQuality uses premultiplied bilinear sampling;
 * optimizeSpeed uses nearest, with CSS inheritance. Fill/stroke do not paint the
 * raster; opacity/clips/overflow and local use apply. Geometry bounds use the
 * image viewport; no image user-coordinate viewport is installed for clip-path.
 * Decoded source4096/axis and16MiB RGBA, JPEG64 scans/48MiB intermediate buffers;
 * URI/decoded bytes share64MiB SVG temporary admission. Source-pixel work64 units,
 * output-pixel sampling64 units, existing face/glyph limits apply. Unsupported
 * precisions/color models/units and geometry CSS fail explicitly.
 * Local use references admit literal #ASCII-ID targets(g/use/shapes/svg/symbol), forward/
 * nested/shared references, x/y placement and inherited paint. href takes priority
 * over xlink:href before validation; a bad selected value never tries the other.
 * Missing/empty/external/encoded references, unknown targets or cycles fail
 * INVALID_DATA. Nested svg and instanced symbol establish local viewports with
 * viewBox/preserveAspectRatio, x/y/width/height lengths or percentages (symbol
 * dimensions come from use). Use sizes override svg dimensions; on other target
 * types they have no effect. Defaults are100%; negative sizes fail, zero sizes or
 * zero viewBox extents disable the instance. Nested/instanced viewports default to
 * overflow:hidden, with visible/inherit and isolated opacity/clip-path. Frame
 * transforms, geometry bounds and context-source viewports share bounded scopes.
 * Symbol definitions do not paint until referenced; glyphN selection is an implicit
 * use. Geometry CSS declarations remain unsupported. References participate in
 * depth32 admission; each raster pass
 * additionally admits1024 expanded node visits. Resource excess fails capacity.
 * Local clipPath admits userSpaceOnUse/objectBoundingBox, transforms, clip-rule and
 * up to64 direct shapes/uses directly referencing shapes. Paint/opacity do not change
 * clip geometry. clip-path admits local url(#ID), none and inherit; a completed
 * subtree is clipped once with its opacity, including the implicit root wrapper.
 * Empty clip geometry paints nothing. Groups or indirect use within a clip fail
 * INVALID_DATA. Clip-path on a clipPath/shape/direct-use instance
 * or its target intersects that owner's geometry, with independent units/transforms.
 * Definition ancestor clipping does not apply; explicit inherit is supported.
 * Multi-child definitions use geometric OR after each child's own clip, AND with
 * the definition's own clip, then one coverage integration. Their complete clip
 * graph admits64 nonempty winding leaves/256 expression nodes/1024 nonhorizontal
 * edges/8192 critical Y events on a1/1024px grid, within +/-32767 device pixels.
 * Curves use existing1/64px control coordinates and bounded subdivision with
 * <=1/4096px control-hull distance before grid rounding. Unresolved numeric cases
 * fail capacity. Single-child definitions retain their existing FT gray-mask
 * algorithm; nested masks outside a multi-child graph intersect with nearest-
 * integer (a*b+127)/255. Paint-vs-clip and ancestor-group subpixel correlation
 * remains outside this profile. Group opacity applies once; explicit/instance-
 * inherited cycles fail INVALID_DATA. Errors never select another clip algorithm.
 * Depth16 counts content, root and definition clips/masks together; temporary/work/visit
 * bounds cover every simultaneous mask and intersection. Source
 * atlas/coordinate admission uses unclipped geometry; clips do not bypass limits.
 * Object units use fractional unitless coordinates and true line/quadratic/cubic
 * geometry bounds, with descendant transforms/use but without paint/opacity/clips.
 * Positioned zero-area geometry contributes to bounds; zero-extent boxes follow
 * SVG's no-effect rule. The implicit root box includes only selected glyph content.
 * Bounds evaluation shares visit/depth/work budgets and charges64 units per point.
 * Local mask admits url(#ID), none/inherit, maskUnits/maskContentUnits, length or
 * percentage regions and mask-type luminance(default)/alpha/inherit. SVG1.1 region
 * defaults are -10%/-10%/120%/120%; sizes must be nonnegative, zero sizes paint
 * nothing. Definition styles do not inherit from the target. Mask element opacity
 * does not apply, but descendants can explicitly inherit it. Definitions do not
 * paint directly or enlarge target geometry, and cannot be use/glyphN targets.
 * Existing shape/stroke/gradient/image/use/marker/nested viewport content applies.
 * Alpha/fixed sRGB luminance masks multiply CPU surface coefficients. Dynamic
 * currentColor luminance and nested expressions use bounded immutable paint tape;
 * SVG_MASK multiplies alpha or .2125/.7154/.0721 sRGB luminance, SVG_OVER composites
 * ordered surfaces in sRGB. Registers remain linear premultiplied RGBA; terminal
 * alpha applies once after the complete glyph.64 ops/64 planes/65536 records,
 * 64MiB simultaneous temporary storage and existing work/atlas limits apply.
 * Cycles/missing targets/unsupported syntax fail INVALID_DATA, resource excess
 * fails CAPACITY_EXCEEDED; no partial font is published. linearRGB painting remains
 * unsupported.
 * CSS mask-image admits up to16 local SVG mask/none, inline PNG/JPEG and CSS
 * linear-gradient/repeating-linear-gradient layers; mask-mode admits
 * match-source/alpha/luminance and mask-composite add/subtract/intersect/exclude.
 * Mode/operator lists repeat or ignore excess entries to match the source list;
 * explicit inherit preserves each computed list independently. Mask shorthand
 * admits source/mode/operator, position/size, repeat and origin/clip boxes in
 * admitted component orders and resets all supported longhands;
 * initial/unset restore their initial values. The bottom operator is ignored.
 * A none entry is transparent in a list with real sources; all-none has no effect.
 * Each layer converts to coverage before bottom-up Porter-Duff combination, then
 * the result masks the completed subtree once. Dynamic coverage reuses the same
 * immutable tape.16 effects bounds nesting, not sibling layer count;4096 retained
 * source declarations/8192 mode/operator values bound each document, including
 * superseded declarations. Unused nodes validate selected resources; overridden
 * values retain syntax validation but do not resolve superseded references.
 * Local object-unit effects on zero-extent geometry are ignored individually.
 * Scalar SVG geometry, frame/gradient/marker lengths and stroke widths/dashes
 * admit absolute px/in/cm/mm/Q/pt/pc units and the constant math below. SVG
 * user-unit Number roots and bare literal number syntax remain valid; calculated
 * roots must be Number or Length, with the existing1e7 geometry magnitude bound.
 * Absolute contexts retain no math bytecode and reject percentages inside math.
 * stroke-width additionally retains reference-dependent math across inheritance,
 * using the active viewport/viewBox normalized diagonal for percentages; stroke
 * geometry, stroke-box bounds and strokeWidth markers share that resolver.
 * Computed zero widths emit no stroke. Negative, invalid-domain and out-of-range
 * widths fail. Literal percentage widths/dashes use the same viewBox diagonal,
 * independent of preserveAspectRatio letterboxing/cropping.
 * Nested SVG/symbol/use/image and local-mask x/y/width/height also admit used
 * Number/Length math. Parent viewBox/viewport axis dimensions supply percentages;
 * object mask regions use reference1 before the object transform. Explicit use
 * sizes select each referenced SVG/symbol dimension independently. Negative
 * positions and computed zero sizes are valid; negative sizes and used errors
 * fail. Symbol x/y/width/height attributes share this frame behavior.
 * Outer SVG width/height also admit literal percentages and Number/Length math,
 * resolved during document parsing against head.unitsPerEm, independent of root
 * attribute order or viewBox. No bytecode is retained for these dimensions.
 * Root dimensions must remain positive and within1e7; invalid root attributes
 * do not partially replace the active viewport.
 * Path data/points/viewBox/transform numbers retain their own SVG grammar.
 * Image layout admits position/size/repeat/origin/clip lists, absolute lengths,
 * percentages and typed calc/min/max/clamp/abs/sign, with optional clamp bounds.
 * abs preserves the input type; sign returns a scalar after resolving its argument.
 * hypot admits consistent typed components. round admits nearest/up/down/to-zero
 * (omitted numeric step is1); mod/rem retain divisor/dividend sign respectively.
 * pow/sqrt/log/exp accept numbers and return a number for explicit unit scaling;
 * log admits an optional base. Invalid domains and zero-producing underflow fail.
 * pi/e and sin/cos/tan/asin/acos/atan/atan2 preserve distinct internal numeric,
 * length, angle and percentage types; root values must match the property.
 * Forward trig accepts Number radians or Angle values, inverse trig returns
 * Angle, and atan2 requires consistent operand types. Exact degree tangent poles
 * and invalid inverse domains fail. Angle-context pure percentages remain typed;
 * length-context percentages resolve against the actual supplied reference.
 * Reference-dependent zero divisors/steps fail at use. Device-pixel line-width
 * rounding remains unsupported. Gradient
 * directions admit side/corner or literal/calculated deg/grad/rad/turn angles;
 * two syntactic colors and at most64 expanded stop/hint records, including double
 * positions, typed length offsets, transition hints, omitted-stop fixup and
 * referencing currentColor. Hints use premultiplied power interpolation with
 * analytic triangle moments; coincident endpoint limits create hard transitions. No
 * intrinsic size/ratio; premultiplied sRGB area integration shares affine image
 * tile admission.4096 gradient records/4096 expanded stop/hint records and32768 length-math
 * ops bound each document. Angle math folds without retained bytecode. Empty
 * sizes paint nothing; capacity/numeric errors never switch to sampled/averaged
 * recovery. Broader image sources/interpolation spaces/contextual units fail.
 * See IMPLEMENTATION for ownership/coverage admission and the SVG1.1/CSS Masking
 * references.
 * Percentage geometry syntax remains unsupported; no raster/control-box substitute.
 * Linear-gradient fills admit local url(#ID), object/user units, affine gradient
 * transforms, numeric/percentage vectors and pad/repeat/reflect. Up to64 stops
 * use literal/currentColor/mixed paint, stop-opacity and inline style;
 * definition inheritance is independent of the painted instance. SVG normalizes
 * offsets to[0,1]/nondecreasing order and opacity to[0,1]; duplicate offsets use
 * the later stop. Color/alpha interpolate separately in sRGB, then premultiply.
 * Empty/one-stop/zero-vector cases follow SVG semantics. Nonempty singular-matrix
 * gradients and external paint/fallback suffixes fail INVALID_DATA.
 * Numeric/work excess fails CAPACITY_EXCEEDED, including
 * 32 extra units per canvas pixel. Brushes/stops never escape font construction.
 * Radial fills reuse gradient stops/units/transforms/spreads and admit cx/cy/r/fx/fy/fr
 * as numbers/percentages, nonnegative radii and arbitrary focus. Missing fx/fy
 * track cx/cy; user-space radius percentages use the normalized viewport diagonal.
 * Affine object/user transforms produce ellipses. The greatest valid circle parameter
 * paints; cone exteriors/identical positive-radius circles remain transparent.
 * On-edge point focus uses a linear equation, with last-stop pad or weighted
 * period-average repeat/reflect on the infinite side. Negative radii fail; no
 * focal repositioning or alternate paint. Zero r/fr retain admitted SVG1.1 last-stop
 * semantics; a contained point-focus sample uses parameter0. Concentric centers
 * use their continuous zero-radius limit. Unresolved numeric domains fail capacity. Radial
 * evaluation charges64 units per canvas pixel; numeric/budget excess fails capacity.
 * Local gradient href/xlink:href templates admit forward/chained/cross-kind
 * references. Each unspecified attribute takes its nearest explicit declaration;
 * kind-specific coordinates only copy from that kind. Initial values and radial
 * focal defaults apply after resolution. Local stops replace the inherited list;
 * descriptive-only children do not. Copied stops inherit the receiver's DOM style,
 * not the template parent's properties. href wins before validation. Missing,
 * external/wrong targets and cycles fail INVALID_DATA even with local stops;
 * depth32 and1024 compiled stops/document apply. No template graph escapes construction.
 * Continuous strokes admit line/basic/path shapes with open/closed subpaths,
 * inherited solid/currentColor/local-gradient paint, width(numbers/px/percent),
 * stroke-opacity, butt/round/square caps, miter/round/bevel joins and miterlimit>=1.
 * Width percentages use the normalized viewport diagonal. Stroke generation is
 * local before affine mapping; default fill/stroke order precedes element opacity/clipping.
 * Object bounds exclude stroke extent. Moveto-only/zero-sized primitives have no
 * stroke; actual zero-length subpaths use their cap. Collinear geometry has no fill.
 * FreeType allocations share its128MiB constructor budget. Refined stroke geometry
 * shares16384 points/8192 contours; normalized coordinates are bounded to2^24 with
 * 4096 units/dominant pixel. Source/refinement/zero-cap work costs128/8/1 per point,
 * and stroke raster adds one canvas-pixel work charge. Numeric underflow/excess
 * fails capacity. Non-inherited vector-effect none/non-scaling-stroke and explicit
 * inherit are admitted. Non-scaling strokes transform paths into the outer SVG
 * viewport before dashing/stroking; the font's em-to-device scale remains outside.
 * Paint uses the original element matrix. Exactly singular transforms have no
 * display; unresolved determinant/host geometry fails capacity. Host scratch is
 * bounded to16384 points and charged64 work units/point. The at-risk SVG2
 * non-scaling-size/non-rotation/fixed-position formulas and distinct-token
 * combinations with non-scaling-stroke are admitted; keywords are ASCII
 * case-insensitive. Coordinate constraints apply once to graphics/container/use/
 * instanced-symbol user frames and propagate through their matrices. Area scale
 * is sqrt(abs(det)); non-rotation removes rotation/skew/reflection, size divides
 * the linear part by area scale, and combining them uses identity. Fixed placement
 * consumes only the local transform translation in the outer viewport host.
 * Root/viewBox/use/nested frames participate; em scaling remains outside. Image
 * x/y is geometry; use x/y is part of its supplemental element transform.
 * Non-scaling-size retains host stroke/marker units on its own paint. Geometric
 * bounds use actual reference transforms and instance styles, including object
 * clips/masks/gradients and context paint. Singular size normalization fails
 * INVALID_DATA under the explicit no-fallback policy; it never becomes none.
 * Nonrepresentable frames, underflow, numeric/work excess fail capacity. New
 * coordinate effects charge32 work units/node; inverse-frame admission adds16.
 * No device/screen/nearest-viewport suffix or3D transform. The editor-draft
 * miter-clip join uses the existing FT variable-miter backend; the clipping plane
 * is perpendicular to the angle bisector at stroke-width*miterlimit/2. Miterlimit
 * remains finite and>=1 in this profile; inheritance/inline CSS, caps/dashes/closed
 * paths, transforms/vector effects and existing admission apply. Arcs uses
 * analytic canonical Bezier endpoint curvature, circle/line intersection,
 * prescribed equal-radius adjustment and arc-distance miter clipping. Geometry
 * is in stroke user coordinates, or host coordinates for non-scaling strokes.
 * With normalized centerline curvature k and turn sign s, require1+s*k>0 and
 * abs(k/(1+s*k))<=1 before adjustment. Collapsed/inverted/excessive outer edges
 * and non-collinear undefined endpoint derivatives fail INVALID_DATA instead of
 * selecting round or another join. Nonzero abs(k) admits1e-12..1e12; unresolved
 * precision/overflow/underflow and bounded point/contour/work excess fail capacity.
 * Plans are constructor-local; failed construction publishes no font. Continuous
 * ellipse/basic-shape pieces share a stroke, distinct from marker vertices.
 * Quadratics elevate to the cubic offset convention before FT quantization;
 * circles for joins retain analytic source derivatives. All-line paths use the
 * specified zero-curvature miter-clip specialization. See IMPLEMENTATION for
 * formula sources, numeric limits and the strict profile.
 * Inherited paint-order admits normal or distinct fill/stroke/markers keywords,
 * appending omitted operations in normal order, including actual marker rendering.
 * Fill/stroke composite in that order before isolated opacity/clipping, with the
 * same paint-mode/error limits. No stroke failure selects a fill substitute.
 * Dash arrays admit up to64 nonnegative number/px/percentage values per declaration,
 * comma/white-space separation, odd repetition and per-subpath reset. All-zero
 * lists are solid by SVG semantics. Inherited signed dashoffset uses modulo phase;
 * percentages use the viewport diagonal. Finite positive pathLength calibrates
 * numeric distances, not percentages. Zero pathLength uses symbolic infinite
 * numeric scaling, preserving zero and finite percentage residues. Infinite
 * offsets modulo purely finite periods have no limit and fail capacity.
 * Curves retain Bezier geometry with bounded arc-length inversion; painted closed
 * seams join. Zero-width dashes use both tangent-oriented half caps. Parsed values
 * share4096/document; extracted16384 points/8192 contours and stroke export limits
 * apply. Arc integration/interval/scan steps charge64 units, with recursion24 and
 * inversion64; unresolved precision and nonprogress fail capacity. Styles borrow
 * constructor-owned values only. Object bounds still use the original geometry.
 * Local marker-start/mid/end and shorthand admit strict IDs, none/inherit/CSS,
 * strokeWidth/userSpaceOnUse units, number/percent size/ref, viewBox/aspect,
 * angle/auto/auto-start-reverse orientation and hidden/visible viewport overflow.
 * Styles come from definition ancestors. Compiled semantic vertices (<=24576)
 * exclude arc approximation points and retain zero-segment/closed-seam directions.
 * Start/end apply to the whole path; middle markers include intervening subpaths.
 * Marker instances share depth32/clip16/1024-visit and existing work/memory bounds.
 * Invalid references/cycles fail, never select another marker. Temporary viewport
 * context is restored on all exits. Viewport clips use existing alpha-mask coverage;
 * exact joint subpixel coverage is not claimed. Explicit context-fill/stroke
 * select the referring shape's or instantiating use's paint; recursive references
 * retain original bounds/matrix/viewport and source currentColor. Source operation
 * opacity is not copied. Absent context means no paint per SVG2. Synchronous
 * scopes restore on all exits; malformed references fail.
 * Context keywords are invalid for color/stop-color. Marker transform and overflow
 * auto/scroll remain unsupported in this bounded profile.
 * Vector/color/ABC or unlisted FNT/FON and PCF charsets return INVALID_DATA.
 * NE-FON requires a consistent FONTDIR. PE32/PE32+ resources admit section-relative
 * roots, cross-section payloads, UTF-16 names and language leaves. Each language's
 * FONTDIR must exactly match its fonts. The leaf order is the public face index;
 * selected raw FNT bytes open at decoder index0. No executable is loaded.
 * Up to96 sections,16 root types,512 resource leaves (256 fonts) and4096 region
 * claims; source/resource bounds, RVA overflow, partial overlaps, malformed trees
 * and invalid unselected fonts fail. Identical same-kind regions may be shared.
 * Bitmap faces with NF normalization needs
 * are unsupported. DPI/zoom requests need their own exact strike or fail.
 * No secondary font or glyph substitution. Defaults use face0, ratio1 and its
 * default axes. Construction failure publishes NULL. */
/* allocator is copied. Its context outlives the handle and any shared payload
 * retained by clones. It owns fixed font storage, FreeType/COLRv1/transport work,
 * shaping buffers and their immutable UCD callback carriers, constructor glyph
 * sets/page maps/compaction work, retained HB
 * blobs/sub-tables/writable copies, face objects/
 * closures, outer table accelerators, face cache nodes, Font/plan objects,
 * variation-coordinate/feature-key arrays, legacy callback storage, native OT
 * metric/scalar and GDEF shaping caches, GSUB/GPOS lookup slots/accelerators and
 * Ligature/PairPos caches, OT plan maps/builder vectors and temporary feature
 * indices, Arabic/Hangul/Indic/Khmer/USE script plan data and USE's Arabic child,
 * AAT maps/builders, morx/mort chain slots/sets and shared glyph-set scratch,
 * Arabic synthesized lookup plans/copies and their local serializer storage,
 * kern/kerx subtable arrays and left/right glyph collections,
 * avar2 scalar/output temporaries, outer
 * glyf scratch and its point/delta/index arrays. Parent
 * callbacks must be thread-safe when clones query/shape concurrently: lazy shared
 * shaping metadata allocations use this original descriptor. VARC/subset scalar-cache
 * users, Unicode/accelerator/plan-builder containers and other HB work, legacy/tstr and SVG
 * helpers remain separate domains. */
cleartty_status cleartty_font_create(stl_allocator allocator, vstr face_bytes,
    const cleartty_font_options *options, cleartty_font **out_font);
/* Exact collection face/axes/weight. weight0 uses the font default;100..1000
 * requires an admitted physical face or a supported exact variable wght.
 * Unknown/out-of-range axes or unsupported weight -> INVALID_DATA. Malformed
 * arguments -> INVALID_ARGUMENT; full atlas -> CAPACITY_EXCEEDED; allocation ->
 * OUT_OF_MEMORY. No clamping/nearest-face/alternate font. Inputs borrow for this
 * call only; destroy releases the complete result. Example: source={bytes,0},
 * axes parsed from "wght:650"; create_configured(allocator,source,&options,1,&axes,0,&font).
 * Row shaping leaves uncovered grapheme clusters without ink; text/grid remain. */
cleartty_status cleartty_font_create_configured(stl_allocator allocator, cleartty_font_source source, const cleartty_font_options *options,
    float icon_height_scale, const cleartty_font_axes *axes, uint32_t weight, cleartty_font **out_font);
/* Explicit ordered coverage chain of1..8 sources. Primary determines grid and
 * baseline, and alone receives axes; weight/pixel height apply to all faces.
 * The first face covering the entire grapheme shapes it. No discovered fonts
 * or alternate load path. Additional faces need no M/space. Each face owns one
 * atlas (original R8/RGBA8 format); aggregate decoded sources <=64MiB. Existing
 * per-face atlas/glyph and aggregate paint bounds apply; full -> CAPACITY_EXCEEDED.
 * Inputs borrow through return and are copied; NULL result on any failure.
 * Error contracts match create_configured. Clone retains the entire chain.
 * Example: sources={nerd_source,cjk_source}; create_chain(allocator,sources,2,
 * &options,1,&axes,400,&font). */
cleartty_status cleartty_font_create_chain(stl_allocator allocator, const cleartty_font_source *sources,
    size_t count, const cleartty_font_options *options, float icon_height_scale,
    const cleartty_font_axes *axes, uint32_t weight, cleartty_font **out_font);
/* Regular primary+explicit shared coverage chain, plus up to three independent
 * styled primaries. Regular owns the grid and axes. Additional primaries do not
 * become coverage candidates for other styles. Shared coverage faces keep the
 * explicitly selected regular weight; no synthetic style or primary substitution.
 * <=11 atlases and64MiB aggregate decoded sources, selected allocator/clone and
 * NULL-on-failure ownership as create_chain. Missing styles emit no ink without
 * altering text/cells. Single-face/chain constructors have no style selector.
 * Example: styled_chain(allocator,chain,2,styles,&options,1,&axes,400,&font). */
cleartty_status cleartty_font_create_styled_chain(stl_allocator allocator, const cleartty_font_source *sources,
    size_t count, const cleartty_font_style_source styles[CLEARTTY_FONT_STYLE_COUNT-1],
    const cleartty_font_options *options, float icon_height_scale,
    const cleartty_font_axes *axes, uint32_t weight, cleartty_font **out_font);
/* Construct an independent render handle retaining the same immutable payload:
 * decoded face, exact construction settings, metrics, glyphs, paints and atlas.
 * Each handle has its own mutable HarfBuzz buffer. Different handles may shape
 * concurrently; one handle still has one exclusive render owner. The complete
 * coverage chain is retained, with one buffer per face. No file IO,
 * rerasterization, shared shaping workspace or GPU-context owner.
 * source must survive this synchronous call; the clone survives its destruction.
 * Atlas/paint borrows remain valid while their borrowing handle lives. NULL on
 * failure; OUT_OF_MEMORY or refcount overflow CAPACITY_EXCEEDED leave the source
 * unchanged. Destroy each handle after its own readers/workers have joined.
 * allocator owns the new handle and its buffer object/info/position storage;
 * its context must outlive that handle. Other HarfBuzz domains remain separate.
 * The source payload's original allocator context outlives every retained clone.
 * Concurrent clone queries/shaping require that original allocator's callbacks
 * to support concurrent retained blob allocation/free. No allocator substitution.
 * Example: clone(allocator,font,&other_window_font), then destroy(font). */
cleartty_status cleartty_font_clone(stl_allocator allocator, const cleartty_font *source, cleartty_font **out_font);
/* Immutable queries: require a live font and non-NULL output. Return
 * INVALID_ARGUMENT without changing output for invalid arguments (including
 * non-scalar codepoints). Successful atlas output borrows until font destroy.
 * Missing glyph coverage is a successful false result, distinct from an invalid
 * query. Example: cleartty_font_metrics m; status=cleartty_font_get_metrics(font,&m). */
cleartty_status cleartty_font_get_metrics(const cleartty_font *font, cleartty_font_metrics *out_metrics);
cleartty_status cleartty_font_get_atlas(const cleartty_font *font, cleartty_font_atlas *out_atlas);
/* Ordered atlas inventory1..8. get_atlas returns primary/index0. get_atlas_at
 * returns the exact face/slot emitted in cleartty_cell_text.atlas. Borrowed pixels
 * survive until this chain handle dies; clone retains every face independently.
 * Invalid font/output/index -> INVALID_ARGUMENT without changing output. */
cleartty_status cleartty_font_get_atlas_count(const cleartty_font *font, size_t *out_count);
cleartty_status cleartty_font_get_atlas_at(const cleartty_font *font, size_t index, cleartty_font_atlas *out_atlas);
/* Immutable borrow, valid until font destroy; count0 has NULL items. Requires
 * live font/non-NULL outputs, else INVALID_ARGUMENT without output changes.
 * Headers/instructions follow render.h; no FT or render-owner state is retained.
 * Example: const cleartty_paint_instruction *ops; uint32_t n; cleartty_font_get_paints(font,&ops,&n). */
cleartty_status cleartty_font_get_paints(const cleartty_font *font, const cleartty_paint_instruction **out_items, uint32_t *out_count);
/* Nominal lookup may lazily select retained HB blob storage. Exact allocation
 * errors propagate with output unchanged; never interpreted as missing coverage. */
cleartty_status cleartty_font_has_codepoint(const cleartty_font *font, uint32_t codepoint, bool *out_present);
/* Same first-whole-grapheme nominal coverage choice as row shaping. A valid
 * 1..16 scalar view returns OK and face slot0..7, or SIZE_MAX when none covers
 * it. ZWJ/variation selectors/tags follow the row selector's existing policy;
 * selection does not guarantee visible ink or a single semantic emoji glyph.
 * Builds no atlas entry and does not mutate shaping buffers. Lazy retained blob
 * allocation uses the original selected domain; its error stops face selection.
 * Font and scalar storage borrow through return.
 * Invalid args/scalars -> INVALID_ARGUMENT; >16 scalars -> CAPACITY_EXCEEDED;
 * output unchanged on error. Example: resolve_grapheme(font,{text,2},&slot). */
cleartty_status cleartty_font_resolve_grapheme(const cleartty_font *font, cleartty_grapheme_view text, size_t *out_slot);
/*
 * Single render-owner operation. Output contains atlas coordinates, grid
 * positions and premultiplier-independent sRGB colors. Borrow lasts only for
 * this call; the caller owns the output storage. Terminal rows use LTR cells.
 * A valid grapheme not fully covered by this face emits no records; original
 * text, cell width, backgrounds and cursor/selection remain in the snapshot.
 * Runs break at those clusters: no other font, replacement glyph or partial
 * cluster is drawn. Missing coverage succeeds. Invalid arguments/data, malformed
 * shaping output, allocation and output-capacity errors still fail.
 * Buffer allocation returns its original CAPACITY_EXCEEDED/OUT_OF_MEMORY;
 * that buffer remains failed until handle destruction. No allocator substitution.
 * Rejected arguments leave outputs unchanged. After admission out_count starts at0;
 * a completed row reports required records even when output storage is too small.
 */
cleartty_status cleartty_font_build_row(cleartty_font *font, const cleartty_render_state *state,
                              uint32_t row, cleartty_cell_text *instances,
                              size_t capacity, size_t *out_count);
void cleartty_font_destroy(cleartty_font *font);

#endif
