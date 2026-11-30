# ClearTTY native Windows builds

The configure, build and test profiles below are committed in
`CMakePresets.json`. They provide public entry points for a fresh checkout with
the explicit inputs listed below; `CMakeUserPresets.json` is optional local configuration. The
existing `-user` names are the public entry points. Use CMake3.25 or newer and
Ninja. These are native Windows x64 profiles, not Linux/macOS or ARM64 builds.

Existing developer checkouts may already define these names in
`CMakeUserPresets.json`. CMake rejects duplicate names across the two files.
Remove or rename those local definitions before using the public profiles;
retain personal overrides under distinct names and keep machine inputs local.
No local user preset is modified automatically. Fresh clones need no migration.

```powershell
cmake --list-presets=all
```

## VT mutation regression

Both compiler profiles include the headless mutation/property test:

```powershell
ctest --preset win-llvm-mingw-release-user -R '^cleartty_vt_fuzz_test$'
# Or --preset win-msvc-release-user.
```

TinyTest runs the authored seed corpus plus1000 deterministic mutations each. Inputs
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
| `win-llvm-mingw-release-user` | `build/LlvmMingw-Release` | `SALTS_LLVM_MINGW_ROOT` |
| `win-msvc-release-user` | `build/Msvc2022-Release` | `SALTS_MSVC_ROOT` |
| `win-msvc-asan-user` | `build/Msvc2022-Asan` | `SALTS_MSVC_ROOT` |
| `win-msvc-fuzz-user` | `build/Msvc2022-Fuzz` | `SALTS_MSVC_ROOT` |

The recorded native qualification used VS2022 Build Tools/compiler
19.44.35217.0 and llvm-mingw23.1.4. Those are historical results, not compiler
versions selected or verified by the presets. Both Release profiles have matching
`package-<profile>` build presets; all four profiles have `install-<profile>`.
Each profile has a separate vcpkg installation and installation prefix. The
withdrawn `win-release-user` entry point is not present.

## Inputs and SDKs

Provide these inputs in the parent environment, using forward slashes in paths:

| Input | Required contents |
| --- | --- |
| `VCPKG_ROOT` | vcpkg checkout able to resolve the existing `vcpkg.json` baseline and versions |
| `VCPKG_CACHE_REPOSITORY_ROOT` | shared cache checkout containing `cmake/QigaoVcpkgToolchain.cmake` |
| `SALTS_LLVM_MINGW_ROOT` | installed x64 Windows GNU Salts SDK for the LLVM-MinGW profile |
| `LLVM_MINGW_ROOT` | LLVM-MinGW installation containing the `x86_64-w64-mingw32-*` tools and runtime DLLs |
| `SALTS_MSVC_ROOT` | installed x64 MSVC `/MD` Salts SDK for the MSVC profiles |
| `VSDEVCMD_BAT` | selected Visual Studio `VsDevCmd.bat` when using the MSVC Praktor wrapper |

Set the inputs for the selected compiler; configuring one profile does not
require the other compiler's SDK. Each profile maps its SDK input to `SALTS_ROOT`.
Direct MSVC CMake/CTest commands require the already initialized native x64
VsDevCmd environment. Praktor's MSVC wrapper initializes it explicitly.

Presets select the remaining product-specific `ports/` overlays.
FreeType 2.13.3#0 resolves from the pinned upstream Git registry, with
no local or shared FreeType overlay. It uses the same port tree as the
gCanvas SDK. Use the same explicit Git registry commit
`5ee006c0f6b08462a0b1fe6005939b4ec57100a5`, upstream libpng 1.6.59#0
and shared CMake helper versions. The manifest embeds the Git registry with
both `reference` and `baseline` pinned to that commit, independently of the
vcpkg-cache v0.1.9 scripts checkout. Windows LLVM-MinGW selects the canonical
`qigao-x64-windows-llvm-mingw` triplet from the published cache's
`triplets` directory, with its dynamic CRT/library linkage and
setup-llvm-mingw toolchain contract. MSVC local profiles use `x64-windows`.
Runtime lookup includes the selected SDK and dependency `bin` directories,
and LLVM-MinGW includes its compiler `bin` first.

