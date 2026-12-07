# Building ClearTTY with Slate

## gCanvas desktop application

The default Slate preset selects the native **gCanvas** desktop build.
The named gCanvas presets build the same `cleartty` application. The application uses the
published gCanvas 0.0.9 Window and OpenGL Context to present snapshots
from ClearTTY's shared RenderScene. The same host uses Windows' system ConPTY
or the native PTY on Linux and macOS. The Windows ConPTY API is available from
[Windows 10 version 1809](https://learn.microsoft.com/en-us/windows/console/createpseudoconsole).
ClearTTY accepts a font file and child command on the command line, or reads
font and shell settings from `cleartty.ini` in the
working directory. Use `--config FILE` to select another file. It supports
terminal text, cell colors, committed text input, basic control keys and
window-driven PTY resize.

INI launches use ClearTTY's HarfBuzz row shaping and draw monochrome or color
font atlases in gCanvas. For positional launches, pass `--shaped` to select it.
The shaped path preserves intrinsic color for single-plane color glyphs,
including sbix and CBDT bitmaps. Glyphs that require layered paints report
an error. Positional launches without `--shaped` use gCanvas Font directly.
The terminal displays inline Kitty images when the PTY forwards them, including
clipping and background, behind-text and foreground placement. Visible images
share one atlas per frame. If their padded rectangles exceed the bounded
4096 × 4096 atlas, the renderer reports a capacity error.
Layered glyph paints, the complete keyboard and IME behavior, and
multi-window UI features still need parity.

The Windows desktop runtime includes `cleartty-icat.exe`. Inside a ClearTTY
session, the sender transports quiet Kitty image packets across system ConPTY
using OSC. See the [portable package guide](PORTABLE.md) for usage.

| Host | Desktop preset | Headless preset | SDK profile |
| --- | --- | --- | --- |
| Windows x64 | `gcanvas-mingw` | `release-mingw` | `windows-llvm-mingw-x64` |
| Linux x64 | `gcanvas-linux-x64` | `release-linux-x64` | `linux-clang-x64` |
| Linux ARM64 | `gcanvas-linux-arm64` | `release-linux-arm64` | `linux-clang-arm64` |
| macOS ARM64 | `gcanvas-macos-arm64` | `release-macos-arm64` | `macos-clang-arm64` |

Restore the split SDK with the matching profile and set `SALTS_BASE_ROOT`
and `CMETA_ROOT`. Use SaltsBase 0.1.8 and CMeta 0.1.7 from the split SDK
restore command. The desktop uses FreeType, libpng and zlib from the
checksummed gCanvas release archive, shared by ClearTTY's font and image code.
Slate stages those libraries once and uses the separate Salts SDKs for both
ClearTTY and gCanvas Shader Runtime.
ClearTTY's compressed font reader also uses bzip2 for `.bz2` input. Base64
encoding and decoding use Salts Core.

On Windows, with the dependency setup below:

```powershell
slate exec restore-dependencies-mingw
slate exec restore-gcanvas-sdk-windows-llvm-mingw-x64
slate build --preset gcanvas-mingw
& out/gcanvas-mingw/windows-x64/llvm-mingw-x64/bin/cleartty.exe
slate test --preset gcanvas-mingw --filter cleartty_gcanvas_color_test
```

In `[font]`, select a primary by `file` or installed `family`. Set `size_pt`
in points at 96 logical DPI. `weight`, `ligatures`, `axes`, and
`icon_height_scale` configure the face. Use `fallback_families` for an
ordered comma-separated list of installed faces. `bold_file`, `italic_file`,
and `bold_italic_file` select explicit style faces with matching `bold_weight`,
`italic_weight`, and `bold_italic_weight` settings. `[renderer] atlas_size`
sets the atlas edge for each face. Font settings apply at restart.
Font paths are relative to the INI that defines them.

`Salts::Unicode` validates committed UTF-8 input and supplies the terminal's
grapheme segmentation and emoji properties. Shaping uses the selected font
chain for glyph coverage.

Use `[app] command` to launch a shell. If `[app] default_profile` is set,
the named profile supplies the command and working directory. Its directory
is relative to the defining INI. Pass `--working-directory DIRECTORY` to
override the shell's initial directory for this window, including new tabs
and panes. On Windows the [File Explorer integration](PORTABLE.md#file-explorer-menu)
passes the selected folder through this option.

On Linux or macOS set the command
to `exec /bin/sh -i` for an interactive shell. POSIX INI commands are run
through `/bin/sh -c`. Positional invocations continue to pass an executable
and its arguments directly.
ClearTTY sets `TERM=xterm-256color` for the initial session, new tabs and
split panes, overriding the terminal type inherited from its launcher.

Set `[app] theme = "themes/dark.ini"` to apply a terminal color theme at
startup. The path is relative to the INI that defines it. Put overrides in
the main configuration's `[colors]` and `[palette]` sections. Each tab and
split starts with that composed foreground, background, cursor and ANSI
palette. Restart ClearTTY after editing the theme.

The tab bar switches between independent terminal sessions in one window.
New tabs use the same startup command or profile and working directory.
`[limits] tabs_max` sets the maximum number of open tabs (default 128).
Click a tab's `×` button to close it, or drag its label to another position
in the same window. Closing the last tab closes the window. Set
`[window] tab_bar_position = top` or `bottom` in the INI and restart
ClearTTY. The default is `top`.

| Action | Desktop shortcut |
| --- | --- |
| New tab | `Ctrl+Shift+T` |
| Close active tab | `Ctrl+Shift+W` |
| Next tab | `Ctrl+Tab` |
| Previous tab | `Ctrl+Shift+Tab` |
| Move active tab left / right | `Ctrl+Shift+Left` / `Ctrl+Shift+Right` |

Click a tab to select it or use `+` to open one. A plain `Tab` goes to the
active shell with the default shortcuts.

Drag over terminal text to select it. Copy with `Ctrl+Shift+C` and paste
with `Ctrl+Shift+V`. On macOS use `Cmd+C` and `Cmd+V`. Plain `Ctrl+C` and
`Ctrl+V` go to the focused application. Copy preserves hard line breaks
and joins soft wraps. With no selection, copy leaves the clipboard alone.
Paste sends UTF-8 text to the focused pane, converts line endings to terminal
Enter bytes and uses bracketed paste when enabled by the application.
Terminal input rejects a paste that exceeds the available queue capacity.
The `copy` and `paste` chords are configurable in `keybindings/gcanvas.ini`.

Right-click the tab bar and choose **Settings…** to open the graphical
settings page. On Windows the native title bar menu has the same entry.
Use **Appearance** for the color scheme and tab bar position, **Fonts** for
the monospace family, fallback family, size and ligatures, and **Startup**
for the default profile. The terminal
sample immediately previews color changes with the main INI's overrides.
The color list uses available themes from `themes` beside the INI or the
portable installation's `share/cleartty/themes` directory.

The Fonts page checks suggested installed families through the same resolver
used at startup. The fallback selector keeps the current list until you
choose a family or **None**. Choosing a primary family clears inherited font
file and style file paths with empty overrides and resets family-specific
variation axes. The loader still requires one effective primary font.

**Save** validates the changes and updates the root INI used at startup.
Reopen Settings to refresh it if another editor changed the file while the
page was open. **Cancel** discards the draft. Restart ClearTTY to apply
saved changes to terminal sessions.

Double-click a tab's label or press `Ctrl+Shift+F2` to rename it.
Press `Enter` to save or `Esc` to cancel. Saving an empty name restores the
default label. The window title also shows the selected tab's name.

To split a tab, press `Ctrl+B`, release it, then press the second key.
Each pane runs its own shell with the configured startup command and directory.
Click a pane to focus it. Closing or exiting the last pane closes that tab.
Drag the divider between panes to resize them. The pointer shows the resizing
direction over a divider. Both panes keep their sessions.
`[limits] panes_per_tab_max` sets the restart-time pane limit. If omitted,
the limit is 32. If the window becomes too small, only the focused pane is
shown until the full layout fits again.

| Action | Key after `Ctrl+B` |
| --- | --- |
| Split left/right | `%` (`Shift+5` on US keyboards) |
| Split top/bottom | `"` (`Shift+'` on US keyboards) |
| Focus the adjacent pane | Arrow keys |
| Cycle pane focus | `o` |
| Move the nearest divider | `Ctrl+Arrow` |
| Equalize the splits | `Space` |
| Zoom or restore the focused pane | `z` |
| Close the focused pane | `x` |
| Open, select next or select previous tab | `c`, `n` or `p` |
| Rename the active tab | `,` |
| Send a literal `Ctrl+B` to the shell | `Ctrl+B` |
| Cancel the prefix | `Esc` |

The repository's `cleartty.ini` selects `keybindings/gcanvas.ini` through
`[app] keybinds`. The path is relative to the INI that defines it. To switch
the prefix to `Ctrl+A`, edit both `prefix = Ctrl+A` and
`send_prefix = Prefix+Ctrl+A` in the `[keybindings]` section. For example,
`split_vertical = Prefix+V, Ctrl+Shift+D` assigns two keys to one action.

`Salts::IniParser` reads `.ini` shortcut files. Each file replaces the keyboard
table. Action names and chord names are case-sensitive. The prefix accepts one
`Ctrl+A` through `Ctrl+Z` chord. `none` consumes the listed chords. Invalid or
unavailable files are startup errors. Restart ClearTTY after editing. Omit
`[app] keybinds` to use the built-in defaults. Existing `.keys` presets still
work with the commands the gCanvas desktop supports.

`keybindings/gcanvas.ini` lists the tab and pane actions and their default
chords. For example, `previous_pane = Prefix+Shift+O` binds reverse pane cycling,
and `new_tab = Ctrl+Shift+T, Prefix+C` assigns two ways to open a tab.

On Linux x64, install `pkgconf`, the X11, xkbcommon and Fontconfig
development packages, and a desktop OpenGL driver. With vcpkg on
`VCPKG_ROOT`:

```bash
python .github/scripts/restore-split-sdk.py --sdk build/split-sdk --archives build/split-archives --profile linux-clang-x64
export SALTS_BASE_ROOT="$PWD/build/split-sdk/salts-base"
export CMETA_ROOT="$PWD/build/split-sdk/cmeta"
slate exec restore-gcanvas-sdk-linux-clang-x64
slate exec restore-dependencies-linux-x64
slate install --preset gcanvas-linux-x64 --components runtime --prefix build/desktop
LD_LIBRARY_PATH="$PWD/build/desktop/lib" build/desktop/bin/cleartty /usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf /bin/sh -i
```

For Linux ARM64 or macOS ARM64, substitute the platform and SDK profile in
the same commands. On macOS use an installed monospace font file, put
`pkgconf` on `PATH` and set `DYLD_LIBRARY_PATH` to the installed `lib` directory.

## Windows tools and core regressions

Use Slate 0.1.26, Ninja, `pkgconf`, Python 3 and Git for the Windows x64 LLVM-MinGW
profile. Copy the applicable keys from `.env.example` into `.env` or set
them in the process environment. Use LLVM-MinGW 20261020, the vcpkg
checkout supplied by the vcpkg-cache v0.1.9 setup action, and its
`qigao-x64-windows-llvm-mingw` triplet.

From the project root:

```powershell
python .github/scripts/restore-split-sdk.py --sdk build/split-sdk --archives build/split-archives --profile windows-llvm-mingw-x64
slate exec restore-gcanvas
slate exec restore-dependencies-mingw
slate doctor --preset release-mingw
slate build --preset release-mingw --tests
slate test --preset release-mingw --list
slate test --preset release-mingw --label native-ci
```

Slate builds gCanvas's native font discovery sources from the pinned
v0.0.9 tag using ClearTTY's FreeType and toolchain. The adapter transfers
the discovered font bytes to ClearTTY's existing font asset owner. If
gCanvas rejects a family as invalid data, ClearTTY applies its existing
exact native face check. This preserves SimSun discovery
on Windows installations where GDI reports a localized face name.
Allocator and dependency failures propagate directly.
[Release v0.0.9](https://github.com/qigao/gCanvas/releases/tag/v0.0.9)

Stage the runtime or create the portable ZIP:

```powershell
slate install --preset gcanvas-mingw --components runtime --prefix build/install/slate-windows
slate exec package-windows -- --preset gcanvas-mingw --build-dir build/slate-package
```

## Linux and macOS core regressions

Use Slate 0.1.26, Clang, Ninja, `pkgconf`, Python 3 and vcpkg. After restoring
the split SDK and vcpkg dependencies as shown above, build and run the headless
suite with the matching platform preset. On Linux x64:

```bash
slate build --preset release-linux-x64 --tests
slate test --preset release-linux-x64 --label portable-ci
```

The `portable-ci` label selects the core, renderer, workspace and native POSIX
PTY and TermIO regressions. Linux ARM64 and macOS ARM64 use the same label.

## Windows VT sanitizers

The pinned LLVM-MinGW toolchain supplies AddressSanitizer and libFuzzer. Put its
`bin` directory on `PATH` for the ASan regression suite:

```powershell
$env:PATH = "$env:LLVM_MINGW_ROOT/bin;$env:PATH"
slate test --preset release-mingw-asan --filter cleartty_vt_fuzz_test
slate test --preset vt-fuzz-mingw --label coverage
```

Set `LLVM_MINGW_ROOT` in the shell to the same directory used by Slate.
The coverage preset stores new corpus files and failure artifacts in its build
directory. It instruments the VT with Clang's sanitizer-coverage flags and
links the toolchain's libFuzzer runtime.

## Install the SDK

Use a headless preset and `--components runtime,dev` to install static
libraries, headers and Slate package metadata together with the runtime:

```powershell
slate install --preset release-mingw --components runtime,dev --prefix build/install/slate-sdk
```

Downstream Slate projects can import `share/slate/cleartty_platform/pkg.json`
on Windows or `share/slate/cleartty_platform_posix/pkg.json` on Linux and macOS
through `libraries`. Common targets such as `cleartty_vt` use the same name
on all hosts. ClearTTY uses Slate and Ninja for its own build. vcpkg invokes
the build tools required by individual dependency recipes.
