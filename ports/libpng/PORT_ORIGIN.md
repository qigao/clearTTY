# libpng overlay

Recipe copied from microsoft/vcpkg commit
04a9d8e5212d01ee1dd9478eadd9caade4f8b0d4, ports/libpng (version1.6.58).
Upstream port license is preserved as PORT_LICENSE.txt.

Local changes: pin unmodified pnggroup/libpng tag v1.6.59 and its SHA512;
remove the unrequested APNG patch/feature whose version-specific patch hash
would not apply. The tools feature and vcpkg CMake patch/wrappers are unchanged.
No libpng implementation patches beyond the copied upstream vcpkg CMake patch.

Source: https://github.com/pnggroup/libpng/tree/v1.6.59
SHA512: 2d753e764846a0a75a10f2a00c6f4ae23d2ae37237c69d59d5e619da3f143d59f4ea9ce29c1fb39435df1cef77877c83b042a2275934c353a6603061da2d2dd9

Upstream release/security notes: https://libpng.org/pub/png/libpng.html
Version1.6.59 fixes CVE-2026-46675. Retire this overlay when the project's
baseline resolves libpng>=1.6.59 with equivalent integration and tests.
