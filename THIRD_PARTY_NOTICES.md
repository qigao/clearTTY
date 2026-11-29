# Third-party notices

ClearTTY's project-owned material is licensed under the Apache License, Version
2.0; see [LICENSE](LICENSE) and [NOTICE](NOTICE). The third-party material
identified below retains its own copyright notices and license terms.

ClearTTY consumes library dependencies through the versioned vcpkg manifest. Versions
below are the packages resolved by that manifest and project overlays, not a separate
version-selection mechanism. Data-only imports are identified separately below.

| Dependency | Resolved version | Source | License |
| --- | --- | --- | --- |
| glad | 0.1.36 | https://github.com/Dav1dde/glad | MIT; generated Khronos material also carries Apache-2.0/Khronos notices |
| FreeType | 2.13.3, shared vcpkg-cache port revision3 | https://gitlab.freedesktop.org/freetype/freetype | FreeType License (FTL), selected from its dual-license offer |
| libpng | 1.6.59 | https://github.com/pnggroup/libpng/tree/v1.6.59 | PNG Reference Library License v2 |
| libjpeg-turbo | 3.2.0, local port revision1 | https://github.com/libjpeg-turbo/libjpeg-turbo/tree/3.2.0 | IJG License; BSD-3-Clause (see installed notices) |
| aklomp/base64 | 0.5.2, port revision1; commit9e8ed65048ff0f703fad3deb03bf66ac7f78a4d7 | https://github.com/aklomp/base64 | BSD-2-Clause |
| zlib | 1.3.2, port revision2 | https://www.zlib.net/ | Zlib License |
| bzip2 | 1.0.8, port revision6 | https://sourceware.org/bzip2/ | bzip2-1.0.6 (BSD-style) |
| GNU libiconv | 1.19 | https://www.gnu.org/software/libiconv/ | LGPL-2.1-or-later (library/headers) |
| Expat | 2.9.0, R_2_9_0 | https://github.com/libexpat/libexpat/tree/R_2_9_0 | MIT |
| HarfBuzz | 11.3.3, local port revision22 | https://github.com/harfbuzz/harfbuzz | Old MIT / MIT-Modern-Variant and MIT |
| TRE | 0.9.0, local port revision1; commit71bfcaf0af3994384987c6c2679ed7d078ffe189 | https://github.com/laurikari/tre | BSD-2-Clause |
| iniparser | 4.3.2, local port revision1 | https://gitlab.com/iniparser/iniparser | MIT; bounded-line patch recorded below |
| vcpkg Meson helper | 1.9.0, local port revision1 | https://github.com/microsoft/vcpkg/tree/b1b19307e2d2ec1eefbdb7ea069de7d4bcd31f01/ports/vcpkg-tool-meson | MIT (vcpkg scripts); Meson itself Apache-2.0 |
| Microsoft ConPTY / OpenConsole | Microsoft.Windows.Console.ConPTY1.25.260930003 | https://www.nuget.org/packages/Microsoft.Windows.Console.ConPTY/1.25.260930003 | MIT |
| JetBrains Mono Nerd Font Regular/Bold | bundled assets from the reference checkout below | https://github.com/JetBrains/JetBrainsMono and https://github.com/ryanoasis/nerd-fonts | SIL Open Font License 1.1 |

