# ClearTTY configuration

## Tab labels and editing

The bottom tab bar remains visible for a single tab. Labels show `1: Title`,
`2: Title`, and so on; the number follows the current window order after dragging
or closing tabs. It is a display position, not a persistent session identifier.

Double-click a tab's title to edit its Unicode name. Save keeps that custom name
through shell title changes; **Shell title** clears it and resumes the live title.
Click the `x` button at the right of a tab to close that tab, including its panes.
Closing a background tab keeps the current terminal selected. Closing the last
tab closes the window. Pressing then releasing outside the same button cancels.

Keyboard users can use the existing `rename_tab` / `close_tab` actions through the
command palette or their selected bindings (default/example: Ctrl+Shift+F2 and
Ctrl+Shift+W). Ctrl+Tab / Ctrl+Shift+Tab cycle tabs; drag the title area to reorder.
Drag a title outside its window and release to detach the whole tab into a new
window near the pointer. Drag it onto another ClearTTY window's bottom tab bar
to merge at the highlighted insertion position. This works between windows in
the same process, including windows created by detach; independently launched
processes cannot merge. A sole tab can also be dragged, and an emptied source
window closes. Sessions, child processes, split layout and custom names survive.
The destination keeps its font and window settings. Release over window content
or press Escape to cancel; losing capture also cancels. Window/thread quota
admission still applies when detaching.

