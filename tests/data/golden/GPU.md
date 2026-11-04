# GPU frame baselines

Current strict-failure policy runs the four synthetic color-policy sheets.
The two mixed-font text sheets described below are historical artifacts; their
font-chain and context-recovery cases have been withdrawn. Original PNG files
are unchanged. Ordinary primary shaping, resize and resource adoption remain
covered by the numerical GPU suite.

This is WGL/M5 backend coverage and requires an OpenGL4.3 implementation.
The original design's M4 GPU-free acceptance is covered separately by
[HEADLESS.md](HEADLESS.md).

The GPU suite reads the real renderer's sRGB offscreen framebuffer before presentation.
The hidden fixture window has an exact client size; desktop composition, window
occlusion, vsync and the user's display DPI are not image inputs. OpenGL rows are
flipped once into PNG top-left order. Raw framebuffer RGBA bytes are preserved,
including premultiplied values in the translucent-clear panel; PNG is a lossless
container, not a color-managed screenshot conversion.

Four synthetic sheets cover contrast disabled / ratio 4.5, each with linear coverage
correction off/on. Each sheet has four panels: steady block, underline, bar, hidden
cursor. The first three panels use an opaque clear; the hidden panel uses alpha128.
Rows exercise dark/light backgrounds, authored text opacity, color-pair contrast and
exemptions, composited background opacity, scaled sampling, negative bearings/viewport
clipping, and wide-cell cursor coverage. Atlas coverage is deterministic test data.

Two text images use the pinned unpatched JetBrains Mono + SymbolsOnly chain with
ligatures off/on. Actual VT input exercises indexed/RGB colors, inverse, DEC borders,
contrast exemptions and NF contextual widths. A two-row incremental update must
produce the exact same frame as a new full RenderState snapshot. Resize-away/back
and context recovery must reproduce that frame exactly on the same GPU.

| Contrast ratio | Correction off | Correction on |
| --- | --- | --- |
| 1 (disabled) | [gpu-color-0-0.png](gpu-color-0-0.png) | [gpu-color-0-1.png](gpu-color-0-1.png) |
| 4.5 | [gpu-color-1-0.png](gpu-color-1-0.png) | [gpu-color-1-1.png](gpu-color-1-1.png) |

Text: [ligatures off](gpu-text-0.png), [ligatures on](gpu-text-1.png).
Initial reviewed GPU: NVIDIA GeForce RTX4060 Laptop, OpenGL4.3.0, driver571.96.

Baseline RGB may differ by at most one 8-bit level; alpha must be exact. This agrees
with existing numerical GL tests (for example half coverage187..189). The comparison
is not resized, blurred or registered, and permits no other error threshold. Same-GPU
repeat/damage/resize/recovery comparisons are byte-exact. A formal codec/comparator
case checks RGBA round-trip, accepted one-level RGB, rejected two-level RGB, and
rejected one-level alpha differences. The suite reports GL vendor/renderer/version
and the first mismatching pixel/channel; actual PNGs remain in the build tree.

Ownership is single-threaded: the TinyTest fixture owns HWND, renderer/context,
fonts, terminal/snapshots, COM factory and pixel buffers. The context is released
before renderer destruction; fonts outlive renderer borrows; HWND is destroyed last.
WIC calls borrow pixels synchronously and release local interfaces before returning.
Each PNG buffer is bounded by32MiB and8192 per dimension, including channel count.
Instance caches have a fixed row/column bound. No queue, global input, worker, font
installation or machine/driver setting is changed. Failures stop the case and teardown
releases partial construction. Tests never write source baselines or accept updates.

```powershell
cmake --build --preset win-msvc-release-user
ctest --preset win-msvc-release-user -R cleartty_gl_golden_test --output-on-failure
```

Actual files are under `build/Msvc2022-Release/Testing/Temporary/gl-golden/`. Review
intentional changes before copying individual files to this directory; record the
reason and validation in HANDOFF.MD. No universal driver/hardware, TDR, presentation
or performance certification is implied by a passing local baseline.

RGBA bytes are losslessly reordered to/from the Microsoft WIC PNG codec's native
BGRA layout using a bounded32KiB row buffer, with no color or alpha conversion.
See the documented
[native pixel formats](https://learn.microsoft.com/en-us/windows/win32/wic/-wic-codec-native-pixel-formats).