This software is based in part on the work of the FreeType Team.
Portions of this software are copyright (C) 2024 The FreeType Project (https://freetype.org/).
All rights reserved.

Standalone Windows archives also include Microsoft Visual C++ runtime DLLs
from the active compiler's redistributable payload. The build selects that
payload only through `VCToolsRedistDir` and the target architecture supplied by
`VsDevCmd`; it does not download or select another Visual Studio installation.
These DLLs remain Microsoft components under the applicable Visual Studio
redistribution terms: https://learn.microsoft.com/en-us/visualstudio/releases/2026/redistribution.

Non-Unicode PCF and explicit single-byte FNT use GNU libiconv1.19 through the existing vcpkg pipeline, with
constant encoding names and strict conversion (no transliteration/ignore/replacement).
FNT's former hand-authored CP1252 constants have been removed. Known undefined
SBCS slots have no Unicode mapping; all other conversion failures propagate.
No mapping-file asset or system-locale conversion is copied into the project.
Only its dynamically linked library is deployed; its GPL command-line program
and documentation are not part of the ClearTTY installation. Unchanged package
copyright/COPYING.LIB/COPYING notices install under
`share/cleartty/licenses/libiconv/copyright`. Library source is available at
[GNU libiconv1.19](https://ftp.gnu.org/gnu/libiconv/libiconv-1.19.tar.gz);
the vcpkg recipe records the archive SHA512 and its three MSVC/exports/module-path
patches. ClearTTY adds no upstream source modifications. Upstream NEWS records
the1.19 GB18030 conversion correction and native-Windows relocation fix;
this is release-history evidence, not a security-audit claim.

The complete license and copyright files supplied by these vcpkg packages are installed unchanged
under `share/cleartty/licenses/<dependency>/copyright`. The same files are available in the active
vcpkg installation under `share/<dependency>/copyright`. vcpkg's own port patches remain owned and
recorded by vcpkg; project-specific patches are described below.

FreeType and HarfBuzz are private implementation dependencies of the font module. glad is a private
implementation dependency of the Windows renderer. The public interfaces expose none of their
types. Loader initialization is serialized, and rendering uses per-context dispatch copies.
FreeType's PNG feature uses libpng/zlib for CBDT/sbix glyphs. libpng source is pinned
unmodified to v1.6.59 in ports/libpng; its copied vcpkg recipe origin, MIT port
license and local recipe changes are recorded there. Version1.6.59 incorporates
upstream's CVE-2026-46675 fix (https://libpng.org/pub/png/libpng.html). No decoder
security guarantee is implied. zlib is selected through the manifest override.
Expat is a private C implementation dependency of the bounded OpenType SVG font
adapter. ports/expat pins unmodified R_2_9_0 and its archive SHA512; recipe origin,
the MIT port license and local recipe changes are recorded there. The release
includes upstream's fixes for CVE-2026-102633 and CVE-2026-77214; see its
[change history](https://github.com/libexpat/libexpat/blob/R_2_9_0/expat/Changes).
This is not a decoder security guarantee. Each constructor owns a parser with
bounded allocations; DTD/entity declarations and processing instructions fail,
and no external resource handler or process-global allocator hook is installed.
TRE is a private static implementation dependency of VT regex search. The existing
vcpkg-cache overlay applies its pointer-width-alignment.patch; ClearTTY makes no
additional upstream changes. Each synchronous search owns and frees its compiled
pattern and matcher allocations; no process-global locale change is performed.

The Common image codec shares libpng/zlib between Kitty and SVG. Checksums,
complete stream/chunk boundaries, warnings and palette indices are validated;
damaged input never produces partial or replacement pixels. Decoder allocations
are bounded per synchronous call. No stdio source or global configuration hook is
installed. The former stb PNG/zlib decoder is no longer compiled or depended on.

libbzip2 is a private C dependency of font source transport. Version1.0.8/port6
comes from the manifest's vcpkg registry, with its normal import/export patch;
ClearTTY makes no upstream changes. Its unchanged copyright/license installs to
share/cleartty/licenses/bzip2/copyright. The source CHANGES records the selector
bounds correction for CVE-2019-12900; no decoder security guarantee is implied.
Only per-call low-level memory decompression is used, with bounded allocations
and strict stream/CRC validation. The tool/recovery feature is disabled; no stdio,
environment-controlled codec selection, low-memory retry or global state is used.
Upstream maintenance/release and API history: https://sourceware.org/bzip2/ and
https://sourceware.org/bzip2/manual/manual.html.

SVG embedded images use existing libpng with strict chunk/CRC/warning/palette
admission and libjpeg-turbo's libjpeg C API for8-bit gray/RGB/YCbCr JPEG. JPEG
warnings are fatal. Input is memory-only, with dimension, pixel, intermediate
memory and scan bounds. Per-decoder state is independent. The vcpkg port's
unmodified upstream source and normal port patches are used; licenses install to
share/cleartty/licenses/libjpeg-turbo. Maintenance/release history:
https://github.com/libjpeg-turbo/libjpeg-turbo/releases.
This software is based in part on the work of the Independent JPEG Group.

The project-owned ports/cleartty-conpty adapter installs unchanged Microsoft
NuGet headers, import libraries, conpty.dll and matching architecture OpenConsole.exe.
Package SHA512 is pinned in its portfile. The MIT license is separately downloaded
from Microsoft's upstream repository with a pinned SHA512 and installed unchanged.
ClearTTY uses the redistributable Conpty* APIs consistently, requires the loaded
DLL and host beside its executable, and does not select the system ConPTY as an
alternate path. Both DLL and host are required redistribution files. There are no
Microsoft implementation patches. The adapter's source/version/license are owned
by this manifest and local overlay, not by modifications to the shared cache.

Salts is consumed from the separately installed SDK selected by `SALTS_ROOT`; preserve that SDK's
license and notices when redistributing its runtime. Microsoft Windows fonts are read from the
host installation for explicitly selected primary faces and tests, and are not redistributed with this project.

## Unicode width data

`src/vt/width_generated.inc` contains 123 merged W/F ranges mechanically derived from
Unicode 17.0.0 [EastAsianWidth.txt](https://www.unicode.org/Public/17.0.0/ucd/EastAsianWidth.txt),
copyright 2025 Unicode, Inc. The importer `tools/import-unicode-width.ps1` requires source SHA-256
`EA7CE50F3444A050333448DFFEF1CADD9325AF55CBB764B4A2280FAF52170A33`.
The following [Unicode License V3](https://www.unicode.org/license.txt) applies to these data:

UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright 漏 1991-2026 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY
DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.
Permission is hereby granted, free of charge, to any person obtaining a
copy of data files and any associated documentation (the "Data Files") or
software and any associated documentation (the "Software") to deal in the
Data Files or Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, and/or sell
copies of the Data Files or Software, and to permit persons to whom the
Data Files or Software are furnished to do so, provided that either (a)
this copyright and permission notice appear with all copies of the Data
Files or Software, or (b) this copyright and permission notice appear in
associated Documentation.
THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
THIRD PARTY RIGHTS.
IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
FILES OR SOFTWARE.
Except as contained in this notice, the name of a copyright holder shall
not be used in advertising or otherwise to promote the sale, use or other
dealings in these Data Files or Software without prior written
authorization of the copyright holder.

## Kitty placeholder coordinate data

`src/vt/kitty_diacritics_generated.inc` contains297 ordered combining-character
property values from the Kitty graphics protocol's Unicode6.0.0-derived
[rowcolumn-diacritics.txt](https://sw.kovidgoyal.net/kitty/_downloads/f0a0de9ec8d9ff4456206db8e0814937/rowcolumn-diacritics.txt).
The character property data are attributed to Unicode, Inc.; see the Unicode
data notice above. `tools/import-kitty-diacritics.ps1` requires source SHA256
`A80368B3272C41D8B50F3F640CF4305B6423E5A1AAE6B72A405129BC29425F2C`.
No Ghostty/Kitty parser implementation is copied into the project.

## Bundled font and geometry data

`tests/data/JetBrainsMonoNoNF-Regular.ttf` is an unchanged test-only JetBrains Mono
Regular face from the same Ghostty reference commit `119b9270c8585fa3ae6969c353767fab5a32e438`,
path `src/font/res/JetBrainsMonoNoNF-Regular.ttf`. Its 273,900 bytes have SHA-256
`A0BF60EF0F83C5ED4D7A75D45838548B1F6873372DFAC88F71804491898D138F`.
Copyright 2020 The JetBrains Mono Project Authors (https://github.com/JetBrains/JetBrainsMono).
It uses the SIL Open Font License 1.1 retained at `assets/fonts/OFL.txt`; it is not
embedded, installed or modified. Fixed test fonts keep golden images independent
of installed Windows font versions. Golden PNGs are project test output.

`assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf` is copied unchanged from
[Nerd Fonts v3.4.0](https://github.com/ryanoasis/nerd-fonts/tree/v3.4.0/patched-fonts/NerdFontsSymbolsOnly).
The 2,440,316-byte Regular face has SHA-256
`71DB104AA66567D0EFE0B98758F9DFC1895573A453FE85FB53D1C38544A55106`.
It is retained as an upstream reference/test asset, without an automatic routing
or embedded resource path. FreeType/HarfBuzz supply font parsing/rasterization.
The accompanying unmodified `LICENSE` and the release's root license
(`UPSTREAM-LICENSE`) remain beside the source asset.
Version and hash must be updated together with geometry validation when upgrading.
The file remains unmodified and keeps its original font family name.

`assets/fonts/JetBrainsMonoNerdFont-Regular.ttf` is copied unchanged from the supplied Ghostty
Windows reference checkout at commit `119b9270c8585fa3ae6969c353767fab5a32e438`, path
`src/font/res/JetBrainsMonoNerdFont-Regular.ttf`. SHA-256:
`A2F4268A1719B95D1F1448376173A42317919CB598423F18EA327EACA13DD916`.
The accompanying unchanged `assets/fonts/JetBrainsMonoNerdFont-Bold.ttf` comes from
the same commit's `src/font/res/JetBrainsMonoNerdFont-Bold.ttf`, SHA-256
`ECE02BAA478A98F3B6EA0C276C1A9207C6BBDCBDE04B8010542F2B0671432438`.
Both physical faces are retained as source/test assets and may be selected by an
explicit configuration file path. Neither is embedded or selected by default.
Copyright 2020 The JetBrains Mono Project Authors (https://github.com/JetBrains/JetBrainsMono).
The Nerd Fonts project is copyright (c) 2014 Ryan L McIntyre. The accompanying unmodified
`assets/fonts/OFL.txt` is installed with the distribution. The source fonts are
not renamed or modified.

`src/font/nf_generated.inc` is a mechanical conversion of the same reference checkout's
`src/font/nerd_font_attributes.zig` (Nerd Fonts 3.4.0). The importer checks source SHA-256
`1C8D3EE481A1234340EC882BE08B0BE02D00CD72D155B2D97C4FA186195FF87A` before converting
literal ranges/attributes; it executes no upstream Python/eval code. The generated data contains
413 ranges and 276 constraints. Geometry calculations were also informed by `src/font/Glyph.zig`.

Ghostty is copyright (c) 2024 Mitchell Hashimoto, Ghostty contributors.
The upstream Nerd Fonts patcher is copyright (c) 2014 Ryan L McIntyre.
Both source contributions are used under the following MIT license:

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

The llvm-mingw Salts SDK build uses the existing pinned Zstandard dependency
`1.6.0-dev.20260701`, source commit `5c7b7bad26808e6b40ac3b3d0075466e27738a9d`.
The local `ports/zstd` recipe preserves the qigao/vcpkg-cache pinned source/hash
and upstream BSD-3-Clause OR GPL-2.0-only notices. Its CMake-only patch tests
`CMAKE_CXX_COMPILER_LOADED` before checking C++ flags, because a named C++ compiler
does not enable that language in a C-only dependency build. No codec source,
compression behavior, feature selection or dependency version is changed.

The local `ports/libiconv` recipe preserves vcpkg's libiconv 1.19 archive/hash
and its LGPL/GPL notices. For llvm-mingw x64 it selects the installed target
linker wrapper for Autotools capability probes, so requested shared libraries
are actually built. A missing shared library fails the port. Source conversion
algorithms, encoding selection and the version are unchanged.

The pinned Salts SDK commit `6cf093dc053db98bb21b1788eb2fc1ada4df195e` is built
locally with `cmake/sdk-patches/salts-windows-alignment.patch`: Windows aligned
allocation is selected by OS, GNU Clang uses TinyTest's GNU constructor path,
optional generated Interface/atomic helpers are annotated without changing
their ABI, and existing C/C++ reflection suites include alignment regressions. Original
Salts SDK license payload is preserved in the portable runtime component.

The llvm-mingw portable profile includes the selected installation's libc++,
libunwind and winpthreads runtime DLLs. LLVM's Apache-2.0 license with LLVM
exceptions, the MinGW runtime notice and winpthreads notice are installed under
`share/cleartty/licenses/llvm-mingw`. These are compiler runtime dependencies;
they do not replace a configured product library after an error.

## iniparser

iniparser 4.3.2, Copyright (c) 2000-2024 Nicolas Devillard and contributors,
MIT License. Upstream: https://gitlab.com/iniparser/iniparser; tagged source
mirror: https://github.com/ndevilla/iniparser/tree/v4.3.2.
The local vcpkg overlay pins the archive SHA512 and records the bounded
line-lexer/strict-quote/allocation-error changes in
`ports/iniparser/bounded-line-parser.patch`. No upstream source is copied into
first-party modules. Runtime packages include the complete upstream license in
`share/cleartty/licenses/iniparser/copyright`.


## Bundled terminal palettes

Solarized Dark/Light, One Dark, Nord, Dracula and Gruvbox Dark palettes are
adapted from the Alacritty theme collection, revision `95615789c5eddee1c5407a520cd9959a86fa4716`.
Source: https://github.com/alacritty/alacritty-theme/tree/95615789c5eddee1c5407a520cd9959a86fa4716/themes.
Changes: INI field mapping and explicit inverse-primary selection/cursor colors.
All16 ANSI colors and primary foreground/background retain their upstream values.
The existing dark.ini palette is unchanged.

Upstream Apache-2.0 license follows unchanged:

```text
                              Apache License
                        Version 2.0, January 2004
                     http://www.apache.org/licenses/

TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

1. Definitions.

   "License" shall mean the terms and conditions for use, reproduction,
   and distribution as defined by Sections 1 through 9 of this document.

   "Licensor" shall mean the copyright owner or entity authorized by
   the copyright owner that is granting the License.

   "Legal Entity" shall mean the union of the acting entity and all
   other entities that control, are controlled by, or are under common
   control with that entity. For the purposes of this definition,
   "control" means (i) the power, direct or indirect, to cause the
   direction or management of such entity, whether by contract or
   otherwise, or (ii) ownership of fifty percent (50%) or more of the
   outstanding shares, or (iii) beneficial ownership of such entity.

   "You" (or "Your") shall mean an individual or Legal Entity
   exercising permissions granted by this License.

   "Source" form shall mean the preferred form for making modifications,
   including but not limited to software source code, documentation
   source, and configuration files.

   "Object" form shall mean any form resulting from mechanical
   transformation or translation of a Source form, including but
   not limited to compiled object code, generated documentation,
   and conversions to other media types.

   "Work" shall mean the work of authorship, whether in Source or
   Object form, made available under the License, as indicated by a
   copyright notice that is included in or attached to the work
   (an example is provided in the Appendix below).

   "Derivative Works" shall mean any work, whether in Source or Object
   form, that is based on (or derived from) the Work and for which the
   editorial revisions, annotations, elaborations, or other modifications
   represent, as a whole, an original work of authorship. For the purposes
   of this License, Derivative Works shall not include works that remain
   separable from, or merely link (or bind by name) to the interfaces of,
   the Work and Derivative Works thereof.

   "Contribution" shall mean any work of authorship, including
   the original version of the Work and any modifications or additions
   to that Work or Derivative Works thereof, that is intentionally
   submitted to Licensor for inclusion in the Work by the copyright owner
   or by an individual or Legal Entity authorized to submit on behalf of
   the copyright owner. For the purposes of this definition, "submitted"
   means any form of electronic, verbal, or written communication sent
   to the Licensor or its representatives, including but not limited to
   communication on electronic mailing lists, source code control systems,
   and issue tracking systems that are managed by, or on behalf of, the
   Licensor for the purpose of discussing and improving the Work, but
   excluding communication that is conspicuously marked or otherwise
   designated in writing by the copyright owner as "Not a Contribution."

   "Contributor" shall mean Licensor and any individual or Legal Entity
   on behalf of whom a Contribution has been received by Licensor and
   subsequently incorporated within the Work.

2. Grant of Copyright License. Subject to the terms and conditions of
   this License, each Contributor hereby grants to You a perpetual,
   worldwide, non-exclusive, no-charge, royalty-free, irrevocable
   copyright license to reproduce, prepare Derivative Works of,
   publicly display, publicly perform, sublicense, and distribute the
   Work and such Derivative Works in Source or Object form.

3. Grant of Patent License. Subject to the terms and conditions of
   this License, each Contributor hereby grants to You a perpetual,
   worldwide, non-exclusive, no-charge, royalty-free, irrevocable
   (except as stated in this section) patent license to make, have made,
   use, offer to sell, sell, import, and otherwise transfer the Work,
   where such license applies only to those patent claims licensable
   by such Contributor that are necessarily infringed by their
   Contribution(s) alone or by combination of their Contribution(s)
   with the Work to which such Contribution(s) was submitted. If You
   institute patent litigation against any entity (including a
   cross-claim or counterclaim in a lawsuit) alleging that the Work
   or a Contribution incorporated within the Work constitutes direct
   or contributory patent infringement, then any patent licenses
   granted to You under this License for that Work shall terminate
   as of the date such litigation is filed.

4. Redistribution. You may reproduce and distribute copies of the
   Work or Derivative Works thereof in any medium, with or without
   modifications, and in Source or Object form, provided that You
   meet the following conditions:

   (a) You must give any other recipients of the Work or
       Derivative Works a copy of this License; and

   (b) You must cause any modified files to carry prominent notices
       stating that You changed the files; and

   (c) You must retain, in the Source form of any Derivative Works
       that You distribute, all copyright, patent, trademark, and
       attribution notices from the Source form of the Work,
       excluding those notices that do not pertain to any part of
       the Derivative Works; and

   (d) If the Work includes a "NOTICE" text file as part of its
       distribution, then any Derivative Works that You distribute must
       include a readable copy of the attribution notices contained
       within such NOTICE file, excluding those notices that do not
       pertain to any part of the Derivative Works, in at least one
       of the following places: within a NOTICE text file distributed
       as part of the Derivative Works; within the Source form or
       documentation, if provided along with the Derivative Works; or,
       within a display generated by the Derivative Works, if and
       wherever such third-party notices normally appear. The contents
       of the NOTICE file are for informational purposes only and
       do not modify the License. You may add Your own attribution
       notices within Derivative Works that You distribute, alongside
       or as an addendum to the NOTICE text from the Work, provided
       that such additional attribution notices cannot be construed
       as modifying the License.

   You may add Your own copyright statement to Your modifications and
   may provide additional or different license terms and conditions
   for use, reproduction, or distribution of Your modifications, or
   for any such Derivative Works as a whole, provided Your use,
   reproduction, and distribution of the Work otherwise complies with
   the conditions stated in this License.

5. Submission of Contributions. Unless You explicitly state otherwise,
   any Contribution intentionally submitted for inclusion in the Work
   by You to the Licensor shall be under the terms and conditions of
   this License, without any additional terms or conditions.
   Notwithstanding the above, nothing herein shall supersede or modify
   the terms of any separate license agreement you may have executed
   with Licensor regarding such Contributions.

6. Trademarks. This License does not grant permission to use the trade
   names, trademarks, service marks, or product names of the Licensor,
   except as required for reasonable and customary use in describing the
   origin of the Work and reproducing the content of the NOTICE file.

7. Disclaimer of Warranty. Unless required by applicable law or
   agreed to in writing, Licensor provides the Work (and each
   Contributor provides its Contributions) on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or
   implied, including, without limitation, any warranties or conditions
   of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A
   PARTICULAR PURPOSE. You are solely responsible for determining the
   appropriateness of using or redistributing the Work and assume any
   risks associated with Your exercise of permissions under this License.

8. Limitation of Liability. In no event and under no legal theory,
   whether in tort (including negligence), contract, or otherwise,
   unless required by applicable law (such as deliberate and grossly
   negligent acts) or agreed to in writing, shall any Contributor be
   liable to You for damages, including any direct, indirect, special,
   incidental, or consequential damages of any character arising as a
   result of this License or out of the use or inability to use the
   Work (including but not limited to damages for loss of goodwill,
   work stoppage, computer failure or malfunction, or any and all
   other commercial damages or losses), even if such Contributor
   has been advised of the possibility of such damages.

9. Accepting Warranty or Additional Liability. While redistributing
   the Work or Derivative Works thereof, You may choose to offer,
   and charge a fee for, acceptance of support, warranty, indemnity,
   or other liability obligations and/or rights consistent with this
   License. However, in accepting such obligations, You may act only
   on Your own behalf and on Your sole responsibility, not on behalf
   of any other Contributor, and only if You agree to indemnify,
   defend, and hold each Contributor harmless for any liability
   incurred by, or claims asserted against, such Contributor by reason
   of your accepting any such warranty or additional liability.

END OF TERMS AND CONDITIONS

APPENDIX: How to apply the Apache License to your work.

   To apply the Apache License to your work, attach the following
   boilerplate notice, with the fields enclosed by brackets "[]"
   replaced with your own identifying information. (Don't include
   the brackets!)  The text should be enclosed in the appropriate
   comment syntax for the file format. We also recommend that a
   file or class name and description of purpose be included on the
   same "printed page" as the copyright notice for easier
   identification within third-party archives.

Copyright 2019-2023 indrajit
Copyright 2023-     The Alacritty Project

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

	http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.

```

## FreeType allocation rollback patch and vcpkg port recipe

The shared [vcpkg-cache FreeType port](https://github.com/qigao/vcpkg-cache/tree/fb4283a43bd2e224408e3966bb28f0ee8a715f14/ports/freetype) pins upstream VER-2-13-3 with the original archive SHA512. The
recipe and its original patches come from microsoft/vcpkg's2.13.3 port tree
8a2c633dcc14eaabdb31cf4637242f4e3c2f3fa2; original files were verified against
the installed SPDX checksums before editing. Source: https://github.com/microsoft/vcpkg.
The new hash-allocation-rollback.patch changes src/base/fthash.c: destruction
skips a hash whose backing table was never allocated, and failed rehash restores
the old table/size/limit before returning the allocation error. This fixes the
observed BDF OOM crash through bdf_free_font/ft_hash_str_free and preserves owned
entries on failed growth. No alternate decoder/allocator or successful recovery
is introduced. All upstream FreeType notices/licenses remain installed unchanged.
Patch source context: https://github.com/freetype/freetype/blob/VER-2-13-3/src/base/fthash.c.
Local revision2 adds bdf-property-allocation-rollback.patch in src/bdf/bdflib.c.
If registering a newly copied user-property name fails, release that unpublished
name before returning the original allocation error. It has not yet entered the
nuser_props cleanup range. The font/hash teardown remains responsible for the
other storage; there is no decoding retry or alternate allocator. The ordinary
font allocation fault suite covers the observed BITS_PER_PIXEL failure through
raw/compressed native font construction. Source context:
https://github.com/freetype/freetype/blob/VER-2-13-3/src/bdf/bdflib.c.
The copied vcpkg recipe is covered by the following unchanged MIT license:

MIT License

Copyright (c) Microsoft Corporation

Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the "Software"), to deal in the Software
without restriction, including without limitation the rights to use, copy, modify,
merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to the following
conditions:

The above copyright notice and this permission notice shall be included in all copies
or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## vcpkg Meson helper scripts

The local helper overlay copies the manifest-selected upstream port and passes
its configured concurrency to Ninja. Sources and removal condition are recorded
in ports/vcpkg-tool-meson/README.md. The following upstream license covers the
copied scripts and port patches (the Meson tool has its own installed notice):

MIT License

Copyright (c) Microsoft Corporation

Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the "Software"), to deal in the Software
without restriction, including without limitation the rights to use, copy, modify,
merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to the following
conditions:

The above copyright notice and this permission notice shall be included in all copies
or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.


## X.Org named color data

assets/colors/x11-rgb.txt is unchanged rgb.txt from X.Org rgb1.1.1 (2025-12-31).
Source: https://xorg.freedesktop.org/archive/individual/app/rgb-1.1.1.tar.xz

Archive SHA256: c80ff280a02f56c30fadc2dfa210fc6979c4ab968afa315278cb97768b64ecab.
Data SHA256: f8e3a7bea17acc0b91e6285c5d32001db27d84c4461c655afdbce9dbeb4fb6f0.

Only data is imported; no upstream executable/library code is compiled. The project
import tool emits a sorted, ASCII-folded immutable VT table from all782 source rows.
Runtime lookup has no IO, state, ABI, thread or platform dependency. The existing SVG
CSS catalog is insufficient because X11 uses different values for several same-name
colors. No new package is introduced. Unknown names reject the OSC command, with no
system lookup or substitute value. Formal tests use the unchanged source catalog.
The following is the complete upstream COPYING notice (no local license changes):

Copyright 1985, 1989, 1998  The Open Group

Permission to use, copy, modify, distribute, and sell this software and its
documentation for any purpose is hereby granted without fee, provided that
the above copyright notice appear in all copies and that both that
copyright notice and this permission notice appear in supporting
documentation.

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE OPEN GROUP BE LIABLE FOR ANY CLAIM, DAMAGES OR
OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
OTHER DEALINGS IN THE SOFTWARE.

Except as contained in this notice, the name of The Open Group shall
not be used in advertising or otherwise to promote the sale, use or
other dealings in this Software without prior written authorization
from The Open Group.

Copyright (c) 1994, 2008, Oracle and/or its affiliates.

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.

Base64 decode uses the same aklomp/base64 implementation as the installed Salts
Core wrapper, linked directly because that SDK exposes only malloc-owned decode
results. The existing vcpkg-cache port builds a static library, CLI/OpenMP off,
with no ClearTTY changes to upstream sources. Its pinned commit archive SHA512
and build options are recorded by the cache recipe. The unchanged copyright
installs under `share/cleartty/licenses/aklomp-base64/copyright`. This adds an
explicit build/export dependency; there is no additional runtime DLL. See the
selected payload ownership protocol in docs/IMPLEMENTATION.md.

ClearTTY's libjpeg-turbo3.2.0 local overlay adds an explicit per-instance
allocator constructor, copied callbacks for the private manager/pools and
terminal admission failure without smaller-pool retry. Existing public JPEG
structure layouts and export ordinals are unchanged; the new export is appended.
These are ClearTTY modifications, not an upstream API. The port retains upstream
archive/SHA512 and the standard vcpkg patches; details are recorded in
`ports/libjpeg-turbo/instance-allocator.md` and `instance-allocator.patch`.
The original LICENSE.md and README.ijg are included in the packaged copyright.
This software is based in part on the work of the Independent JPEG Group.

ClearTTY TRE local revision1 adds explicit instance-owned compile/match storage.
These local modifications retain the upstream algorithm and BSD-2-Clause notices.
See ports/tre/instance-allocator.md and instance-allocator.patch; the original
LICENSE and extension notes ship under share/cleartty/licenses/tre.

ClearTTY HarfBuzz11.3.3 local revision1 adds a required copied allocator for
opaque buffer objects and info/position storage. This is a local extension, not
a whole-library allocator API. See ports/harfbuzz/buffer-allocator.md and its
patch; original COPYING/src/ms-use/COPYING and local notes ship under
share/cleartty/licenses/harfbuzz. Other HarfBuzz allocation domains are unchanged.

ClearTTY HarfBuzz local revision2 additionally selects retained blob objects,
sub-tables and writable copies through required copied callbacks, with atomic
error state and unchanged upstream notices. See ports/harfbuzz/blob-allocator.md
and blob-allocator.patch. Its notes also ship in share/cleartty/licenses/harfbuzz;
face/font/plan/Unicode objects and other shaper scratch remain separate domains.

ClearTTY HarfBuzz local revision3 selects face objects/file closures, outer OT
accelerators and face-owned shape-plan cache nodes. It preserves lazy-loader
layout and concurrent publication; explicit cache refusal cannot execute an
uncached plan. Original notices remain unchanged. See ports/harfbuzz/face-allocator.md
and face-allocator.patch; local notes ship beside the original packaged copyright.
Font/plan objects, accelerator internal containers and other scratch remain separate.

ClearTTY HarfBuzz local revision4 selects explicit Font/legacy function objects,
native OT callback payloads, coordinate/callback arrays and Face-derived plan
objects/feature keys. Prefixes preserve exact release after Face mutation or late
plan destruction. Refused setters keep committed values and report terminal
failure; no partial selected sub-font or failed cached plan is published. See
ports/harfbuzz/font-plan-allocator.md and font-plan-allocator.patch; local notes
ship beside the original packaged copyright. Native OT caches, accelerator/plan
builder internals, shaper/Unicode/scratch and process-global storage remain separate.

ClearTTY HarfBuzz local revision5 selects native OT advance/origin/variation
caches and Face-owned outer glyf scratch. Checked exact prefixes preserve cache
owner lifetime through invalidation/concurrent losers; selected refusal cannot
produce successful non-variable metrics or an empty path. See
ports/harfbuzz/ot-cache-allocator.md and ot-cache-allocator.patch; its notes ship
with the original copyright. Scratch internals and other listed owners remain open.

ClearTTY HarfBuzz local revision6 selects eight Face-owned glyf point/delta/index
working arrays through an instance vector binding, with exact replacement/release.
It consumes tuple decode errors, records separate Face data state and propagates
failure before geometry/row publication. See ports/harfbuzz/glyf-storage-allocator.md
and glyf-storage-allocator.patch; notes ship with the original copyright. Other
scalar-cache users and remaining listed CPU domains stay open.

ClearTTY HarfBuzz local revision7 selects the OT shaper GDEF scalar cache and
Face-owned avar2 scalar/output working storage. Coordinate updates commit only
after successful normalization, with default-filled omitted design axes; shaping
reports recorded owner failure. See ports/harfbuzz/shaping-storage-allocator.md
and shaping-storage-allocator.patch; notes ship with original copyright. VARC,
subset and the remaining listed CPU ownership domains stay separate.

ClearTTY HarfBuzz local revision8 gives explicit buffers an immutable UCD callback
carrier in their original allocation domain, retained through reset and independent
Unicode references. Unicode heap objects use the existing exact prefix; static
inert instances keep their non-owning behavior. Existing UCD data/callbacks are
reused. See ports/harfbuzz/unicode-owner-allocator.md and its patch; the note ships
with original copyright. Other listed CPU ownership domains remain separate.

ClearTTY HarfBuzz local revision9 selects explicit set object, stable descriptor,
page/map and compaction storage for Font rasterization's glyph collections.
Exact original callbacks survive copy/growth/retirement; selected refusal is
terminal and propagates before Font publication. See
ports/harfbuzz/set-owner-allocator.md and its patch; the note ships with original
copyright. Other internal set/accelerator and listed CPU domains remain separate.

ClearTTY HarfBuzz local revision10 selects Face-owned GSUB/GPOS lookup slots,
lazy lookup accelerators and Ligature/PairPos1/PairPos2 caches. Exact-prefix
release covers published objects and concurrent losing candidates. Refusal
records terminal Face allocation failure instead of disabling a cache and
reporting success. See ports/harfbuzz/lookup-owner-allocator.md and its patch;
the tenth note ships with original copyright. Other listed domains stay separate.

ClearTTY HarfBuzz local revision11 selects OT plan map/builder vectors and local
feature-index map payloads through the original Face allocator. Persistent plan
maps copy descriptors, remaining valid after Face retirement; temporary storage
borrows only during construction. Checked growth and terminal failure prevent
partial successful plans. See ports/harfbuzz/plan-storage-allocator.md and its
patch; the eleventh note ships with original copyright. Other domains stay open.

ClearTTY HarfBuzz local revision12 routes Arabic/Hangul/Indic/Khmer/USE plan data
and USE's Arabic child through the stable plan-map allocator. Exact prefixes
remain releasable after Face retirement; refusal records terminal Face failure
before plan publication and frees partial nested data. See
ports/harfbuzz/script-plan-allocator.md and its patch; this twelfth note ships
with original copyright. Other listed CPU domains remain separate.

ClearTTY HarfBuzz local revision13 selects AAT chain maps/builders, morx/mort
chain slots/candidates/subtable sets and shared buffer-glyph scratch through
their original owners. Complete loser cleanup and error propagation prevent
partial success after refusal. See ports/harfbuzz/aat-owner-allocator.md and
its patch; the thirteenth note ships with original copyright. Other listed
AAT/CPU domains remain separate.

ClearTTY HarfBuzz local revision14 selects native Arabic synthesis plans,
serialized lookup copies and local serializer pool/link/vector/map metadata
through the stable OT plan-map allocator. Partial and concurrent losing objects
are released completely; refusal is propagated before publication or another
font-data strategy. See ports/harfbuzz/arabic-owner-allocator.md and its patch;
this fourteenth note ships with original copyright. Other CPU domains stay open.

ClearTTY HarfBuzz local revision15 selects kern/kerx subtable record arrays and
left/right glyph sets through their creating Face. Partial construction/refusal
is consumed before another admission or table application. Kern format3's range
is added directly to the same bound sets, removing its temporary heap domain.
See ports/harfbuzz/kern-owner-allocator.md and its patch; the fifteenth note ships
with original copyright. Other CPU domains and format conformance stay separate.

ClearTTY HarfBuzz local revision16 binds native CFF dictionary arrays and nested
operation lists to their creating Face, checking each operator's allocation
before further parsing or another format attempt. Partial/losing candidates
release through the original owner. See ports/harfbuzz/cff-dict-owner-allocator.md
and its patch; the sixteenth note ships with original copyright. CFF scalar
scratch and remaining CPU domains stay separate; independent glyph-name APIs
require their own consumer-scope audit.

ClearTTY HarfBuzz local revision17 selects the retained CFF2 blend scalar shell
and float storage through the creating Face. Original atomic leases recompute
for each coordinate set and free partial/losing candidates exactly. Refusal stops
before operand access or later allocation; initialized region counts and checked
operand products preserve valid empty blends. See ports/harfbuzz/cff-blend-owner-allocator.md
and its patch; the seventeenth note ships with original copyright. Other CPU
domains and independent subset API ownership remain separate.

ClearTTY HarfBuzz local revision18 selects the fixed native cmap lookup cache
through its creating Face, using the existing exact prefix and outer lazy/CAS
ownership. Table/cache refusal is consumed before later admission or scalar/
batch/variation lookup, preserving original errors rather than missing coverage.
See ports/harfbuzz/cmap-owner-allocator.md and its patch; the eighteenth note ships
with original copyright. Other CPU and independent subset domains stay separate.

ClearTTY HarfBuzz local revision19 binds the dynamic GDEF mark-set digest vector
to its creating Face. Coverage collection checks push failure before using its
element and records terminal failure, preserving original errors and complete
partial/losing-candidate cleanup. The inline glyph-property cache already belongs
to the outer owner. See ports/harfbuzz/gdef-owner-allocator.md and its patch; the
nineteenth note ships with original copyright. Other active CPU owners remain.

ClearTTY HarfBuzz local revision20 selects contextual lookup match-position
scratch through its exclusive Buffer owner, including recursive growth peaks.
Allocation refusal marks Buffer unsuccessful before later admissions; exact
cleanup preserves stack, partial and nested lifetimes. Existing matching and
substitution algorithms remain. See ports/harfbuzz/context-owner-allocator.md
and its patch; the twentieth note ships with original copyright. Other active
CPU owners remain separate.

ClearTTY HarfBuzz local revision21 admits canonical language-list storage through
an explicit process scope with original canonicalization/CAS and exact cleanup.
Selected refusal preserves its error and stops later admission. Close clears
the default cache and expires all handles before caller storage retires, without
an atexit callback borrowing that context. See ports/harfbuzz/language-owner-allocator.md
and its patch; the twenty-first note ships with original copyright. Other CPU
and opaque native/global storage remain separate.

ClearTTY HarfBuzz local revision22 checks the nullable reverse tag-conversion
result before suffix construction, avoiding a NULL dereference after allocation
refusal or an absent default language. It preserves the script output, first
error and existing non-null mappings, with no retry or replacement language.
See ports/harfbuzz/language-conversion-failure.md and its patch; the twenty-second
note ships with original copyright. No current GUI caller selects this reverse API.

The shared FreeType port revision3 rolls back the empty variation blend shell
when its initial mmvar allocation fails, preventing a destructor NULL dereference
while preserving the original error. The existing hash/BDF rollback patches and
original notices remain. The shared port retains the identical variation-allocation-rollback
patch and installs its note under share/freetype. ClearTTY packages that installed
note and the original copyright; no local FreeType overlay remains.