The native control retains numbered text labels; the close target scales with
DPI. Drawing uses the platform's
[owner-drawn tab control](https://learn.microsoft.com/en-us/windows/win32/controls/tab-controls#owner-drawn-tabs).

## Explorer file drops

`[window] drop_quoting = none|cmd|powershell|posix|raw` is startup-only. Omitted or
`none` disables acceptance; the daily/example CMD configuration explicitly uses
`cmd`. Restart after changing it. The selected syntax applies to the window,
including all tabs/panes: select the matching mode before using another shell.
There is no shell detection, clipboard change, path translation, automatic
space before the batch, trailing newline or Enter. Place the cursor at an
argument boundary; dragging a file never executes it automatically.

`cmd` quotes each path using Windows argv rules, including trailing backslashes,
and refuses `%` or `!` because CMD can expand those even inside quotes. It is
intended for ordinary command arguments; built-ins and nested command strings
can have their own syntax. `powershell` uses literal single quotes, doubling
both ASCII and PowerShell's typographic single quotes. `posix` uses POSIX single
quote escaping but preserves Windows paths exactly; it does not convert them
to WSL/MSYS paths. `raw` explicitly pastes unquoted names for application input
fields; multiple names are separated by one space, so a space is not a list
delimiter with guaranteed application semantics in that mode.

Each batch allows128 absolute Unicode Windows paths, at most64KiB raw UTF-8 and
64KiB quoted text. NUL, C0/C1 controls, double quotes, malformed UTF-16/UTF-8,
relative names, unsupported native ANSI drops and over-limit batches reject
whole. Native per-path length is at most32767 UTF-16 units. Existing PTY input
capacity also includes bracketed-paste markers; insufficient capacity refuses
the complete batch without enqueueing a prefix. The active Session is captured
before native extraction/action hooks and rechecked after native callbacks.
Changing tabs/panes cancels the paste; it never targets a replacement Session.
IME, browse/modal operations and lifecycle transitions refuse the action.
Refusal appears in the window title and does not stop healthy terminal sessions.
An underlying queue wake failure can occur after commitment; it is reported as
failure without retry, and does not promise that committed bytes were withdrawn.

Native extraction follows [DragQueryFileW](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-dragqueryfilew).
PowerShell quote handling follows its [tokenizer](https://github.com/PowerShell/PowerShell/blob/master/src/System.Management.Automation/engine/parser/tokenizer.cs)
and [character definitions](https://github.com/PowerShell/PowerShell/blob/master/src/System.Management.Automation/engine/parser/CharTraits.cs).

The executable reads adjacent `cleartty.ini`, or the exact file selected with
`--config FILE`. There is no file search or alternate parser after failure.
Required values are an explicit font identity, application startup selection and
process window, Session, tab, runtime-thread, per-tab pane and GPU storage quotas. No quota is selected automatically.

Settings are grouped by font, surface, window, colors, cursor and launch profile, with a
complete editable example. The organization follows the documented configuration
categories in [Ghostty](https://ghostty.org/docs/config/reference) and
[Alacritty](https://alacritty.org/config-alacritty.html); ClearTTY uses the INI
syntax and explicit selection rules documented here.

Ctrl+Shift+L opens **Links and Hints**. The rule selector always offers the
existing HTTP(S) links picker. Explicit `[hint.ID]` rules add keyboard-labelled
targets with copy, HTTP(S) open, or external-command actions. The daily INI
includes [examples/hints.ini](../examples/hints.ini), enabling `copy_link` and
`copy_file`; it does not select an external editor automatically.

```ini
[hint.copy_file]
source = regex
pattern = '(([A-Za-z]:)?[^: "]+):([0-9]+):([0-9]+)'
action = copy
target = 1
alphabet = asdfghjkl
matches = 64
work = 1048576
text_bytes = 65536
storage_bytes = 1048576
```

Choose a rule, type its label and press Enter, or select a target with the
list's arrow keys and press Enter. Tab moves between rule, label, targets,
preview and buttons; Escape closes the picker and restores terminal focus.
Labels have a fixed width for the captured result count. Output never silently
reassigns a label to new text: execution revalidates the original target, and an
overwritten/expired target reports an error. Resize, active-Session/topology
change or window close retires the picker. Close it before reloading config.
Invalid prefixes and refused capture/action requests show a status and stop
the action while keeping the terminal alive. Selecting a rule again explicitly
requests a fresh snapshot.

At most16 hint IDs, each1..32 ASCII letters/digits/`_`/`-`, are admitted. Sections
and keys normalize to lowercase; repeated named sections merge in include order.
Required fields are `source` (`regex` or `hyperlink`), `action` (`copy`, `open` or
`command`), `target` (whole match0 or an existing group1..8), `alphabet` (2..26
unique lowercase ASCII letters) and `matches` (1..256 for regex,1..64 for links).
Hyperlink rules retain existing OSC8/plain HTTP(S) detection, deduplication,
1024-byte target and4096-cell token bounds; they have only group0 and reject
the regex-only pattern/work/text/storage fields.

Regex rules require a POSIX ERE `pattern` of at most256 Unicode scalars and8
groups, `work`1..8388608 stream operations, `text_bytes`0..1048576 aggregate
capture bytes including NULs, and `storage_bytes`1..67108864 selected allocation
bytes including snapshot metadata, capture payloads and whole-line versions.
Storage reserves metadata for the requested result limit even when fewer match.
Hard lines never join; soft-linked lines and whole combining/CJK/emoji owners
are preserved. Result/work/text/storage exhaustion fails without truncation.
Backreferences, approximate matching and contextual word extensions are rejected.
Each assigned value validates even when later overridden; themes accept colors
only, so hint sections belong to the main INI or its ordinary includes.

`open` accepts only the existing strict HTTP(S) policy. `command` additionally
requires an explicit absolute native `.exe` path and accepts contiguous
`arg1`..`arg6` templates. No command fields are accepted for copy/open. Templates
support `{0}`..`{8}`, `{cwd}` and literal braces `{{`/`}}`; every referenced group
must exist and participate. There is no empty-capture substitution. Arguments
expand to at most64KiB in total; the native command line is limited to32767
UTF16 units including NUL. They are individually quoted and passed directly to
the executable, with no implicit shell, PATH search, environment expansion or
file association. The external application owns its subsequent lifetime; it
receives no terminal PTY or inherited standard handles.
Startup, reload, workspace restore and `cleartty-config` admit every configured
Windows executable path and require an existing non-directory file. No rule is
silently disabled when admission fails. Native execution still reports file
replacement/removal or process-launch errors at the time of the action.

The command's cwd is the originating Session's admitted local OSC7 native drive
path. With no OSC7 report, its explicitly selected absolute startup directory
is used. A present remote/WSL/unsupported report fails the action; another
directory is never substituted. Relative captured file arguments resolve via
that cwd. The sample file/line/column regex accepts paths without whitespace;
select a different explicit pattern for another tool's output format. Its
groups are path1, optional drive2, line3, column4. For example, after selecting
your installed editor executable, `arg1=--goto` and `arg2={1}:{3}:{4}` pass one
file/line/column argument. The complete commented example is in `hints.ini`.

The repository's [cleartty.ini](../cleartty.ini) is the daily configuration for
this workstation. It explicitly selects four physical Consolas styles and
10/128/128/267 limits, selects the bundled dark theme, and offers cmd and
PowerShell profiles. Run it with the newly built executable:

```powershell
.\build\LlvmMingw-Release\bin\cleartty.exe --config .\cleartty.ini
# Or use .\build\Msvc2022-Release\bin\cleartty.exe with the same arguments.
```

Before opening a window, check the configuration and explicit font coverage:

```powershell
.\build\LlvmMingw-Release\bin\cleartty-config.exe --config .\cleartty.ini --dpi 96 --text "A中文"
```

Use the target display DPI (96 means100% scale). The console tool reads the same
INI/includes/themes/profiles, resource schema and configured key file, then
constructs the same explicit font chain as startup. It prints resolved source
paths, limits, font slots and each requested Unicode grapheme's selected slot.
There is no font search/substitution after an error. Missing coverage prints
`MISSING` and exits2; valid settings/coverage exit0; invalid input/settings/font
construction or IO exit1. `--help` lists usage. Text is bounded to4096 UTF-8 bytes,
256 graphemes and16 scalars per grapheme. Coverage is nominal whole-cluster font
selection, not a rendered-shaping/emoji-ligature guarantee. No terminal window,
PTY or shell is created; GPU/runtime resource admission is not exercised. Output
is Unicode on a console and UTF-8 when redirected. The tool makes no configuration
changes. Use the matching `Msvc2022-Release` executable for that toolchain.

For another installation, copy [examples/cleartty.ini](../examples/cleartty.ini)
and [examples/cleartty.keys](../examples/cleartty.keys) beside its executable and
edit the font and profiles. The example explicitly selects Consolas; it is not
an automatic program font. Runtime ZIPs contain these files under
`share/cleartty/examples/`; they never overwrite an adjacent user INI. The example
contains its color palette, so it does not require an additional theme file.

The daily keyboard table has31 explicit bindings. Common actions:

| Shortcut | Action |
| --- | --- |
| Ctrl+Shift+P | Command palette |
| Ctrl+Shift+T / Ctrl+Shift+N | New tab / profile picker |
| Ctrl+Shift+W | Close tab |
| Ctrl+Tab / Ctrl+Shift+Tab | Next / previous tab |
| Ctrl+Shift+F2 | Rename tab |
| Ctrl+Shift+D / Ctrl+Shift+E | Vertical / horizontal split |
| Alt+PageDown / Alt+PageUp | Next / previous pane |
| Ctrl+Shift+Z | Toggle pane zoom |
| Ctrl+Shift+F / Ctrl+Shift+L | Search / links |
| Ctrl+Shift+S / Ctrl+Shift+Alt+S | Save workspace / save as |
| Ctrl+Shift+R | Reload live settings |

A selected keyboard file replaces the built-in table. Unbound keys reach the
terminal; `none` explicitly consumes a disabled binding. Omit `app.keybinds`
only when intentionally choosing the built-in table. A missing or invalid
selected file is an error.

The gCanvas desktop reads shortcuts at startup. Its Salts INI format and
available commands are described in the [gCanvas build guide](BUILD.md).

Four complete terminal-management presets are in [keybindings/](../keybindings/):
`windows.keys`, `vi.keys`, `emacs.keys`, `tmux.keys`. They control tabs, panes,
clipboard and workspace commands; launch profiles, saved layouts and editor
text-navigation modes remain separate.
Select one preset in an INI at the repository root:

```ini
[app]
keybinds = "keybindings/tmux.keys"
```

For an INI beside the packaged executable in `bin/`, use
`keybinds="../share/cleartty/keybindings/tmux.keys"`. Paths are relative to the
INI defining the value. Edit and press Ctrl+Shift+R to reload; an explicit
`--keybinds FILE` overrides INI selection. Each file replaces the complete table.

| Preset | Prefix | Split left/right; top/bottom | Focus panes | New tab |
| --- | --- | --- | --- | --- |
| Windows | None | Ctrl+Shift+D; Ctrl+Shift+E | Alt+arrows | Ctrl+Shift+T |
| Vi | Ctrl+W | prefix, v; prefix, s | prefix, h/j/k/l or arrows | prefix, t |
| Emacs | Ctrl+X | prefix, 3; prefix, 2 | prefix, o cycles; prefix, arrows moves spatially | prefix, t |
| Tmux | Ctrl+B | prefix, %; prefix, double quote | prefix, arrows | prefix, c |

Press/release the prefix chord, then press the second chord. All presets keep
Ctrl+Shift+C/V for copy/paste, Ctrl+Shift+P for the command palette,
Ctrl+Shift+N for launch profiles, Ctrl+Tab/Shift+Ctrl+Tab for tab cycling,
Ctrl+Shift+F for search, Ctrl+Shift+R for reload and Ctrl+Shift+S for workspace
save. Plain Ctrl+C reaches the child. To send Ctrl+W/X/B to Vim, Emacs or Tmux
inside the terminal, press the prefix chord twice: one literal control byte is
sent. Escape or an unbound second chord consumes and cancels the sequence.
No timeout, replay or nested prefix. Modifier transitions and holding the prefix
do not advance the sequence. A consumed secondary key's repeats are also
consumed until key-up. Focus loss, IME start, active session changes and
successful key-file reload cancel pending state; it is not saved in workspaces.

These are adaptations: Emacs prefix,1 toggles zoom and retains other panes.
Tmux prefix,Space equalizes ratios; prefix,d moves a tab to a native window,
not a detachable Tmux server session. Vi prefix,t/n/p/r manage ClearTTY tabs.
Spatial navigation does not wrap; edges leave focus unchanged, also while
zoomed. Resize, zoom and equalize retain their existing availability rules.

Vi history browsing is a separate mode, available in every shipped preset and
the default/example key table with `Ctrl+Shift+Space=toggle_vi`. It is also in
the command palette as **Toggle Vi history browsing**. A custom key file remains
the complete selected table; add that exact binding to expose the same shortcut.
The browse cursor is independent of the application's cursor. Output continues;
overwritten/evicted selections cancel while mode remains active. `q`, an Escape
with no ongoing visual selection, or the toggle exits; Escape first clears an
ongoing visual selection. Management bindings keep priority while browsing.

| Keys in browse mode | Operation |
| --- | --- |
| `h/j/k/l`, arrows | Move by whole characters/rows; horizontal movement joins soft wraps |
| `0`, `$`, `^` | Start, end, first nonblank of a soft-linked logical line |
| `w/b/e`, `W/B/E` | Next/start/end word, or nonspace group |
| `gg`, `G`, `H/M/L` | Oldest/newest row, or top/middle/bottom of viewport |
| PageUp/PageDown, Ctrl+B/F | Full-page movement |
| Ctrl+U/D | Half-page movement |
| `v`, `V`, Ctrl+V, `iw` | Character, logical-line, block, or word selection; repeating the same visual unit clears it |
| `y` | Copy selection (current logical line when no visual range), then clear visual range |
| `/`, `?` | Open existing Find forward/backward; its Regex checkbox remains available |
| `n`, `N` | Repeat the retained query in the last/opposite direction, even after Find closes |

Decimal counts1..65535 apply to relative movement and search repeats; `0` starts
a line unless already part of a count. Absolute jumps/visual/copy ignore counts.
Overflow rejects the whole next command; unknown text/prefixes are consumed and
never replayed into the shell. Letters/punctuation use Windows' translated
characters and the current keyboard layout. Key repeats/releases, WM_CHAR,
IME/composition/results, paste and raw text actions are isolated from shell input
while browsing. Mode and Session changes cancel transient prefixes/composition
and queued old-context characters. Native composition-cancellation errors are
reported without entering mode. Physical AltGr/dead-key/modern-IME qualification
is tracked separately; no physical-layout acceptance is inferred from posted
native-message tests. Copy still uses the existing system-clipboard permission
and error boundary.

Custom syntax uses one Ctrl+A through Ctrl+Z prefix, up to64 bindings/16KiB:

```text
Ctrl+B=prefix
Prefix+C=new_tab
Prefix+Ctrl+B=send_prefix
Prefix+Left=focus_pane_left
Prefix+Shift+5=split_vertical
Prefix+Shift+Quote=split_horizontal
```

`Prefix` is a table namespace, not an OS/PTY modifier. Secondary bindings
require exactly one prefix declaration and vice versa. `send_prefix` is
secondary-only; malformed or duplicate bindings are errors. Escape and modifier
keys cannot be assigned as secondary commands. Punctuation key
names: `Quote`, `Comma`, `Period`, `Minus`, `Equals`, `Semicolon`, `Slash`,
`Backslash`, `LeftBracket`, `RightBracket`, `Backtick`; `Space` is also supported.
They name Win32 virtual keys. Tmux `%`/double-quote mappings assume a US keyboard;
edit those entries for other OS layouts.

Conventional prefixes/window commands are based on the
[Vim window manual](https://vimhelp.org/windows.txt.html),
[Emacs split-window manual](https://www.gnu.org/software/emacs/manual/html_node/emacs/Split-Window.html),
and [Tmux guide](https://github.com/tmux/tmux/wiki/Getting-Started).

A minimal explicit configuration is:

```ini
[font]
family = "Consolas"
bold_file = "C:/Windows/Fonts/consolab.ttf"
italic_file = "C:/Windows/Fonts/consolai.ttf"
bold_italic_file = "C:/Windows/Fonts/consolaz.ttf"
size_pt = 12

[app]
command = "cmd.exe /d"

[surface]
cols = 120
rows = 30
scrollback_lines = 1000

[limits]
windows_max = 10
sessions_max = 128
tabs_max = 128
runtime_threads_max = 267
panes_per_tab_max = 16
gpu_storage_bytes_max = 1073741824
```

Optional fields use their documented schema values. Font identity, startup
selection and process quotas are required for application launch. There is no
font substitution, invalid-value recovery or automatically inferred quota.
The example thread limit267 is `1 + 10 + 128*2` (GUI, windows, native Session
workers); it remains an independent explicit value, not a runtime calculation.

Window quota includes the initial window, detached destinations and pending
restore windows. Creation reserves before native resources; restore reserves the
whole window plan. Old and candidate windows both count during transfer. Full or
unrepresentable quota and allocation failure are errors; no eviction, expansion
or fallback occurs. The registry allocates O(windows_max) metadata at startup.
Live quota changes reject before resource updates. Restored windows must carry
the same explicit process quota in their archived configuration sources.

`panes_per_tab_max` is the required per-tab pane limit,1..32. The daily and
packaged example configurations explicitly choose16. It is independent of the
application-wide Session limit128: nine panes in one tab are permitted when
geometry and both quotas allow them. The32 bound belongs to the pane-mask
representation. Each pane needs at least one cell plus separating dividers.
Full admission rejects before launching a child; closing a pane releases its
slot. All restored windows must agree on this startup-only setting, and every
saved tab is checked before native resources are prepared. Live changes reject.

Large pane render snapshots allocate metadata for the actual pane count.
The workspace format is3; old version2 files reject and are not rewritten.

`sessions_max` counts all live, closing and reserved terminal/PTY Sessions across
all windows. Every tab starts with one Session and each split adds one. Reserve
before native creation; release only after synchronous backend close joins its
workers. A child process exiting does not itself release its Session. Detach
moves the original owner without another Session charge. Restore reserves every
saved pane before preparing fonts/surfaces or launching any child, and every
archived window must specify the same process Session limit. Full admission
returns CAPACITY_EXCEEDED without launching a child. Live quota changes reject.

`tabs_max` counts all live, closing and reserved tabs across all windows. Every
tab has its own unit independently of its Sessions. Whole-tab detach transfers
the original unit; detaching one pane from a multi-pane tab needs one additional
tab unit and keeps the existing Session unit. Restore reserves the complete tab
and Session plan before native preparation. Closing releases a tab unit only
after its Sessions are closed. Every archived window must carry the same process
tab limit. Full admission rejects before creating a child or evicting a tab.

Tab binding storage uses CSTL Vec and allocates actual requested extents; it does
not preallocate the configured tab limit in each window. Pending replacement
storage coexists with committed storage until publication. The limit is a
positive uint64 count; each actual per-window extent must also fit checked byte
arithmetic, Win32 int indices and the monotonic uint32 ID domain. No clamping.

`runtime_threads_max` counts the first-party GUI owner, one render worker per
window and the backend's declared workers per Session (native reader/parser and
queued writer: two). Pending plans and closing workers remain charged until
their owners join/close. Startup/restore reserve their complete thread plan before
fonts/surfaces/children; all archived windows must agree on the limit. A normal
single-window/Session launch needs four units. Whole-tab detach transfers the
Session credits; if its source becomes empty, it joins that render worker first
and transfers its credit. Retaining the source worker needs one additional unit.
Child-process, OS/driver and vendor-private threads are outside this domain.
The daily limit267 is `1 + 10 + 128*2`; the quota remains an explicit independent value,
never inferred from the other limits. A smaller selected limit can reject an
otherwise permitted Session/window plan. Live changes reject; no eviction/retry.

`gpu_storage_bytes_max` is a required process-wide logical GPU storage limit.
The daily/example selection is1073741824 bytes (1GiB); there is no implicit value.
All restored windows must agree. Every text/background/paint buffer, each R8/RGBA
font atlas, frame target and Kitty image cache texture charges its byte extent
before allocation. Replacement needs old+new capacity, even at equal size. A full
budget reports CAPACITY_EXCEEDED and stops the affected renderer; no shrinking,
eviction, alternate allocation or retry. CPU-only candidates charge on upload.
Failed GL requests retain their reservation until renderer teardown. Other windows
share the remaining capacity; bytes are released when named storage retires.
This bounds logical storage, not physical VRAM: driver padding/caches, deferred
execution, native window/default-framebuffer storage, shaders/programs and context
metadata are outside the accounting unit.
The process owns the budget until every render worker has stopped.

Window, Session, tab, runtime-thread, per-tab pane and GPU storage quota keys are active. CPU byte quota
keys remain unsupported. Former eight-Session/eight-tab per-window runtime caps are
removed; per-tab pane admission uses the selected1..32 quota. Workspace snapshots, capture inventories
and restore plans now allocate actual window/tab counts too. There is no separate
eight-window/eight-tab/eight-Session archive cap. Native restore reserves all
configured window/tab/Session/thread units before preparing resources.

Workspace files retain their256MiB byte bound, with a separate256MiB graph-metadata
allocation bound covering root, Vec owners/backing/alignment and growth overlap.
These bounds do not describe process RSS; strings/config-source storage retains
its existing input bounds. Capture accounts for configuration, paths, launch
settings, topology and transcript bytes as it copies them. Arithmetic, byte or
configured resource exhaustion returns CAPACITY_EXCEEDED without truncation,
eviction or a smaller-allocation retry. Version2's sequential uint32-count wire
layout is unchanged; count admission is no longer tied to fixed arrays.
Older configuration/archive sources without
the required window quota are rejected by application admission; no user file is
rewritten or migrated. Sources without the required Session/tab quotas also reject
at application admission. Partial literal/headless configuration may omit application
launch limits; absence is never a usable application quota.

Themes reuse the configuration syntax and color schema. Select one exact file:

```ini
[app]
theme="C:/projects/cpp/cleartty/themes/dark.ini"
```

The Runtime package includes `share/cleartty/themes/dark.ini`; an INI adjacent
to the installed executable can select `theme=../share/cleartty/themes/dark.ini`.
The catalogue contains `dark.ini`, `solarized-dark.ini`, `solarized-light.ini`,
`onedark.ini`, `nord.ini`, `dracula.ini` and `gruvbox-dark.ini`. Select the exact
filename, for example `theme="themes/onedark.ini"` in the repository root INI.
Each file defines the complete foreground/background, selection/cursor colors
and16 ANSI colors. Reload after selecting a different effective palette.
Paths resolve relative to the file defining `app.theme`. No theme is selected
automatically and no name/directory search occurs. Theme files accept `[colors]`
and `[palette]`, including their ordered `include` files, with the same strict
`#RRGGBB` validation. Font, application, cursor timing and profile settings belong
to the main configuration; they reject in a theme. Main/include assignments always
override theme values regardless of where `theme` appears. Invalid theme inputs
fail even when a main value would override them. Root/includes/theme share the
existing file/depth/byte budgets. Saving, cloning and restoring retain immutable
theme inputs and do not depend on the current theme file contents.

To follow the system's application light/dark preference, replace `theme` with an
explicit pair:

```ini
[app]
theme_light = "themes/solarized-light.ini"
theme_dark = "themes/solarized-dark.ini"
```

Both keys are required together and reject combination with `theme`. Each path
resolves against its own defining INI. Both alternatives and their includes must
exist and validate, even when inactive; both consume the shared source limits.
Main/include color overrides apply to both. There is no implicit theme search.

On Windows, startup and configuration reload select the user's application color
preference. A system settings notification schedules a fresh preference query on
the GUI timer; minimized windows, composition and open configuration dialogs defer
application. An unchanged preference does no resource work. A changed preference
updates visible and hidden Sessions through the same live-theme transaction,
using the committed snapshots and retained font assets rather than reading disk. Thus OS appearance changes
do not apply unrelated unsaved/unreloaded configuration changes. Missing/malformed
OS preference is an error when this pair is requested; fixed themes don't query it.

Archive restore selects today's OS preference from the archived pair; detached
Sessions keep their transferred color baseline and then reconcile the OS preference.
Neither operation replaces archived theme texts with current disk contents.

Press Ctrl+Shift+R to reload the selected configuration, includes and theme.
The daily/example INI also enables automatic configuration monitoring:

```ini
[app]
watch_config = true
watch_debounce_ms = 200
watch_directories_max = 128
```

`watch_config` defaults false. Manual reload can enable/disable it; when disabled,
edits are not applied until a manual reload. The native Windows watcher subscribes
to local parent/ancestor directories, then checks only the selected INI/include/
theme and key sources after a directory signal. Unrelated files and identical-byte
edits do not reload. An atomic replacement counts as a change even with identical
bytes. Remote/device/alternate-stream paths reject an enabled watch. Directory
count includes deduplicated ancestors: `watch_directories_max` is1..4096, default
128; reaching it is an error, not reduced monitoring or a file-polling substitute.

The existing100ms GUI timer observes notifications. `watch_debounce_ms` is0..5000,
default200, measured from the first change without extension by repeated writes.
Minimized windows, open profile/hint dialogs and composition defer delivery while
notifications continue coalescing. Once eligible, one reload uses the same complete
transaction as Ctrl+Shift+R. Missing/invalid files, resource and watcher errors
propagate normally; no bad-file retry, silent ignore or automatic watcher restart.
No additional thread is created. New dependency handles prepare before commit;
removed files stop being watched. Failed candidates leave the previous dependency
owner until shutdown/error handling retires it.

Workspace restoration and detached windows retain their immutable configuration
and keys; monitoring starts from current disk contents at activation, without
applying those contents to the archived settings. A subsequent dependency change
loads a fresh configuration normally. An enabled watch requires its local files/
directories to exist at activation. Initial live loads preserve notifications
around activation and parse keys from the armed snapshot.

Foreground/background, all sixteen configured palette slots, selection and
cursor colors update every retained Session in this window, including hidden
tabs and zoomed-out panes. New Sessions use the same committed configuration.
The render worker prepares resources before changing color baselines and
publishes the visible panes and window margins together. Invalid configuration
or refused candidate preparation does not replace existing colors; the error
propagates through the normal reload error contract. Other startup-only settings
still require restart. Background images and transparency are separate features.

Terminal applications can independently set/query the Session's active palette
with OSC4 (`index;spec` pairs, indices0..255), and reset selected entries with
OSC104 (`index` list, or no list for all). OSC10/11/12 set/query default text
foreground/background/cursor;110/111/112 restore their configured values. Query
uses `?`; successive OSC10 parameters address10,11,12. Both BEL and ST terminate
commands; replies use the same terminator and `rgb:rrrr/gggg/bbbb` components.
Numeric forms are `#RGB`, `#RRGGBB`, `#RRRGGGBBB`, `#RRRRGGGGBBBB`, or
`rgb:r/g/b` with1..4 hexadecimal digits per component. X11 `#` components occupy
the high bits; `rgb:` components scale to full range. Render storage has8-bit
channels. Color-space prefixes are ASCII case-insensitive; outer ASCII spaces
are ignored.

Named colors use the bundled X.Org rgb1.1.1 catalog (782 entries), with
case-insensitive matching and exact internal spaces. `LightSkyBlue` and
`light sky blue` are catalog aliases. X11 `green` is00ff00 and `gray` isbebebe;
`web green` and `web gray` select008000 and808080. Unknown names do not cause a
system database lookup or substitution. The INI/theme syntax remains `#RRGGBB`.

`rgbi:r/g/b` specifies linear intensities in[0,1], converted to sRGB and rounded
to8-bit channels (`rgbi:0.5/0/0` becomesbc0000). Components accept a sign,
decimal point and decimal exponent, up to128 bytes and a final decimal scale
in[-300,300]. Excess length/scale returns a capacity
error; invalid syntax or values outside[0,1] reject the whole command. No extra
digits are silently discarded and no out-of-range value is clamped.

These overrides belong to the originating Session. Indexed/default text,
including retained history, reflects changes; direct RGB text keeps its color.
Both screen banks share the palette. Saved cursor rendition and resize retain
color origins; DECSTR preserves overrides, RIS restores configuration. Each pane
keeps its own cell colors; focused-pane background/cursor overrides also control
window margins/cursor. Live config reload updates the baseline while preserving
explicit OSC overrides, including assignments equal to the previous theme.
OSC104/110/111/112 then reset to the newly committed baseline. Indexed/default
history recolors, direct RGB remains exact, and successful presentation changes
release synchronized output. Commands admit at most256 operations; malformed commands do not partly
change colors or reply, and capacity/reply-sink failures propagate.
See [xterm OSC color operations](https://invisible-island.net/xterm/ctlseqs/ctlseqs.html)
and [Xlib numeric color syntax](https://www.x.org/releases/X11R7.6/doc/libX11/specs/libX11/libX11.html).

Application settings:

| Setting | Meaning | Update |
| --- | --- | --- |
| `limits.windows_max` | Required positive decimal uint64; process-wide live/reserved windows | Restart |
| `limits.sessions_max` | Required positive decimal uint64; process-wide live/closing/reserved PTY Sessions | Restart |
| `limits.tabs_max` | Required positive decimal uint64; process-wide live/closing/reserved tabs | Restart |
| `limits.runtime_threads_max` | Required positive decimal uint64; first-party GUI/render/backend workers, including pending and closing units | Restart |
| `limits.panes_per_tab_max` | Required1..32; occupied panes per tab, independent of global Session quota | Restart |
| `limits.gpu_storage_bytes_max` | Required positive decimal uint64; process-wide logical GPU texture/buffer bytes, including replacement overlap | Restart |
| `app.command` | Base command, up to4096 UTF-8 bytes | Restart |
| `app.default_profile` | Explicit profile selection,1..32 ASCII ID bytes | Restart |
| `app.keybinds` | Key file, up to4096 UTF-8 bytes; relative to its defining INI | Live reload |
| `app.watch_config` | Explicit automatic local-file notifications; default false | Live reload |
| `app.watch_debounce_ms` | Nonextending debounce0..5000ms; default200 | Live reload |
| `app.watch_directories_max` | Unique parent/ancestor notification handles1..4096; default128 | Live resource replacement |
| `app.theme` | Optional explicit color-theme file, up to4096 UTF-8 bytes; relative to its defining INI | Effective fields keep their update policies |
| `app.theme_light`, `app.theme_dark` | Optional explicit pair of color-theme files, each up to4096 UTF-8 bytes; mutually exclusive with `app.theme`, relative to their respective defining INIs | Live; both alternatives validate; system preference selects the active recipe |

A configured `default_profile` selects its profile instead of the base command.
An unknown profile is an error even when `command` is also provided. This allows
an included base configuration to provide a command and another file to select
a named profile explicitly. CLI `--command` or `--profile` selects the launch
source explicitly; these two CLI options cannot be combined. `--keybinds` pins
the explicit key-file source across reload, detach, save and restore.

```ini
[app]
default_profile=work

[profile.work]
command="C:/tools/shell.exe --interactive"
directory="C:/work"
title="Work"
```

Profiles require command, directory and title. A running tab retains its own
launch snapshot; editing the catalogue does not mutate that tab's launch values.

A shell can report its current directory with OSC7, for example
`ESC ] 7 ; file:///C:/work%20tree ST`. URI paths must encode spaces and Unicode;
backslashes are not URI separators. Empty OSC7 clears the report. The terminal
does not guess the shell or install a prompt hook automatically.

Programs that explicitly emit OSC133 `A` (prompt), `B` (input), `C` (output),
`D[;exit-status]` (command ended) can use these command-palette actions:
`previous_prompt`, `next_prompt`, `select_previous_output`, `select_next_output`.
The terminal does not infer a missing C from a title or input text. Prompt jumps
move between marked viewport rows without wrapping; output actions select the
rendered C-to-D/next-prompt range and continue outside the existing selection.
Copy with the usual copy command; soft wraps join, hard lines retain CRLF.
No match leaves the current viewport/selection unchanged. Retained history
eviction and clear operations retire the corresponding markers. Workspace
transcripts restore text, not these live protocol annotations.

Add explicit bindings to your selected complete `.keys` file if desired:

```text
Ctrl+Alt+PageUp=previous_prompt
Ctrl+Alt+PageDown=next_prompt
Ctrl+Alt+Shift+PageUp=select_previous_output
Ctrl+Alt+Shift+PageDown=select_next_output
```

The existing daily bindings and presets are not changed automatically. Shells
must supply the markers.

PowerShell7.2+ integration is provided by
`share/cleartty/shell-integration/powershell/cleartty.ps1` in the runtime archive.
Select it explicitly through an ordinary profile command. For this checkout:

```ini
[profile.powershell]
command = 'pwsh.exe -NoLogo -NoProfile -NoExit -File "C:/projects/cpp/cleartty/shell-integration/powershell/cleartty.ps1"'
directory = .
title = PowerShell
```

`pwsh.exe` must resolve to your selected PowerShell installation; use its full
executable path inside double quotes when needed. The outer INI single quotes
preserve those command-line quotes. For an archive, replace the script path
with the absolute installed `share/cleartty/...` path. Script arguments are
resolved by PowerShell in the child's directory, so do not use an INI-relative
`-File` path. Choose the profile with Ctrl+Shift+N or set
`[app] default_profile=powershell`. Existing startup selections remain exact.

The script requires Windows ConsoleHost, FullLanguage and PSReadLine2.1+.
It preserves the original returned prompt and console reader, including custom
accept keys, multiline editing and cancellation. D carries PowerShell logical
success0/failure1 (unknown for non-executed input), while `$LASTEXITCODE` remains
the actual native value. FileSystem directories are URI-encoded; other providers
explicitly clear OSC7. It writes no command text to protocol metadata. A duplicate
initialization or hook error prints its cause and exits the selected shell with
code1. Custom prompts must return a nonempty string; readers must return a string.
Execution policy and user profile/history settings are not changed.

An ordinary new tab or split inherits the active pane's reported local absolute
drive directory. An explicitly selected profile's configured directory wins.
Without a usable local report, creation uses that pane's immutable startup
directory; it does not take another pane's shared tab template directory.
Only an empty/localhost authority or the local computer name qualifies; remote,
POSIX and UNC/device reports are not translated into local paths. A directory
lookup/allocation/native launch error is returned, not retried with another
directory. A new tab records its inherited directory in its launch snapshot.
Each pane retains its startup directory through detach and workspace restore,
including hidden zoomed panes. Later shell directory reports do not rewrite that
startup snapshot. Saving/restoring shell-current directories is a separate policy
from preserving the directory originally used to start each child.

Current field contract is generated from `include/cleartty/config_schema.h`:

| Section | Settings | Update |
| --- | --- | --- |
| `limits` | `windows_max`, `sessions_max`, `tabs_max`, `runtime_threads_max`, `gpu_storage_bytes_max`: explicit positive process quotas | Restart |
| `font` | `file` or `family`, `size_pt`4..96, `weight`100..1000, `ligatures`, `icon_height_scale`0.25..2, `axes`, optional `fallback_families`, `bold_file`, `italic_file`, `bold_italic_file`, corresponding `*_weight`100..1000 | Live resource replacement |
| `renderer` | `damage_driven`, `min_contrast`1..21, `atlas_size`256..4096, `linear_correction` | Live resource replacement |
| `surface` | `rows`1..4096, `cols`1..4096, `scrollback_lines`0..10000 | Restart |
| `surface` | `resize_wait_ms`0..5000 | Live reload |
| `window` | `opacity`0..1 (default1), `blur` (defaultfalse), `decorations` (defaulttrue), `taskbar_progress` (defaulttrue) | Live native/resource replacement |
| `window` | `drop_quoting`: `none` (default), `cmd`, `powershell`, `posix`, `raw` | Startup-only file-drop syntax |
| `quick_terminal` | `toggle_key`, `show_key`, `hide_key`: global chords or `none`; absent means disabled | Restart; shared by the process |
| `cursor` | `style`1..6 (default4) | Restart |
| `cursor` | `blink_interval_ms`0..60000 (default500) | Live resource replacement |
| `clipboard` | `osc52_read`, `osc52_write` (both false by default) | Restart |
| `colors` | `foreground`, `background`, `selection_foreground`, `selection_background`, `cursor`, `cursor_text` as `#RRGGBB` | Live resource replacement; all retained Sessions |
| `palette` | `color0`..`color15` as `#RRGGBB` | Live resource replacement; all retained Sessions |

Global bindings can show or hide the most recently activated ClearTTY window:

```ini
[quick_terminal]
toggle_key = none
show_key = none
hide_key = none
; Example opt-in: toggle_key = Ctrl+Alt+Backtick
```

Chords use the existing case-sensitive key names and Ctrl/Alt/Super modifiers;
Shift is optional. At least Ctrl, Alt or Super is required. Prefix, F12, malformed
or duplicate chords are errors. `none` explicitly disables a slot. There is no
default global key, and changing these fields requires restarting the process.
Headless configuration checking validates syntax and duplicates; native startup
attempts the actual registrations. A conflict fails startup with the quick-terminal
configuration context and the saved Windows hotkey error, without choosing another key.

`toggle_key` hides a visible foreground target; otherwise it shows/restores the
target. `show_key` and `hide_key` set visibility explicitly. Tabs, splits and PTY
Sessions keep running while hidden. Maximized state survives hide/show. The
initial or restored active window is appointed first; later window activation
changes the target. Automatic activation caused by a visibility transaction
retains that transaction's target. Closing it appoints the first other live
terminal in registry order. Closing the last terminal ends the process.

Menu/resize/IME, dialogs, configuration/resource changes and topology operations
defer visibility work. One pending target and desired visibility coalesce repeated
requests: toggles fold, show/hide replaces the desired value, and a request for
another target supersedes the old pending intent. Closing a pending target cancels it.
Showing requests foreground activation once; if Windows denies it, the window
stays shown and its title reports `shown; activation denied`. It does not force
keyboard focus. Global registrations have one process-owned message-only receiver;
detached/restored windows do not register duplicate keys. The receiver adds no
PTY, terminal-surface quota charge or worker thread, and is released on shutdown.
This controls existing windows; dropdown placement and animation are not provided.
Physical global-key and focus acceptance remain tracked in
[GAP-14](TODO.md#ghostty--alacritty-gap-tracker-2026-11-02).

Window appearance is configured independently of theme colors:

```ini
[window]
opacity = 1
blur = false
decorations = true
taskbar_progress = true
```

`taskbar_progress=true` publishes OSC9;4 progress from the selected pane to the
window's Windows taskbar button. States0..4 are hidden, normal, error,
indeterminate and paused. Determinate states require a decimal percentage0..100;
states0/3 permit an omitted percentage. Invalid commands change nothing. BEL
and ST terminate the sequence. Example in PowerShell:
`Write-Host -NoNewline ([char]27 + "]9;4;1;50" + [char]7)`.
Send state0 to clear it. Selecting another pane/tab presents that Session's own
state; detaching keeps it with its Session. Disabling the setting clears the
native display without discarding protocol state. This setting reloads live.
Publication waits for the shell's taskbar-button creation message. Native API
errors propagate; no replacement indicator is used. High-contrast mode and OS
taskbar policy can affect visibility. Progress is not persisted in text archives.
Command-finished and desktop notifications use their own startup policy below.

```ini
[notifications]
desktop = false
command_finished = never
command_min_duration_ms = 5000
```

`desktop=true` permits OSC9 body notifications and OSC777 `notify;title;body`.
`command_finished` accepts `never` (default), `unfocused` or `always` and controls
native notifications for matching OSC133 C->D command boundaries. The minimum
duration is inclusive, in milliseconds0..86400000. `unfocused` is evaluated when
the GUI consumes the event. No shell integration is guessed/injected; select the
existing PowerShell integration or run a shell that emits OSC133. All three
settings require restart and stay with their Session through tab/window moves.

Windows uses a native Shell_NotifyIcon balloon; this does not install a WinRT
shortcut or notification registration. A body is required (an empty native body
means cancel); the optional caption is at most63 UTF-16 units, body255 units,
with additional252/1020 UTF-8 byte limits. UTF-8 must be valid and contain no
NUL/C0/C1 controls. Invalid/overlong messages are rejected whole, never clipped.
OSC9 numeric ConEmu subcommands are not notification text; OSC9;4 stays progress.
Kitty OSC99 extensions are not implemented by these settings.

Enabled Sessions preallocate64KiB of notification payload storage before the child
starts; disabled policy allocates none. At most31 copied notices wait in that
bounded queue. Runtime enqueue/take allocate nothing; overflow or startup storage
refusal is an explicit error, with no overwrite or retry. The process
shows one balloon at a time; others remain queued. Clicking resolves the original
live Session's current window/tab/pane. Closed Session identities cancel; a later
Session cannot inherit the click. Modal/IME work defers activation. Foreground
permission is requested once; denial is reported as shown-inactive. Icons and
click capabilities end on dismissal, Session closure, shell recreation, shutdown
or a30-second lease. Windows quiet-time, notification/accessibility policy and
desktop state can suppress the visible balloon. API success does not establish
physical display/click acceptance. Pending notices are not workspace text.

`opacity` affects the default terminal background and empty margins. Text,
explicit SGR backgrounds, selection, cursor and Kitty images keep their own
opacity; this is not whole-window alpha. Use a value below1 for transparency.
`blur=true` explicitly requests Windows11 system Acrylic (build22621 or newer).
It does not change `opacity`; an opaque background covers the material. DWM
composition, the requested native capability and an8-bit alpha framebuffer are
required for the corresponding effect. An unsupported request returns an error;
there is no alternate blur, layered window or opaque substitution. OS policy
controls the material's final appearance. Headless `--check-config` validates
values; native capability is admitted when opening/reloading the real window.

`decorations=false` removes the title bar and frame while retaining native
edge/corner resizing and the scrollbar gutter. Alt+Space is reserved for the system menu
for keyboard move, resize and close. Maximization uses the monitor work area.
Live decoration changes preserve normal client size and screen position. Font
or backend preparation failure leaves the previous native appearance intact;
failure after native mutation follows the normal surface error/close contract.
Automatic reload waits until a native move/resize operation ends. Session
archives and detached windows preserve these settings from their owned source.
Background photographs are a separate feature and are not provided by these
settings. Controlled desktop transparency/blur acceptance remains open; see
[implementation evidence](IMPLEMENTATION.md#window-appearance-gap-13-in-progress).

Cursor styles follow DECSCUSR:1 blinking block,2 steady block,3 blinking
underline,4 steady underline,5 blinking bar,6 steady bar. The session starts
with this style and restores it on RIS/DECSTR. Shell controls can change the
current style. The blink interval is a half-period in milliseconds;0 disables
blinking even when the current shape requests it. The application reads timing
from this configuration and does not select it from the operating system.

Applications can group screen updates with DEC synchronized output:
`CSI ? 2026 h` holds the last published frame; `CSI ? 2026 l` publishes the
accumulated changes. `CSI ? 2026 $ p` reports set1 or reset2 using DECRQM.
The first begin has a1000ms deadline; another begin does not extend it. Parsing,
input and queries continue, and each split pane has its own hold. Exposure
redraws retained pixels. A first held frame starts as the configured blank grid.
End, timeout, terminal reset, resize, replacement font/pixel metrics, EOF or
stop releases the hold. A layout/source/resource change also ends it before
replacing snapshots. This protocol behavior needs no INI setting. See the
[synchronized-output protocol](https://raw.githubusercontent.com/contour-terminal/vt-extensions/master/synchronized-output.md).

OSC52 lets a terminal program access selection text using a Base64 control
sequence. Its independent permissions are denied by default and fixed at Session
startup. Enable only the operations you intend programs (including remote shells)
to perform:

```ini
[clipboard]
osc52_read = false
osc52_write = true
```

`read=true` permits reading the system clipboard and returning an OSC52 reply;
`write=true` permits replacing or clearing it. Windows supports `c` and `s`
(system clipboard); an empty selector uses `s`. In a selector list, unsupported
primary/secondary/cut-buffer targets are skipped in protocol order. A list with
no supported target has no native effect or reply. Text is UTF-8 without embedded
NUL, bounded32KiB; encoded data is bounded43692 bytes and selectors12 bytes.
Empty data or non-Base64 data clears selection as xterm specifies. Invalid
selectors/decoded UTF-8 and overfull staging have no native effect; admitted
decoded-size, queue, allocation and native failures are explicit errors.
Permission denial makes no clipboard call and emits no query reply. Native
access errors are returned without retry or alternate storage. Clipboard
requests preserve their own FIFO order; responses are raw protocol input,
without bracketed-paste framing, newline conversion or scrolling. Requests from
hidden tabs use their originating Session and its current window after detach.
There are31 queued requests and a64KiB request-storage bound per Session,
including a request currently being serviced. Shutdown cancels unserviced
requests. The preflight CLI prints both permission values without accessing the
clipboard or starting a shell. Changing either permission rejects live reload;
restart with the chosen configuration. See [xterm OSC52](https://invisible-island.net/xterm/ctlseqs/ctlseqs.html).

Terminal color values are opaque sRGB. Defaults are white foreground, black
background, white selection text, `#264f78` selection background, white cursor
and black cursor text. For example:

```ini
[colors]
foreground="#d0d0d0"
background="#101010"
selection_foreground="#ffffff"
selection_background="#264f78"
cursor="#ff4000"
cursor_text="#0020ff"

[palette]
color1="#e06c75"
color9="#ff8080"
```

Hex digits may use either case; the leading `#` and all six digits are required.
Use quoted INI values for colors: the # prefix otherwise begins a comment.
Color names, shorthand and alpha channels are rejected. SGR0/39/49,
RIS/DECSTR, imported text, resized padding and native background clearing use the
same session values. Selection colors supply explicit background paint in the
render overlay, covering images below cell backgrounds while leaving the
terminal's original cell colors/flags intact. These fields support live reload
for existing Sessions; explicit per-Session OSC colors retain priority.

Palette slots0..7 control SGR30..37/40..47; slots8..15 control bright
SGR90..97/100..107. Indexed foreground/background/underline colors below16 use
the same slots. The remaining256-color cube/grayscale entries and direct RGB
colors keep their protocol values. Unspecified slots use their schema defaults;
bad values fail rather than selecting another palette. Resize retains active OSC
ownership. Workspace save/restore keeps the committed immutable configuration
and archived text, restarting shells without persisting OSC overrides. Kitty still receives original color
indices independently of these resolved paint colors.

Cursor color paints block fill, underline and bar. Cursor text color paints
monochrome glyphs inside a block; intrinsic color glyphs keep their authored
colors. Coverage correction uses the configured cursor pair. Render-resource
replacement retains these values explicitly and never treats transparent zero
as a request for a default color.

Exactly one primary font identity (`file` XOR `family`) is required. An optional
explicit coverage chain can supply Chinese while the primary Nerd Font continues
to supply Latin text and icons:

```ini
[font]
family="FiraCode Nerd Font"
fallback_families="SimSun"
```

Select a primary font with `file` or `family`. Using `""` clears an earlier
assignment of `file`, `family`, `bold_file`, `italic_file` or `bold_italic_file`,
including values from an included INI. The final configuration still requires
one primary identity.
The workstation INI explicitly selects four Consolas files and adds SimSun.
The portable example selects `fallback_families=none`. The list accepts up to7
additional installed family names separated by commas; quote a list such as
`"SimSun, Segoe UI Emoji"`. Spaces around each entry are grammar whitespace.
Empty entries, repeated identical names, controls, invalid UTF-8, a list exceeding
4096 bytes or more than7 entries reject. `none` explicitly selects no additional
faces; omit the optional field for the same empty list. A comma within a family
name cannot be escaped in this list syntax. There is no automatic system search
for uncovered glyphs, default primary face or font installation.

Each complete grapheme chooses the first face covering its scalars. Primary
coverage wins, combining marks stay with their cluster and shaping runs break
at face boundaries. The primary alone determines cell dimensions and baseline;
terminal Unicode width still determines one/two-cell occupancy. Primary axes
apply only to the primary; weight and requested pixel height apply to all faces.
Every configured family is loaded, including currently unused faces. Unknown
families, corrupt fonts, unsupported physical weight/size, allocation and capacity
errors remain errors and do not try another font.

SGR selects four independent physical primary styles. Configure their files
explicitly; each relative path is resolved against the INI that defines it:

```ini
[font]
file="C:/Windows/Fonts/consola.ttf"
weight=400
bold_file="C:/Windows/Fonts/consolab.ttf"
bold_weight=700
italic_file="C:/Windows/Fonts/consolai.ttf"
italic_weight=400
bold_italic_file="C:/Windows/Fonts/consolaz.ttf"
bold_italic_weight=700
fallback_families="SimSun"
```

Regular uses `file`/`family`; the other three optional identities are file paths.
Weights default to700/400/700 respectively and must match a physical face.
Regular/Bold must be upright; Italic/BoldItalic must be italic. No synthetic
emboldening or shear is applied. An unconfigured style emits no ink for that
style, retaining copyable text and grid; it never borrows another primary.
For a configured style, whole clusters try that primary then the same explicit
coverage chain. Coverage faces keep the regular configured weight, without
synthetic styling. Style files inherit regular size, grid and icon scale;
regular `axes` apply only to the regular primary. Invalid configured style
files/weights/slant fail construction even if no current text uses that style.
Live reload and detach replace/retain the whole set atomically.

SGR supports faint2/reset22 (22 also resets bold), italic3/reset23, strike9/
reset29, single underline4, double21 or4:2, curly4:3, dotted4:4, dashed4:5,
and underline reset24 or4:0. SGR0 resets all. Underline58/59 controls underline
color; strike uses text foreground. Faint halves text and decoration opacity
in linear blending without dimming backgrounds. Decorations draw above glyphs,
below foreground Kitty images, and preserve the painted cursor area.

Each face uses its own bounded atlas and retains its R8/RGBA8 format. Up to11
atlases hold the regular primary,7 explicit coverage faces and3 style primaries. Aggregate
decoded source bytes are bounded64MiB; atlas dimensions remain bounded per face
and the combined paint tape keeps its finite bound. A full atlas returns a capacity
error without resizing, evicting glyphs or dropping a configured face. A cluster
uncovered by the complete chain emits no glyphs while text/grid remain copyable;
shaped glyph0 likewise emits no ink for its complete cluster. Missing coverage
does not end the terminal or shell. Reload/DPI changes rebuild the complete chain;
detach retains its immutable payloads, and saved workspaces retain its source list.

The ordinary `command="cmd.exe /d"` may display a localized welcome banner. With
a font lacking Chinese those clusters have no ink, while cmd remains usable.
`command="cmd.exe /d /k prompt $P$G"` explicitly skips that banner; this is an
optional shell preference, not a requirement to keep the terminal running.
Font size/weight/axes must also be valid for the selected physical face.
Live reload prepares resources and publishes
configuration/keys/source only after render-worker acknowledgement. Changing a
restart-only field rejects the reload. Rejected reloads follow normal fail-fast
shutdown; the application does not continue on the old configuration.

The frontend is iniparser4.3.2 with the recorded bounded-line extension.
Sections and keys ignore case; `[ Font ]` and `[font]` select the same section.
Profile IDs normalize to lowercase and profile selection ignores case. Value
bytes, commands, titles and paths retain their case.

Both `;` and `#` start a comment outside quotes. Put RGB colors and any value
containing these characters inside single or double quotes. Only a backslash
and the matching quote may be escaped inside a quoted value. JSON escapes such
as `\u4e2d`, `\n` and `\t`, unterminated quotes and trailing garbage reject.
Write Unicode directly in UTF-8; an initial BOM and CRLF are supported. For
Windows paths use forward slashes, unquoted literal backslashes, or doubled
backslashes inside quotes. To quote an executable inside a command, use:

```ini
[app]
command = '"C:/Program Files/PowerShell/7/pwsh.exe" -NoLogo'
```

Includes remain ordered, required and relative to their defining file. File-local
section state survives a nested include. Later assignments win, but every input
must validate. Limits are16384 bytes per physical line,32 file reads,8 active
include levels and1MiB aggregate source bytes. Unknown settings, missing files,
malformed values or invalid references stop loading with an owned file/line/token
diagnostic. No old parser, optional import, automatic conversion or second parse
attempt is available. Window/grid/quotas still require restart;
font and keyboard settings follow the update policies above.

The public borrowed `gty_config_parse`/`gty_config_error` API is removed. Consumers
use `gty_config_load` with explicit source/report allocators and a reader,
retaining its `gty_config_source`;
`gty_config_source_replay`/clone use the same frontend without filesystem IO.
Old archived source texts are parsed as INI too and reject if invalid.
Readers transfer immutable `gty_config_file` path/text ownership with a copied
allocator; `gty_config_file_copy` creates that owner from borrowed views.
Load/replay/clone require an explicit destination allocator as their first argument.
It owns the source header, decoded fields and parse scratch; replay/clone also
select their copied file payloads there. Reader file ownership remains explicit.
Load additionally requires a diagnostic allocator as its second argument. It
owns immutable error path/token copies independently of failed source storage;
its context/code outlive diagnostic destruction. The source allocator's
context/code outlive the destination source. Inspection/replay only borrows
records; never destroy borrowed copies. `gty_config_diagnostic_copy` creates an
owned report from borrowed metadata/views; destroy the report after consuming it.
Reporting allocation failure returns its error with an empty diagnostic location;
it does not retry or select another store. Private clone/replay return status
without allocating a discarded diagnostic.

CPU byte quota keys remain unsupported until all allocation owners enforce them.
Native startup source storage, archive input/decoded workspace data, diagnostics
and message storage now use the application's memory ledger through their cleanup;
pending/opening link URIs also remain counted until native callback cleanup, even
after their Session/window closes. Deferred SVG text, dependency/global storage
and opaque native resources still require separate admission evidence.
GPU storage and runtime thread quotas are supported.

Link API consumers use immutable `gty_link_uri` owners instead of tstr for pending
capture and independent opening. `gty_link_uri_copy` requires a selected allocator
and an empty output; destroy the owner with `gty_link_uri_destroy`. Link-list
`gty_session_links_prepare_open` now requires that allocator first. Its context/code
must survive opening cleanup; `gty_session_link_take` transfers the descriptor
without allocation after exact target/generation validation. Source/list/UI
retirement does not release an opening. URI retention still does not authorize
non-HTTP/HTTPS native opening. No compatibility signature or implicit allocator.

Workspace files use format4 for layout, source, explicit keybinding state and
per-pane startup directories. Formats1/2/3 are rejected; there is no automatic
migration. Existing user files are not removed
or rewritten by a build. Choose a new save path or manage obsolete files yourself.

Workspace C API text fields and encoded bytes use Common's `gty_owned_bytes`, an
immutable `vstr bytes` with its original copied allocator. Copy with
`gty_owned_bytes_copy(allocator,view,maximum,out)`, read `.bytes`, and destroy with
`gty_owned_bytes_destroy`; never free a borrowed view or copy a live owner.
The caller supplies a payload maximum explicitly; workspace copies use
`GTY_WORKSPACE_MAX_BYTES`. The old workspace-specific type/functions are removed.
Decode selects all field/source storage from its required allocator. Encode now
requires an allocator first and an entirely empty data output. Its binary format
is unchanged. Independent snapshots select a context that outlives their graph.

Capture pane requests carry that selected allocator; the path resolver receives
it as an explicit argument. All partial data outputs transfer even on failure.
Successful output with malformed views or a different allocator is rejected,
and each actual owner is released through its original descriptor. Save returns
an already-prepared immutable path only after durable publication and writer
release, with no allocation after successful preparation. The native last-save
path remains counted in the retained process domain through final cleanup.
Native canonical path output now uses the same allocator as its bounded UTF16
scratch and converts directly into selected UTF8 storage. Restored pane directory
views pass through native spawning without a temporary string copy.

`gty_session_copy_transcript` and `gty_termio_copy_transcript` require an allocator
as their first argument and an empty `gty_owned_bytes` output. The Session backend
facet receives that descriptor explicitly. TermIO counts and copies under one
terminal lock into one exact selected block, without an intermediate tstr; normal
reader closure still permits capture. The allocator callbacks cannot reenter that
TermIO and its context/code survive output destruction. Selected refusal and
malformed/foreign provider output propagate as errors without re-homing storage.
Native workspace capture transfers this owner directly. Deferred SVG text,
dependency/global storage and opaque native resources still block a complete
process CPU quota. Independent consumers select their own explicit storage;
their separate domains do not by themselves establish a GUI ledger bypass.

External Kitty image readers now receive the selected image-store allocator as
their first argument and return an empty-initialized `gty_owned_bytes`, replacing
the old tstr output directly. Every partial output transfers even on error;
the core frees its actual descriptor and rejects successful foreign/missing or
oversized results before decoding. Native file/temporary-file/shared-memory
adapters select both scratch and exact source bytes from that domain. Output
survives handle/view closure; allocator context/code must survive its destruction.
Temporary deletion still follows successful complete reading and native path
admission, so allocation refusal preserves the source. A subsequent invalid-image
error can follow successful deletion. Source limits, protocol and INI are unchanged;
Base64 decoder output remains outside complete CPU admission. Encoded image
chunks now use allocator-bound CSTL Vec bytes, with a24MiB payload bound plus
one NUL for that existing decoder. Owner/backing/alignment and old/new growth
overlap are selected allocations. Failed growth preserves bytes and pending
command state; cancel/reset/completion release the owner. Resize/reflow clones
own independent staging in their destination domain. Encoded external names also
use selected immutable bytes. This adds no quota key or alternate codec.

Native OSC0/2 title storage now also selects the TermIO allocator. Its CSTL byte
owner and full1024-byte title capacity plus NUL are admitted before IO workers
start and released after they stop. Publication and GUI copies use that frozen
backing under the terminal lock and never allocate. Active title length and
generation remain separate from storage extent; empty/duplicate updates and
copy-capacity behavior are unchanged. Other retained CPU owners are described below.

Committed custom tab names now own immutable Common bytes in the process's
selected allocation domain, including names from profiles and restored sessions.
Rename prepares new storage before releasing the previous name; allocation
refusal preserves the old owner and labels. Clearing returns to automatic title
selection without allocating. Reorder and whole-tab detach move the same owner;
pane detach makes an independent selected copy before preparing another window.
Tab candidate vectors borrow these payloads until the existing adoption commit;
their metadata cleanup does not free borrowed names. Existing32-UTF16-unit/
128-byte limits, native-label error handling and format4 remain unchanged.
Launch snapshots now also use immutable Common owners for profile ID, command,
directory and initial title, selected explicitly from the process retained domain.
That domain covers preparation before runtime activation and release after it
retires. Copies select every present field independently, including present-empty
values; whole-tab moves retain original ownership and pane detach copies it.
Directory inheritance prepares replacement bytes before releasing the old field;
existing OSC7/profile precedence remains unchanged. Early application command
and profile-path preparation also use selected Common bytes; native UTF16 path
scratch uses that explicit allocator. Audited non-SVG first-party boundary text
is covered; dependency/global, SVG and opaque native resource admission remain
separate. See [boundary audit](IMPLEMENTATION.md#boundary-storage-scope-audit-resource-slice82-2026-11-04).

Each Font render handle now selects its HarfBuzz buffer object and info/position
arrays from its allocator. Clone buffers use the destination allocator; the
immutable face/atlas payload keeps its original retained owner. Array growth
charges old and candidate storage simultaneously. The original CAP/OOM propagates
on refusal; the buffer remains failed until handle destruction, without retry or
allocator substitution. This includes lazy array allocation on first clone
shaping and exact release through buffer pointer swaps. This adds no INI key.

Retained HarfBuzz root blobs, table sub-blobs and writable copies now also use the
original Font-data allocator through their last reference. That owner survives
source-handle destruction and is shared by clones. Parent callbacks must be
thread-safe if clones query/shape concurrently; the GUI runtime allocator and
explicit ordinary heap support this. Salts atomics admit actual requested extents
and preserve the first error across concurrent children. A refused lazy table is
an allocation error, never missing coverage or an alternate-font selection.
The precise status propagates without publishing successful query/row output,
including to existing clones; immutable atlas/metrics keep their retained lifetime.
Face objects, file-data closures, outer OpenType table accelerators and face-owned
shape-plan cache nodes also use that retained owner. Concurrent publication keeps
candidate storage charged until each losing candidate is freed. Cache allocation
refusal returns an error instead of executing an uncached substitute. Legacy
BDF/PCF/FNT faces use an actual empty OpenType-table provider with their existing
glyph/metrics callbacks; no unused mutable table builder remains.
Retained Font objects, normalized/design coordinate arrays, native OT callback
payloads, legacy function tables and their callback arrays use that original
allocator too. Explicit construction selects native OT directly, independent of
HB_FONT_FUNCS; missing callbacks or refusal fail construction. Refused coordinate
and callback updates preserve committed values, including named-instance identity,
while keeping terminal failure visible. Plan objects and copied feature keys
inherit the Face domain; their exact release data survives Face destruction.
Native OT advance/origin/variation scalar caches also use that Font owner. A
logical zero-entry cache needs no allocation; a positive cache refusal remains
an error and cannot return non-variable metrics. Concurrent idle-cache losers
free in their original domain. Scale/coordinate invalidation releases old caches.
Outer glyf scratch is owned by its creation Face, so closing a querying Font
cannot leave that Face holding a short-lived allocator context.
Its eight point/delta/index working arrays now use that same Face domain,
including temporary growth candidates and concurrent scratch losers. Failed
allocation does not produce base metrics or a successful empty outline. Failed
glyf/gvar decoding records a separate data error and reaches status-bearing Font
queries/row construction as INVALID_DATA; an original allocator error retains
its precise CAPACITY_EXCEEDED/OUT_OF_MEMORY status. No partial row is published.
The OT shaper GDEF scalar cache now also uses its creation Font owner, including
concurrent publication losers and coordinate/scale invalidation. avar v2 scalar
cache/normalized-input/output temporaries use their normalizing Face. Coordinate setters commit
only after successful normalization and preserve old values on refusal; omitted
design axes use their explicit font defaults. Shaping returns failure for recorded
owner errors, retaining exact CAP/OOM before row publication. Initial FreeType
variation mmvar refusal rolls back its empty blend shell before Face cleanup.
VARC/subset scalar users, accelerator/plan-builder containers, Unicode/shaper
data and process-global tables remain separate allocation domains.
Explicit shaping buffers now retain immutable UCD callback carriers through their
original buffer allocator. Reset/NULL provider selection restores that admitted
default without allocation. Font clones create independent buffer/default owners;
normalization remains usable after the original handle retires. The UCD tables
themselves remain static. Language/shaper globals, optional generic Unicode data,
supplied custom providers and other listed domains remain separate.
Rasterization's normalized/required/lookup-output glyph sets now also use that
Font-data owner for objects, stable descriptor copies, pages, page maps and
compaction workspace. Refusal short-circuits construction, retains original
OOM/CAP and publishes no Font. Clear cannot recover a failed selected set;
independent copies retain their original callbacks. Other internal sets and
remaining accelerator/plan-builder/global/string/platform work remain separate.
The complete process CPU byte quota is still unavailable; this adds no INI setting.
GSUB/GPOS lookup slots, lazy accelerators and their Ligature/PairPos1/PairPos2
caches use the original creating Face owner. Concurrent publication losers free
their complete candidates. Positive cache refusal fails shaping and retains
the original OOM/CAP; it does not disable caching and report success. Zero lookup
tables request no slot storage. Plan builders and other listed owners remain
separate; the whole process CPU quota remains unavailable.
OT plan feature/lookup/stage vectors also use that owner through a descriptor
copied inside each stable plan. Builder vectors and temporary feature-index
tables borrow the Face descriptor only until construction returns. Their old+
candidate growth peaks are charged, and failed compilation releases candidates
before publishing a plan or row. Retained plan arrays remain releasable after
Face retirement. AAT/script-specific plan data and the listed other CPU owners
remain separate; no complete process CPU quota setting is added.
Arabic/Hangul/Indic/Khmer/USE script plan payloads and USE's optional Arabic
joining child also use that stable plan owner. Exact release prefixes remain
valid after Face retirement, and child refusal frees the admitted parent before
returning the original error. Script data is released before its plan vectors.
Arabic synthesized lookup plans/copies and their local serializer pool/link/
vector/map storage also select that stable owner. Partial or concurrent losing
candidates release all children; refusal cannot publish an empty-success plan
or try another font-data strategy. Independent serializers retain their ordinary
output ownership. Other listed domains remain separate; this still does not
expose a whole process CPU quota.
AAT plan/per-execution chain maps and feature work borrow the stable plan owner;
morx/mort chain slots/candidates/subtable sets and shared AAT buffer-glyph scratch
use their creating Face. Partial and losing candidates release their child sets;
allocation refusal stops shaping before row publication. No empty table or linear
scan is used to recover from refusal. Other AAT state-machine/kerx/positioning
internals and remaining CPU domains stay separate; no full CPU quota is exposed.
Kern/kerx subtable arrays and left/right glyph collections now select their
creating Face. The complete array is sized before any set is populated; failed
construction stops before application can index a partial record list. Partial
and losing candidates release child sets before their array. Other format
conformance and CPU domains remain separate; no whole CPU quota key is added.
CFF top-dictionary operation lists, font/private dictionary arrays and their
nested operation lists use the creating Face. Refused list growth stops parsing
and marks terminal failure before cleanup or another CFF format attempt. Complete
arrays precede population; partial and concurrent losing candidates release all
children through their original owner. CFF2 blend scalar shells and float payloads
also use their creating Face. Exclusive leases clear/recompute per coordinate set,
retain at most one idle vector and release partial/losing candidates completely.
Refusal stops before operand access or another admission, and failed scratch is
never recached as healthy. Native CFF2 argument/call stacks are fixed; dynamic
blend_arg_t delta lists belong to independent subset APIs. Independent CFF1
glyph-name APIs have no current src/include callers and are outside this GUI
ledger; this adds no CPU byte-quota setting.
The fixed native cmap lookup cache also uses its creating Face and exact prefix.
Table/cache refusal stops scalar, strided-batch and variation queries before
further metadata admission; it cannot be interpreted as missing coverage or
successful explicit UVS mapping. The original mapping and atomic entry algorithms
remain, with partial/concurrent losing candidates released by the outer owner.
The GUI selects OT explicitly, so the default ordered-shaper list and independent
subset/custom-Unicode APIs are separate consumer scopes. The canonical language
list and cached default now have an explicit process-lifetime owner, rather than
borrowing an arbitrary Face's allocator. `gty_font_language_open` requires a
stable owner and concurrent-capable allocator, admits the original default locale
before workers start and rolls back an unsuccessful warm-up. Native node/string
blocks, partial entries and CAS losers use exact extents through that owner.
The application's concurrent language subset shares the original process CPU
total; it is separate from GUI-only retained storage. The first allocation
refusal remains terminal and reaches Font admission, coverage, clone and row
shaping before later admissions; failed rows publish no partial output.
Close follows all Font/Face/plan/Buffer borrowers and worker joins, releases the
list and default cache, then revokes queries until an explicit reopen. There is
no selected atexit callback borrowing application storage or implicit return to
the native heap. Independent consumers that never select the scope retain their
original heap/atexit mode. This introduces no INI key or replacement locale.
Opaque locale/CRT/OS storage and the remaining active CPU owners still prevent a
complete CPU quota. See [process-language ownership](IMPLEMENTATION.md#process-language-storage-ownership-resource-slice83-2026-11-04).
The independent reverse OT tag-conversion API also preserves a nullable language
on an absent default or failed admission before dereferencing it for a script
suffix. No language is substituted. This API has no current GUI caller; see
[failure boundary](IMPLEMENTATION.md#dependent-language-conversion-failure-stability-slice84-2026-11-04).
GDEF's dynamic mark-filtering-set digest array now uses its creating Face as
well. Each collection push is checked before filling its element, and source or
dependent-table refusal stops before later digest admissions. Partial/losing
accelerators release the vector before the source table. The fixed512-byte glyph
property cache already resides inside the owned outer object; it is not charged
twice. Original coverage/filtering behavior is preserved; a refusal never disables
filtering or publishes a partial successful row. This adds no CPU quota setting.
Contextual/chained-context match-position scratch uses its exclusive Buffer
owner, including recursive replacement peaks. The four-entry stack path is
unchanged. Refusal marks Buffer unsuccessful, stops later lookup/stage and
positioning admissions, and releases all temporary arrays through the original
owner. A failed rule is not treated as a healthy nonmatch. This adds no CPU quota.
The selected HarfBuzz profile does not enable HB_EXPERIMENTAL_API; hb-config.hh
therefore defines HB_NO_VAR_COMPOSITES. VARC scratch/component work is outside
this active build graph and does not block its CPU ownership audit. Enabling
experimental VARC requires a separate complete renderer/ownership qualification;
it is not selected automatically.