The read-only shared NuGet feed is configured by
`cmake/vcpkg-cache.nuget.config`; its `GITHUB_TOKEN` value comes from the parent
environment. The local binary cache remains writable. No credentials or machine
installation paths belong in the committed presets.

A missing root fails configuration; there is no SDK search or compiler
substitution. The pinned source SDK build,
its stored patch and its formal C/C++ test presets are documented in
[IMPLEMENTATION.md](../docs/IMPLEMENTATION.md#rebuilding-the-two-native-sdks).
The historical Salts source is now hosted at
[qigao/cmeta](https://github.com/qigao/cmeta); the SDK protocol uses commit
`6cf093dc053db98bb21b1788eb2fc1ada4df195e`, not that repository's current HEAD.
For a new source checkout:

```powershell
git clone https://github.com/qigao/cmeta.git C:/src/cleartty-salts-source
$env:SALTS_SOURCE_REPOSITORY = 'C:/src/cleartty-salts-source'
git -C $env:SALTS_SOURCE_REPOSITORY fetch origin 6cf093dc053db98bb21b1788eb2fc1ada4df195e
git -C $env:SALTS_SOURCE_REPOSITORY cat-file -e 6cf093dc053db98bb21b1788eb2fc1ada4df195e
```

Use that source checkout with the stored alignment patch and SDK presets in the
linked protocol. Only SDK producers need re2c and `CLEARTTY_PORTS_ROOT`. Set the
latter to this checkout's `ports` directory; the SDK preset also locates the
adjacent tracked triplet directory through that path. The application and SDK
must select the same dependency ABI.

The existing `.env` is local machine configuration. Direct CMake does not load
it. Praktor loads it, so stale values there can override the parent environment.
Keep the compiler/SDK/vcpkg roots aligned with the graph being tested; do not
reset or modify shared cache checkouts as part of an ordinary build.

## Configure, build and test

LLVM-MinGW is the default for the optional Praktor entry point. Direct CMake
always selects a profile explicitly:

```powershell
cmake --preset win-llvm-mingw-release-user
cmake --build --preset win-llvm-mingw-release-user --parallel 1
ctest --preset win-llvm-mingw-release-user -LE e2e -E "^cleartty_gl_renderer_test$" --output-on-failure
```

For MSVC, initialize the explicitly selected native x64 `VsDevCmd.bat`
environment before invoking the presets. The C compiler is its exact
`VCToolsInstallDir/bin/Hostx64/x64/cl.exe`, with UTF-8 source/execution encoding.

```powershell
cmake --preset win-msvc-release-user
cmake --build --preset win-msvc-release-user --parallel 1
ctest --preset win-msvc-release-user -LE e2e -E "^cleartty_gl_renderer_test$" --output-on-failure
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

## Native GitHub Actions verification

`.github/workflows/native.yml` configures and builds the complete Windows x64
LLVM-MinGW product graph on `windows-2025`, including the application, tools and
ordinary test executables. Its `win-llvm-mingw-ci` preset disables packaging and
uses separate build and dependency directories. It then runs 27 existing formal
CTest suites covering configuration, VT/text state, selection, keyboard modes,
real ConPTY/TermIO and render-thread lifecycle. The exact selector is in that
test preset; CTest runs serially and fails if it selects no tests.

This gate covers the reviewed core and resize regressions. It does not run GPU,
desktop interaction, installed-font-dependent, installer or consumer tests.
GPU, desktop and font test executables remain in the complete build graph, which
checks their compilation and linking. Physical desktop/GPU qualification remains
a separate acceptance step.

The job builds its SDK from `qigao/cmeta` commit
`6cf093dc053db98bb21b1788eb2fc1ada4df195e` plus the tracked alignment patch,
using `win-llvm-mingw-sdk-ci`, then stages that producer output with
`cmake --install`. It does not substitute the published MSVC SDK or a current
CMeta release. The producer's library graph is complete; SDK tests, examples
and benchmarks remain disabled. Its dependency runtime directory is added to
the job's PATH for the subsequent product build and tests.

Tool setup uses the pinned `qigao/vcpkg-cache` v0.1.9 actions. The LLVM-MinGW
archive is the selected `20261020` UCRT x64 kit; no compiler-version probe is
added. re2c comes directly from that release's public
`Qigao.Re2c.Binary.4.6.7.nupkg`, verified against SHA256
`fe3c64ef3c25a28a9e5143bf2e85e3a7f25691f9bf47bec490f3e6be8e461305` before
extraction. Its Unicode 17 tables match the pinned SDK's generation contract.

The CI presets inherit the published vcpkg-cache v0.1.9 setup action's
files-only binary-cache provider. They select only the remaining
product-specific overlay root and clear environment overlay paths.
The manifest pins the original FreeType 2.13.3#0 recipe; no unpublished
#3 overlay or cache commit is used.
The shared action's published-ABI restore remains explicitly disabled
because the remaining product allocator overlays have distinct build identities.
The Windows triplet itself is now the same canonical SDK triplet. The normal CMake/vcpkg configure resolves and builds each
manifest. Actions restores the ABI files cache using the complete toolchain and
manifest identity, then saves under a unique run/attempt key, including after
later build failures. This preserves newly built product ABIs after restoring a
partial SDK cache. No NuGet executable, Mono, compiler smoke test or replacement
dependency graph is introduced.

The workflow preserves source/patch identities, configure/build output and
CTest results as `windows-x64-llvm-mingw-evidence`. A workflow definition is not
a passing native result: inspect the run for the revision under review before
claiming Windows verification.

## Instrumented VT profiles

`win-msvc-asan-user` builds the complete first-party graph with ASan,
RelWithDebInfo, `/MD`, and nonincremental linking. The GUI and packaging are
disabled. Its test preset selects the existing twelve VT/core CTests.
`win-msvc-fuzz-user` keeps those compiler settings in another isolated tree,
disables the ordinary tests, and enables only the existing coverage-guided VT
campaign. Both consume the selected Release SDK; SDK/vendor instrumentation is
not implied.

From the selected native x64 VsDevCmd environment:

```powershell
cmake --preset win-msvc-asan-user
cmake --build --preset win-msvc-asan-user --parallel 1
ctest --preset win-msvc-asan-user --verbose
cmake --preset win-msvc-fuzz-user
cmake --build --preset win-msvc-fuzz-user --parallel 1
ctest --preset win-msvc-fuzz-user --verbose
```

The fuzzer retains its writable corpus and artifacts under
`build/Msvc2022-Fuzz/tests/fuzz`; the tracked source corpus remains read-only.
Use the selected compiler's runtime environment. These profiles do not produce
portable terminal archives, and their install presets use isolated development
prefixes rather than either Release installation.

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

`build.yml` invokes the same presets. Its default is the LLVM-MinGW profile. Windows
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

`TASK=run` configures/builds the selected profile, then invokes `RUN_PROGRAM`
through the explicit `run-program` target and the existing argument-preserving
`RunLocal.cmake` action. The build-preset invocation preserves the selected
SDK/vendor runtime environment, including for a single-target build or an
instrumented profile. Program paths
are absolute or relative to this repository; `RUN_ARGS` is a JSON array of
strings. For example, validate an explicitly chosen configuration:

```powershell
praktor run -f build.yml -i TASK=run -i RUN_PROGRAM=build/LlvmMingw-Release/bin/cleartty-config.exe -i 'RUN_ARGS=["--config","examples/cleartty.ini"]'
```

The launch target is not part of the default build and does not perform an
installation. It rejects cross-compiling configurations; the native program's
nonzero exit status fails the action.
