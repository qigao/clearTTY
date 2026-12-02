# Build ClearTTY with Slate

ClearTTY builds as C11 on Windows x64 with Slate 0.1.21, Ninja, Python 3.11+,
Git, and the compiler selected by the preset. Slate restores gCanvas 0.0.1 at
its release commit and builds its installed-font discovery module with the
same FreeType package as ClearTTY. [gCanvas 0.0.1](https://github.com/qigao/gCanvas/releases/tag/v0.0.1)

## Configure dependencies

Copy the settings you need from [.env.example](../.env.example) into your
local `.env` or set them in the process environment. Select the matching
Salts 2.3.0-rc.16 SDK root and vcpkg installation for each compiler. Process
environment values take precedence, including `VCPKG_ROOT`.

| Preset | Compiler | vcpkg triplet |
| --- | --- | --- |
| `release-msvc` | Visual Studio Build Tools through `VSDEVCMD_BAT` | `x64-windows` |
| `release-mingw` | LLVM-MinGW through `LLVM_MINGW_ROOT` | `x64-mingw-dynamic-release` |

Restore gCanvas once and run the dependency command for your compiler.
Use the selected Visual Studio developer environment for MSVC vcpkg restores.
The dependency commands use the existing ClearTTY overlays and cache checkout.
[Salts SDK bootstrap](IMPLEMENTATION.md#rebuilding-the-two-native-sdks)

```powershell
slate exec restore-gcanvas
slate exec restore-dependencies-msvc
# Or use the LLVM-MinGW package profile.
slate exec restore-dependencies-mingw
```

## Build and test

```powershell
slate doctor --preset release-msvc
slate build --preset release-msvc
slate run --preset release-msvc --target cleartty-config -- --help
slate test --preset release-msvc --list
slate test --preset release-msvc --label regression
slate test --preset release-msvc --filter font_discovery
```

Substitute `release-mingw` for the LLVM-MinGW profile. Use `--label e2e`
for native desktop and shell tests. The full OpenGL renderer test and the
desktop suites require a working Windows graphics session. Native tests
write their JUnit XML at the root of the Slate build directory. The shell
integration tests use PowerShell 7 from `PATH`.

## Install and package

```powershell
slate install --preset release-msvc --components runtime --prefix build/install/slate-msvc
slate exec package-msvc -- --build-dir out/release-msvc/windows-x64/msvc-x64
slate test --preset release-msvc --label package
```

The packaging command stages the runtime in a private directory and writes a
ZIP and SHA-256 checksum under the selected build directory's `packages/`.
The package test checks the executable imports and runs from an extracted
archive. See [portable configuration and launch](PORTABLE.md).

For LLVM-MinGW, use its preset and build directory.

```powershell
slate exec package-windows -- --preset release-mingw --build-dir out/release-mingw/windows-x64/llvm-mingw-x64
```

The CMake instructions cover the existing SDK export and instrumented
compatibility profiles. [CMake compatibility builds](../cmake/BUILD.md)
