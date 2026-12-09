# GPU-free RenderState acceptance

The formal `cleartty_render_golden_test` exercises M4 without creating a window,
loading a GL backend, creating a graphics context or reading a display. It links
Render, FreeType and the existing test-only WIC PNG codec, not Platform/GL/Font.
Tests remain Windows-only because PNG I/O uses WIC; image generation itself is CPU.

The generic cell builder emits Unicode records (`glyph_x` is the codepoint and
the extent is1x1), not atlas coordinates. A test-only adapter explicitly resolves
each record with `FT_Get_Char_Index` in the pinned unpatched JetBrains Mono fixture,
then rasterizes and clips the resulting bitmap. It does not reinterpret codepoints
as atlas offsets, add a production fallback, or change the generic builder ABI.
Unsupported codepoints/record formats fail instead of substituting a glyph.

The adapter consumes the actual pass saved by `cleartty_recording_backend`: clear,
cell backgrounds, text instances. It uses integer coverage blending in encoded
8-bit RGB with opaque authored colors. Inverse consumes the emitted style flag;
representative Unicode/style/color/position records are checked numerically. Bold face selection,
HarfBuzz/Nerd Font geometry, GPU color/contrast/filtering and cursor presentation
are covered separately or remain tracked; these images do not claim GPU equivalence.

The scenes cover ASCII, indexed/RGB colors, inverse, DEC border and UK charset,
wide characters/continuations, row replacement/shortening/erasure and bank changes.
Incremental dirty-row builds retain untouched records and must match a new full
snapshot exactly. A clean sync must copy/rebuild zero rows and preserve the image.
Alternate-screen entry/exit must restore the primary image and background paint.

Reviewed images: [initial](render-initial.png), [dirty-row update](render-damage.png),
[alternate screen](render-alternate.png). Primary restoration reuses the initial
baseline rather than accepting a separate restored image.

All resources have one fixture owner on one thread: copied font bytes outlive the
borrowed FreeType face; each glyph bitmap is consumed before the next load; face
and library are destroyed before bytes. Six-by40 records and row counts are fixed
arrays. Pixel storage is caller-owned and capped by the shared32MiB/8192 PNG limits.
Recording snapshots and arrays are borrowed only during painting. Errors stop the
case, teardown releases partial setup, and no worker, queue or deferred borrow exists.

```powershell
cmake --build --preset win-msvc-release-user
ctest --preset win-msvc-release-user -R cleartty_render_golden_test --output-on-failure
```

Tests write actual PNGs to `build/Msvc2022-Release/Testing/Temporary/render-golden/`.
Baseline dimensions, format and every RGBA byte must match exactly, with no GPU
tolerance. Missing/changed PNGs fail; tests never write or auto-accept source files.
Review intentional candidates, copy individual files here and record the reason in
HANDOFF.MD. The pinned font/provenance and codec ownership rules are shared with
[the font baselines](README.md); [WGL images](GPU.md) exercise the separate GPU path.
