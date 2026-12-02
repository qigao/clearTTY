# ClearTTY CMake compatibility builds

Use Slate for the current ClearTTY release builds, test graph, and portable
packages. The instructions below describe the CMake SDK and instrumented
profiles. Restore the pinned gCanvas source before configuring a CMake build.
[Slate build instructions](../docs/BUILD.md)

## VT mutation regression

Both compiler profiles include the headless mutation/property test:

```powershell
ctest --preset win-llvm-mingw-release-user -R '^cleartty_vt_fuzz_test$'
# Or --preset win-msvc-release-user.
```

TinyTest runs ten authored seeds plus1000 deterministic mutations each. Inputs
cover UTF-8/graphemes, CSI/SGR, OSC/title/links, banks/history, reports, charsets
and Kitty chunks. The oracle compares contiguous/chunked processing, checks
state bounds and selected allocation retirement. Source seeds are never changed
by a campaign. This does not enable ASan, coverage-guided libFuzzer or establish
vttest/esctest/full-protocol conformance. LLVM-MinGW23.1.4's Windows GNU driver
rejects -fsanitize=fuzzer-no-link; it is not enabled or silently substituted.

ClearTTY has two independent x64 Release profiles. MSVC and llvm-mingw each
consume their own Salts SDK, vcpkg installation and build directory. Selecting a
compiler never substitutes another compiler or SDK after failure.

| Configure/build/test preset | Build directory | Salts root input |
| --- | --- | --- |
| `win-msvc-release-user` | `build/Msvc2022-Release` | `SALTS_MSVC_ROOT` |
| `win-llvm-mingw-release-user` | `build/LlvmMingw-Release` | `SALTS_LLVM_MINGW_ROOT` |

The MSVC installation supplied for this host is VS2022 Build Tools, compiler
19.44.35217.0. It is not VS18. llvm-mingw23.1.4 is the other tested compiler.
Both public profiles have matching `package-<profile>` and `install-<profile>`
build presets. Old `win-release-user` entry points are withdrawn.

## Inputs and SDKs

Provide `VCPKG_ROOT` and `VCPKG_CACHE_REPOSITORY_ROOT` from the selected shared
checkout/cache setup. Presets preserve the read-only shared NuGet feed and
writable local binary cache. Credentials stay in the parent environment.

Set `SALTS_MSVC_ROOT` and/or `SALTS_LLVM_MINGW_ROOT` to the matching installed
SDK. Set `LLVM_MINGW_ROOT` for the GNU profile. A missing root fails configuration;
there is no SDK search or compiler substitution. The pinned source SDK build,
its stored patch and its formal C/C++ test presets are documented in
[IMPLEMENTATION.md](../docs/IMPLEMENTATION.md#rebuilding-the-two-native-sdks).
Only SDK producers need re2c and `CLEARTTY_PORTS_ROOT`.

The existing `.env` is local machine configuration. Direct CMake does not load
it. Praktor loads it, so stale values there can override the parent environment.
Keep the compiler/SDK/vcpkg roots aligned with the graph being tested; do not
reset or modify shared cache checkouts as part of an ordinary build.

## Configure, build and test

For MSVC, initialize the explicitly selected native x64 `VsDevCmd.bat`
environment before invoking the presets. The C compiler is its exact
`VCToolsInstallDir/bin/Hostx64/x64/cl.exe`, with UTF-8 source/execution encoding.

```powershell
cmake --preset win-msvc-release-user
cmake --build --preset win-msvc-release-user --parallel 1
ctest --preset win-msvc-release-user -LE e2e -E "^cleartty_gl_renderer_test$" --output-on-failure
```

llvm-mingw uses the named compiler installation directly:

```powershell
cmake --preset win-llvm-mingw-release-user
cmake --build --preset win-llvm-mingw-release-user --parallel 1
ctest --preset win-llvm-mingw-release-user -LE e2e -E "^cleartty_gl_renderer_test$" --output-on-failure
```

The filters above cover the ordinary regression graph while the raw GL renderer
suite remains a separate hardware investigation. Run the relevant native
startup/workspace acceptance explicitly, for example:

```powershell
ctest --preset win-msvc-release-user -R "^cleartty_app_(startup|detach|profile|workspace)_test$" --output-on-failure
```

Use `cmake --fresh --preset <profile>` for explicit cache recovery after changing
a compiler or dependency ABI. Keep independent compiler trees. On this host,
serial CMake builds and `VCPKG_MAX_CONCURRENCY=1` avoid the observed compiler/
linker memory exhaustion. These are build settings, not product limits.
The local vcpkg-tool-meson1.9.0#1 overlay also forwards vcpkg's selected
concurrency to its direct Ninja install command, including HarfBuzz builds.

## Portable archives and installation

```powershell
cmake --build --preset package-win-msvc-release-user --parallel 1
ctest --preset win-msvc-release-user -R "^cleartty_package_test$" --output-on-failure
cmake --build --preset package-win-llvm-mingw-release-user --parallel 1
ctest --preset win-llvm-mingw-release-user -R "^cleartty_package_test$" --output-on-failure
```

Each package is under its own build directory's `packages/`, with a SHA256 file.
CPack stages the Runtime component privately. It does not install into the
configured application prefix or overwrite user configuration/session files.
The package fixture builds the matching profile, checks dependency closure and
starts the extracted application with an OS-only PATH. Compiler runtimes and
licenses come from the selected installation. Clean-machine and physical-device
acceptance remain separate release gates.

Application installation is explicit through `install-<profile>`. Its prefix is
`build/install/windows-msvc-release` or `build/install/windows-llvm-mingw-release`.
The old `windows-release` installation is preserved. No INI or default font is
supplied; see [PORTABLE.md](../docs/PORTABLE.md) for configuration and launch.

## Optional Praktor entry point

`build.yml` invokes the same presets. Its default is the MSVC profile. Windows
MSVC tasks enter the configured `VSDEVCMD_BAT`; GNU tasks use the direct pipeline
and require no Visual Studio initialization. The `.env` roots must be explicit.

```powershell
praktor validate -f build.yml
praktor run -f build.yml -i HOST=windows -i PRESET=win-msvc-release-user -i TASK=configure
praktor run -f build.yml -i HOST=windows -i PRESET=win-llvm-mingw-release-user -i TASK=configure
```

`TASK=build`, `TASK=test` and `TASK=install` select the existing stages. Local
`TARGET` and `TEST_REGEX` inputs retain their validation; installation requires
the complete graph. CI must build its complete configured graph and run formal
tests through CTest. Praktor is optional and is not a product runtime dependency.
