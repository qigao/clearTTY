# ClearTTY portable Windows package

Extract the entire ZIP into a writable directory. Keep `bin/cleartty.exe`,
`OpenConsole.exe`, `conpty.dll` and every other DLL together. The archive includes
the compiler runtime and third-party notices under `share/cleartty/`; no Salts SDK
or vcpkg installation is required at runtime. Windows and graphics drivers remain
system dependencies.

ClearTTY uses the Apache License, Version 2.0. The package includes the project
`LICENSE`, `NOTICE` and `THIRD_PARTY_NOTICES.md` under `share/cleartty/`.
Third-party libraries, fonts and imported material retain their own license
terms; their accompanying notices remain part of the distribution.

Optional native PowerShell integration is in
`share/cleartty/shell-integration/powershell/cleartty.ps1`. Select it explicitly in
a profile command using your installed PowerShell7.2+/PSReadLine2.1+ and an
absolute script path; see CONFIGURATION.md. PowerShell is not bundled. Existing
startup choices, user profiles, history and execution policy are not changed.

Copy `share/cleartty/examples/cleartty.ini` and `cleartty.keys` into `bin/`.
Edit this explicit configuration before use: select your installed font, shell
profiles, working directories and resource limits. The example selects Consolas;
it supplies a complete dark palette and32 keyboard bindings. To select a font
file instead, replace its `family` assignment with `file="C:/fonts/your-font.ttf"`.
Keep exactly one primary font identity. Optional `fallback_families="SimSun"`
explicitly adds an installed Chinese family; the example uses `none`. Additional
faces fill whole-grapheme coverage gaps in order. There is no automatic system
font search or default primary face.

For configured hints, also copy `share/cleartty/examples/hints.ini` into `bin/`
and uncomment `include="hints.ini"` in the copied INI. Ctrl+Shift+L opens the
rule selector and keyboard-labelled targets. The supplied rules copy links or
file names from file/line/column output. External-editor rules require an
explicit installed `.exe` path; see CONFIGURATION.md and the commented example.

For a smaller custom configuration, all launch requirements are:

```ini
[app]
command="cmd.exe /d"
[font]
family="Consolas"
[limits]
windows_max=10
sessions_max=128
tabs_max=128
runtime_threads_max=267
panes_per_tab_max=16
gpu_storage_bytes_max=1073741824
```

These font, command and quota values are explicit examples to edit, not program
selections. RGB values must be quoted; save as UTF-8. The packaged full example
also provides cmd/PowerShell profiles, cursor settings and scrollback.

Validate your edited file before launching a terminal:

```powershell
.\bin\cleartty-config.exe --config .\bin\cleartty.ini --dpi 96 --text "A中文"
```

Select the target display DPI. This checks configuration, configured keybindings
and font construction and reports nominal coverage per Unicode grapheme. Exit0
means valid/covered, exit1 is an input/configuration/IO error, exit2 means some
text is not covered by the configured faces. For Chinese, explicitly configure
an installed CJK family as above. GPU/shaped-ink/shell startup are outside this
headless check. The tool writes no settings and opens no terminal or child shell.

The application also requires an explicit startup choice: `[app] command` or
`[app] default_profile` naming a configured profile. It does not select a shell
automatically. Set `[app] keybinds` to load a keybinding file relative to the INI
that defines that path. CLI `--command`, `--profile` and `--keybinds` are explicit
overrides. Startup-only fields cannot change through live reload.
See the [configuration reference](CONFIGURATION.md) for the current fields.

Double-click `bin/cleartty.exe`, or explicitly select another configuration:

```powershell
.\bin\cleartty.exe --config "C:\work\cleartty.ini"
```

The archive contains no active `bin/cleartty.ini`, bundled font or user
sessions. Example INIs are inert until you explicitly select or copy one. Invalid configuration, unavailable configured fonts and runtime
errors terminate the application. Valid text missing from the selected font
retains its grid positions and text without drawing substitute glyphs. Extracting a new archive into a new directory
keeps your existing configuration and session files under your control.

`Ctrl+Shift+S` saves all windows, tabs, launch settings and terminal text/history.
The first save opens the native file picker; later saves reuse the committed
path. `Ctrl+Shift+Alt+S` opens Save as. Restore explicitly with:

```powershell
.\bin\cleartty.exe --restore-session "C:\work\workspace.ctty"
```

Restore starts new shells and requires the saved font assets. The current save
format is 4; other versions reject without migration. The save provider requires local transactional NTFS; network shares, other filesystems and
EFS-encrypted files fail. No alternate writer or automatic restore is used.

Four management-key presets are in `share/cleartty/keybindings/`: Windows, Vi,
Emacs and Tmux. With the INI beside `bin/cleartty.exe`, select for example:

```ini
[app]
keybinds="../share/cleartty/keybindings/tmux.keys"
```

See [CONFIGURATION.md](CONFIGURATION.md) for prefix sequences, literal-prefix
transmission and the other presets.

The archive includes `bin/cleartty-icat.exe`, a PNG/JPEG Kitty image sender.
Run it inside ClearTTY (cmd example):

```bat
"C:\path\to\cleartty\bin\cleartty-icat.exe" "C:\Users\lockg\Pictures\111.png"
```

Use `--columns 40` or `--rows 20` to request a cell extent; each accepts1..4096.
One selected extent preserves aspect ratio; two fit and center the image inside
that cell rectangle while preserving aspect ratio.
Without either, the intrinsic image size is used and the viewport clips excess.
By default the tool reserves visible console space before drawing. `--no-reserve`
emits just the graphics stream, suitable for redirection. Successful exit means
the stream was written; protocol replies are suppressed, so it does not confirm
receiver support. Corrupt/unsupported images and file/write errors fail.
The tool requires no Kitty installation and does not add itself to PATH.

This archive is not an installer: it does not register file associations, edit
PATH, install fonts, or change terminal defaults. Clean-machine and physical
IME/GPU acceptance remain separate release gates in the project's TODO.
