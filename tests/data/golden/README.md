# Nerd Font raster baselines

Current strict-failure policy uses only the patched primary. An independent
FreeType cmap identifies covered tiles, which compare byte-exactly to the
unchanged patched PNGs. Each missing tile instead asserts INVALID_DATA and zero
row output; it is never replaced by another face. Actual primary-only sheets
are written as `primary-patched-{size}.png`. SymbolsOnly sheets below are
historical artifacts; the corresponding font-chain path has been removed.
The old all-413-success acceptance no longer applies.

These lossless grayscale PNGs exercise the public font/shaping path, not GPU color,
contrast, filtering or presentation. See the separate [M4 CPU](HEADLESS.md) and
[WGL GPU](GPU.md) frame baselines.

Each sheet contains all 413 ranges from `src/font/nf_generated.inc`, in order,
12 samples across. Each sample has a Unicode caption and three four-cell rows
placed side by side: occupied neighbor, blank neighbor, and line end. Caption text
uses the same pinned primary face. Ruler ticks outside the ink mark cell boundaries; ink is rendered
from returned atlas coordinates/bearings. Patched-face destination sizes are
represented directly by their normalized R8 rasters; GPU sampling is not inferred
from these images. Ordinary Unicode wide cells keep their actual width.

There are two pixel sizes (18 and 24) and two primary faces:

- `patched`: bundled JetBrains Mono Nerd Font, using the same outline constraints.
- `symbols`: test-only unpatched JetBrains Mono plus bundled SymbolsOnly 3.4.0.

The test-only unpatched face is unchanged from the same Ghostty reference revision
as the bundled patched face; provenance and hashes are in THIRD_PARTY_NOTICES.md.
No installed Windows fonts, driver, display DPI or GPU state determine the baseline.
FreeType/HarfBuzz versions remain controlled by the repository's vcpkg baseline.
The initial reviewed baselines use FreeType 2.13.3 and HarfBuzz 11.3.3.

| Primary path | 18 px | 24 px |
| --- | --- | --- |
| Unpatched + SymbolsOnly | [symbols-18.png](symbols-18.png) | [symbols-24.png](symbols-24.png) |
| Patched | [patched-18.png](patched-18.png) | [patched-24.png](patched-24.png) |

The single-threaded TinyTest fixture owns fonts, terminal/state, COM factory and
two fixed-limit pixel allocations (at most 32 MiB each, dimensions at most 8192).
Atlas views are immutable borrows bounded by the font owner. WIC objects are released
inside encoding/decoding calls before fixture teardown; no worker, queue or retained
view crosses those calls. Allocation, overflow, missing file, changed dimensions,
changed pixel format and any pixel difference fail the test. Partial construction
is cleaned in teardown. COM is uninitialized only after a successful initialization.

Run through the configured developer environment:

```powershell
cmake --build --preset win-msvc-release-user
ctest --preset win-msvc-release-user -R cleartty_font_golden_test --output-on-failure
```

Every run writes actual images under `build/Msvc2022-Release/Testing/Temporary/nf-golden/`.
Missing or changed baselines fail; tests never accept them or write this directory.
To update intentionally, inspect the actual sheets and the range/context behavior,
then copy only reviewed PNGs here and record the reason in HANDOFF.MD. Compression
bytes are not compared: WIC decodes the PNG and compares exact grayscale pixels.
The PNG helper follows Microsoft's [encoding](https://learn.microsoft.com/en-us/windows/win32/wic/-wic-creating-encoder)
and [decoding](https://learn.microsoft.com/en-us/windows/win32/wic/-wic-creating-decoder) contracts.

These baselines freeze reviewed project behavior; they do not certify upstream
pixel equivalence. All primary/configured-fallback/SymbolsOnly NF glyphs now use the
same codepoint constraint engine; no patched-face bitmap-confinement path remains.
