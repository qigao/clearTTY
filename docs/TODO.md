# Implementation tasks

Status is based on runtime behavior and formal tests, not configuration fields.
See [IMPLEMENTATION.md](IMPLEMENTATION.md) and [HANDOFF.md](../HANDOFF.md) for evidence
and unresolved observations. Work proceeds in this order unless steered otherwise.

The [resource completion and native acceptance design](RESOURCE-COMPLETION-DESIGN.md)
maps the remaining work to the current owners and verified 2026-11-28 native
baseline. It is an implementation proposal; its Map extension, CPU quota
activation and expanded acceptance scopes are not completed features.

## Active roadmap — cross-platform Stun/gCanvas

The [cross-platform design](STUN-GCANVAS-ROADMAP.md) and [tracker #16](https://github.com/qigao/clearTTY/issues/16)
supersede the previous implementation sequence. Start with the portable terminal
libraries and independent native transport, then the shared GPU terminal view,
linked FlexUI shell and platform services. The old resource plan's contracts,
tests and evidence remain; its private SVG/Map implementation tasks #4–#6 are
deferred pending the shared font and SDK decisions. Do not treat this change as
qualification of new backends or platform support.

## Ghostty / Alacritty gap tracker (2026-11-02)

Tracks the gaps from the user-requested comparison. Current execution priority
remains configuration, font coverage, stability and resource management. The
list below inventories compatibility/product work; it does not move SVG
extensions or graphics/driver investigation ahead of those priorities.
HIGH/MED describe impact, not proof of a crash or an implementation deadline.

Mark an implementation item complete only when production behavior, configuration
where needed, error/ownership semantics, documentation and relevant formal tests
are present. Mark physical/platform acceptance complete only with its own evidence.
Existing tabs/splits/detach, launch profiles, explicit CJK font chains, ligatures,
search, OSC8 links and the implemented Kitty image subset remain implemented.
Vi browsing has its own mode, independent of the Vi/Emacs/Tmux management presets.
No automatic font substitution, compatibility parser, retry or recovery path is
authorized by recording a competitor's feature. Keep explicit configured font
selection and the existing strict error policy.

New implementation work:

- [x] **GAP-01 HIGH / font styles:** explicit Regular/Bold/Italic/BoldItalic
  face configuration and SGR-driven face selection. Preserve whole-grapheme CJK
  coverage, primary grid, exact physical-style admission and retained clone
  lifetime; cover mixed styles, reload and unsupported requested faces. A global
  `font.weight` or a bold attribute bit alone does not complete style selection.
  Implemented2026-11-02: three independent style-file/weight pairs, exact slant/
  weight admission, shared explicit coverage and retained clone/reload owners.
  Daily INI explicitly selects four Consolas files plus SimSun. Both compiler
  graphs, font/asset fault matrices,9 style GPU cases and native reload pass;
  see [implementation/evidence](IMPLEMENTATION.md#font-styles-and-extended-sgr-2026-11-02).
- [x] **GAP-02 HIGH / SGR attributes:** complete italic, faint/dim, strikethrough
  and the supported underline-style variants, with explicit reset semantics.
  Preserve attributes through history/reflow, selection, snapshots and import;
  verify rendered behavior as well as parser state.
  Implemented2026-11-02: SGR2/3/9,22/23/29,4:0..5/21/24 and0; owner-local
  metadata preserves the16-byte cell and12-bit hyperlink layout. Pixel tests
  cover wide-cell underline geometry, independent colors, intrinsic-color strike
  ordering and faint blending. Existing plain-text archives still restore text;
  richer persisted SGR is outside that archive contract. Full raw GL qualification
  remains open: this run timed out240s after6 previously tracked SVG zero-draw
  errors; it is not a passing full-matrix result. GAP-19/21/22 remain open.
- [x] **GAP-03 HIGH / OSC52 clipboard:** implement bounded clipboard query/write
  with an explicit access policy, native ownership and correct replies/errors.
  Cover allowed/denied access, malformed payloads and resource refusal. Existing
  system clipboard copy/paste is separate from remote-program OSC52 access.
  Code/configuration are implemented2026-11-02: independent default-denied
  startup permissions,32KiB UTF-8 text,31-entry/64KiB request queue, selected
  allocator ownership, native GUI port and originating-Session raw replies.
  Both compilers pass protocol/queue/fault tests, four real ConPTY permission
  exchanges with an injected clipboard port,23 adjacent regressions and native
  owner/package selections. Actual desktop qualification completed2026-11-03:
  `cleartty_osc52_window_test` (`desktop;gpu;e2e`) passes all5 cases/187 assertions
  on each ABI, serially, covering all four native read/write permission combinations
  and a hidden originating Session. GNU3.19s, MSVC2.47s; actual clipboard read,
  write and raw ConPTY replies succeeded. Earlier native5/LogonUI failures remain
  historical observations, superseded by these runs, not inferred from injected
  ports. Selected clipboard results/replies and31 new allocation/ownership cases
  are also completed in resource slice49. This does not qualify physical IME or
  AltGr/dead keys. See [protocol](IMPLEMENTATION.md#osc52-clipboard-protocol-2026-11-02)
  and [current ownership/desktop evidence](IMPLEMENTATION.md#input-text-and-clipboard-ownership-resource-slice49-2026-11-03).
  Later resource slice59 cannot repeat the desktop qualification: both ABIs'
  five cases fail at the initial native clipboard snapshot (OpenClipboard false,
  native5), before the protocol trigger. Current desktop is Default; access-denial
  cause remains unknown. Prior successes remain historical; the latest desktop
  gate is open below. No retry or skip was introduced.
- [x] **GAP-04 HIGH / dynamic colors:** implement palette OSC4/104 and default
  foreground/background/cursor OSC10/11/12 plus corresponding resets/queries.
  Define protocol-vs-config ownership and retained color-index behavior; cover
  replies, resets, alternate screen, reload and malformed commands.
  Per-Session256-entry palette,
  retained direct/index/default origins (16-byte cells), atomic bounded commands,
  matching query terminators, indexed underline resolution and focused-pane
  cursor/margins are connected. Both compilers pass focused VT/real ConPTY,
  split-pane and GPU readback checks. All782 X.Org rgb1.1.1 names and bounded,
  locale-independent `rgbi:` linear intensity are implemented and formally tested.
  Both full builds, eight focused CTests per ABI, serial dynamic-color GPU
  readback and current package checks pass. Live config palette replacement
  is completed in GAP-10; pending desktop clipboard/preedit gates remain separate.
  See [ownership and validation](IMPLEMENTATION.md#dynamic-color-ownership-2026-11-02).
- [x] **GAP-05 HIGH / synchronized output:** implement DEC private mode2026 and
  query semantics through parser-to-render publication. Specify bounded hold/
  termination behavior; cover chunking, frame publication, reset and shutdown.
  Implemented2026-11-02: one Screen-owned1000ms deadline, nonextending repeated
  begin, DECRQM1/2, immutable per-pane snapshots and existing deadline-driven
  publication. Input/queries continue; reset, EOF/error, stop and admitted
  presentation changes release the hold. Both full compiler builds pass;
  MSVC92 CPU CTests pass, LLVM-MinGW89 initially passed plus the corrected3.
  Both ABIs pass10 serial GPU/native/package selections, including synchronized
  pixel readback, detach/workspace and reload. No new INI setting or frame queue.
  See [ownership and validation](IMPLEMENTATION.md#synchronized-output-ownership-2026-11-02).
- [ ] **GAP-06 HIGH / Kitty keyboard:** implement negotiation, flag/stack state,
  modifier/key encoding and requested repeat/release events. Cover actual native
  input, IME/composition, focus and reset behavior; management shortcut presets
  are not the terminal application's keyboard protocol.
  Core/transport implemented2026-11-02: public shared keyboard contract, two
  Screen-owned16-entry stacks, coherent locked mode snapshots, CSI query/push/
  pop/set, reset/resize ownership and normalized encoding for all five flags.
  Explicit host capability admission precedes PTY reading. Both complete builds
  and94 CPU CTests per ABI pass; codec90/67900, modes25/304 and fuzz14/14042.
  Both ABIs also pass6 serial native/package checks for startup, detach, workspace
  restore and reload with current archives.
  Two real ConPTY cases validate unregistered/registered detection, exact replies
  and repeat/release/Chinese/emoji packets without paste framing. Native Win32
  routing is now connected and enabled in the product launcher. Both ABIs pass
  the17-case native adapter suite and4 actual-window cases, including exact
  child-observed bytes, context cancellation, shortcut ownership and pane focus.
  **Still open:** physical AltGr/dead-key layout and modern IME composition/
  result/candidate acceptance; posted messages and injected translation providers
  do not replace that evidence. Desktop-dependent regression failures remain
  qualified separately in HANDOFF. See
  [ownership and next integration](IMPLEMENTATION.md#kitty-keyboard-ownership-gap-06-in-progress).
- [x] **GAP-07 MED / shell integration:** OSC7 working-directory reporting and
  OSC133 prompt/command boundaries, with an explicitly selected shell integration
  (start with the native PowerShell path). Add prompt navigation, command-output
  selection and current-directory inheritance for new terminals; define how
  explicit profile directories interact with reported CWD. Verify real shell
  input/output and launch snapshots, not title-based command-state guesses.
  OSC7 directory reporting and native tab/split inheritance are connected:
  fixed Screen-owned UTF-8 metadata, locked Session copies, local-host/native
  drive admission and explicit profile-directory precedence. No shell is guessed
  or injected. Both ABIs pass34 URI/protocol cases,57 Session cases and4 actual
  window cases; real-child CWD and explicit profile precedence are verified.
  OSC133 baseline A/B/C/D markers and four prompt/output actions are connected:
  bounded Screen-owned boundary matrices, independent bank phases/last signed
  status, history/erase/column-edit and resize/reflow lifetimes, locked native
  selection retention and eight-method Session facet admission. No inferred C,
  extra worker or per-command allocation. Both ABIs pass48 semantic cases and
  actual ConPTY-to-action/copy acceptance (four shell-integration cases). Actions
  are in the command palette and selectable key files; existing user bindings
  stay exact. Native PowerShell7.2+/PSReadLine2.1+ integration ships as an
  explicitly selected profile.command startup script. Both ABIs pass9 actual
  PowerShell/ConPTY cases (status/prompt/reader preservation, literal-percent and
  Chinese CWD, providers, multiline, alternate accept, cancellation and errors),
  an INI-to-real-profile/current-directory inheritance case within11 native
  profile cases, and runtime archive checks. No automatic injection or changes
  to user profile, history policy, execution policy or existing startup choice.
  Per-pane immutable startup-directory ownership and format4 capture/codec/
  restore are implemented. Both ABIs pass portable ownership/fault suites and
  native hidden-pane/window-transfer and fresh-child-CWD acceptance (35 native
  workspace cases). Startup directory remains available after OSC7 is cleared.
  No old-format decoder or automatic migration.
- [x] **GAP-08 MED / Vi browsing:** keyboard navigation through viewport/history,
  character/word/line/block selection, copy and search navigation while keeping
  shell input isolated. Cover wrapped/CJK/grapheme text and active-session changes.
  Implemented2026-11-02:22 synchronous movement queries and character/word/
  logical-line/rectangle ranges reuse the existing cells, graphemes and selection
  policy. One Screen-owned browse cursor follows history/region scrolling,
  eviction, reset, bank changes and resize/reflow, independent of the native VT
  cursor. Render snapshots project its whole-owner steady block. No extra history,
  output allocation. A required ninth Session selection-facet
  method now routes locked browse operations and all four ongoing visual units
  through the existing TermIO selection/anchor/row-version owner. Literal/TRE
  search uses the browse point and moves it to a hit; output expiry ends selection
  while retaining mode. Both full builds and five focused CTests per ABI pass,
  including Session59 cases and TermIO199 cases. New actual ConPTY/window3 cases
  and existing native Session19 cases pass on both ABIs, including Chinese copy,
  search, overwrite, bank/reset output and independent actual tab modes.
  Action44 toggle_vi,39-entry palette and Ctrl+Shift+Space in default/example/all
  four shipped key presets connect native routing. Bounded translated commands,
  all visual units, copy and existing Find / ? n N are usable. Text/IME/paste,
  Kitty key/repeat/release and mouse reports are isolated while browsing; context
  changes cancel pending text/surrogates/prefixes without replay. Both full builds,
  six CPU and four native/adapter CTests per ABI pass, including parser35 cases,
  final input52 cases and real browse-window8 cases. Exact child-observed bytes
  prove isolation and normal input restoration. Physical keyboard/modern IME
  qualification remains GAP-06; native OSC52 system-clipboard exchange is now
  qualified in GAP-03. The earlier browse tests' own
  posted messages/explicit copy port do not replace that evidence. See the
  [ownership and verification](IMPLEMENTATION.md#vi-text-navigation-and-ownership-gap-08-implemented).
  Both complete compiler graphs and16 focused CPU CTests per ABI pass:57 text
  cases,27 browse-owner cases, snapshot cursor tests and active-state mutation/
  chunking equivalence, plus the native interactive evidence above.
- [x] **GAP-09 MED / configurable hints:** bounded regex/hyperlink detection,
  keyboard labels/selection and explicit copy/open/external-command actions,
  including configured file/line patterns. Retain/revalidate targets across
  output changes; existing HTTP(S) Ctrl-click and link picker remain available.
  Implemented2026-11-02:16 named INI rules, explicit regex/hyperlink policy,
  independent bounded snapshots, keyboard-labelled picker and copy/open/command
  plans through required CMeta ports. Current source/context versions revalidate;
  resize, Session changes and tab retirement close transient borrows. Native
  command admission is fail-fast, argv is individually quoted, cwd is explicit,
  and user-action failures stop the action while preserving the terminal.
  Daily INI includes copy_link/copy_file rules; no external editor is selected
  automatically. Both complete compiler graphs,13 policy cases/887165 assertions,
  source72/1009, checker28/15008, native command10/125 and8 real picker/ConPTY
  cases211 assertions pass, plus adjacent Session/reload and current Runtime
  archive checks. Actual-system clipboard and physical keyboard/modern IME
  qualifications retain their separate03/06 gates; no full GL/SVG claim. See
  [ownership and evidence](IMPLEMENTATION.md#configurable-hint-ownership-gap-09-implemented)
  and [configuration](CONFIGURATION.md).
- [x] **GAP-10 MED / live themes:** apply configured foreground/background,
  palette, selection and cursor colors to existing sessions without restart.
  Specify existing indexed/direct-color/history behavior and atomic publication;
  cover failed candidate admission and saved/restored configuration consistency.
  Implemented2026-11-02: LIVE color/palette schema, locked Screen/IO rebase and
  one resource/layout/theme request update all retained Sessions in the owning
  window. Equal-valued OSC overrides survive; resets use the new baseline.
  Indexed/default history recolors, direct RGB/tokens remain intact; selection,
  cursor/text and margins update together. Both compilers pass14 selected CPU
  CTests,4 new window/2 new GPU cases,205 ConPTY,19 Session and35 workspace cases
  plus current Runtime package acceptance. Initial old-suite timeouts and adjusted
  suite budgets remain documented; no closure of GAP-21 or unrelated acceptance
  is inferred. See
  [implementation and evidence](IMPLEMENTATION.md#live-theme-rebase-gap-10-implemented).
- [x] **GAP-11 MED / config watching:** watch the selected INI/include/theme/key
  dependency set and route changes through the existing reload owner. Bound
  notifications/lifetimes and propagate invalid configuration and watcher errors;
  do not substitute another file or silently accept an invalid reload.
  Implemented2026-11-02: explicit enable/debounce/directory limits, local native
  directory notifications and exact source comparison through the same reload
  owner. Armed snapshots, candidate/retired handles, archived activation and
  close/minimize/dialog deferral are covered. Both compiler graphs, native policy/
  lifetime tests and Runtime package fixtures pass; see
  [implementation and evidence](IMPLEMENTATION.md#configuration-watching-gap-11-implemented).
- [x] **GAP-12 MED / system light-dark themes:** explicitly configured light/dark
  theme choices and OS change handling, sharing the live-theme owner. Cover
  startup, system changes and reload; do not search for an unconfigured theme.
  Implemented2026-11-02: mutually exclusive fixed theme or explicit light/dark
  pair, both validated/archived; native app preference and coalesced GUI settings
  notifications select committed recipes through the existing resource owner.
  OS events clone retained fonts, defer during borrowed UI/composition/minimize
  and preserve candidates on admission refusal. Both compiler graphs, formal
  native window/archive/detach regressions and packages pass. OS settings were
  not modified by tests; see
  [implementation and evidence](IMPLEMENTATION.md#system-lightdark-theme-selection-gap-12-implemented).
- [ ] **GAP-13 MED / window appearance:** explicit opacity, supported native blur
  and window-decoration settings, with platform capability/error semantics.
  Background photos remain a separate feature from terminal Kitty images.
  In progress2026-11-02: private Win32 backdrop capability/application adapter
  and native lifetime tests (5 cases/124 assertions per compiler) implemented;
  renderer default-background alpha/native-output conversion passes6 cases/256
  assertions per compiler and focused regressions. Real desktop composition
  fails a visibility guard due to an occluding window; it is not a passing gate
  or proof of a GPU defect. Application integration now exposes LIVE `[window]`
  opacity/blur/decorations, owns native/resource publication and compositor/DPI
  reentry, and preserves settings through archive restore/detach. Native appearance
 7 cases/273 assertions per ABI, configuration validation and related regressions
  pass; daily INI keeps opaque/decorated defaults. Controlled desktop alpha/blur
  and physical keyboard/mixed-DPI acceptance remain open, so this item stays unchecked. See
  [design and evidence](IMPLEMENTATION.md#window-appearance-gap-13-in-progress).
- [ ] **GAP-14 MED / quick terminal and global bindings:** configurable show/hide
  terminal and native global hotkeys, with focus, registration conflicts and
  multi-window ownership/teardown coverage.
  In progress2026-11-02: STARTUP `[quick_terminal]` toggle/show/hide keys now use
  strict shared grammar and process-owned native registration. Window targeting,
  pending-intent folding, native-pump routing, source replay/restore agreement,
  teardown and startup conflict diagnostics are implemented. Defaults disable
  all keys. Native foundation11/288 per ABI; application9/361 per ABI passes
  three consecutive runs, with adjacent native regressions and packages passing.
  Caret cleanup now uses actual OS ownership; query/destruction errors propagate.
  Physical global-key/focus acceptance remains open,
  so the item stays unchecked. See
  [contract and evidence](IMPLEMENTATION.md#global-quick-terminal-bindings-gap-14-in-progress).
- [ ] **GAP-15 MED / notifications and progress:** command-finished/native desktop
  notifications and taskbar progress, with protocol/shell-event routing back to
  the originating live session. Cover stale sessions, activation and cleanup.
  Implemented2026-11-02: OSC9;4 Session metadata, required backend query, live
  window policy and native taskbar publication. Both complete compiler graphs,
  focused16-CTest selections, real ConPTY five-state exchange, native shell-ready
  window/tab/split/detach/close tests and current release packages pass. Native
  adapter13 cases additionally cover failing calls concurrent with cancellation;
  explicit false policy survives archive roundtrip. Physical taskbar appearance
  acceptance remains open,
  so the checkbox stays unchecked. See
  [ownership and evidence](IMPLEMENTATION.md#taskbar-progress-gap-15-in-progress).
  Desktop/command-finished notifications implemented2026-11-03: explicit startup
  policy, OSC9/777 plus timed OSC133 C->D, preallocated64KiB/31-entry Session
  queues, native balloon and identity-based activation. Both builds, protocol11
  cases, queue5, real ConPTY2, native owner2 and actual-window3 cases pass, along
  with neighboring IO/archive/startup/quick/detach/restore and package checks.
  Physical display/human click/focus and real Explorer/IPC fault acceptance remain
  unverified; the checkbox stays unchecked. See
  [notification ownership/evidence](IMPLEMENTATION.md#desktop-notifications-gap-15-in-progress).
- [ ] **GAP-16 MED / Explorer drop:** paste dropped file paths through the existing
  input owner, with explicit quoting/paste semantics, Unicode/multiple files,
  active-session changes and input-capacity failure coverage.
  Implemented2026-11-03: startup-only window.drop_quoting, bounded Unicode HDROP
  ownership, explicit cmd/powershell/posix/raw formatting, supplied-text paste
  through the existing action chain, original-Session checks and whole-batch
  capacity refusal. Daily/example select cmd. Both complete compiler graphs
  pass; MSVC14 related CTests pass and matching GNU selections pass after the
  new ConPTY fixture explicitly selected ReadConsoleW. Real window cases2/56
  verify Chinese/emoji, bracketed/plain paste, IME/capacity/malformed refusal and
  tab-switch cancellation. Physical Explorer mouse-drop acceptance remains
  unperformed, so the checkbox stays open. Legacy ReadFile emoji conversion is
  tracked separately below, not claimed fixed by the Unicode API test.
  See [ownership and evidence](IMPLEMENTATION.md#explorer-file-drop-gap-16-in-progress).

Already tracked work keeps its checkbox/evidence at the linked owning entry;
do not create a second independently maintained completion state here:

| Tracking ID | Impact / kind | Owning work and completion condition |
| --- | --- | --- |
| GAP-17 | MED / engineering goal | [CPU storage admission](#gpu-logical-storage-quota-2026-11-01): finish SVG tstr/Map/Base64, opaque dependency and remaining platform allocation domains before exposing a complete CPU quota. Kitty/OSC52 decoded Base64 storage is now selected; count/GPU quotas already exist. This is not a claim that either competitor provides the same hard CPU quota. |
| GAP-18 | MED / implementation | [Other platform implementations](#architecture-redesign-user-approved-order-no-compatibility-layers): Linux/macOS window, PTY, input/IME, font discovery and build/package/test paths. Portable core interfaces alone do not complete a platform. |
| GAP-19 | MED / compatibility and acceptance | [Kitty compatibility and desktop acceptance](#acceptance-and-measurement-work): preserve the implemented image/animation/placeholder/media features; enumerate remaining protocol restrictions and close real native-window/photo acceptance. Full-protocol compatibility is not established by the existing subset tests. |
| GAP-20 | MED / persistence and acceptance | [Persisted sessions](#tracked-extensions): broader filesystem publication and crash/power-loss acceptance remain open. Existing restore starts new shells with archived layout/text; keeping original processes alive is outside the confirmed scope. |
| GAP-21 | HIGH/MED / unresolved observations | [Stability observations](#unresolved-observations-cause-not-established): split exit1, title/reload readiness, native Save as and ConPTY-height observations retain their separate evidence/root-cause status. A successful rerun or the repaired test-output tail does not close them. |
| GAP-22 | MED / qualification and measurement | [Acceptance work](#acceptance-and-measurement-work) and [release qualification](#remaining-implementation-work): physical IME/unlocked desktop, clean-machine runtime, VT conformance, coverage-guided fuzzing, sanitizers and measured allocation/resize/render performance. No unmeasured speed ranking or completion percentage. |

SVG extensions, SVG GPU zero-draw acceptance, NVIDIA/CNG/TDR and GPU OOM
investigation remain in their existing [remaining work](#remaining-implementation-work)
and [deferred graphics](#deferred-graphics-investigation-after-missing-features-per-user)
entries, after the current user priorities. Their causes are not established by
this comparison.

Comparison references (reviewed2026-11-02):
[Ghostty features](https://ghostty.org/docs/features),
[Ghostty shell integration](https://ghostty.org/docs/features/shell-integration),
[Ghostty font options](https://ghostty.org/docs/config/reference#font-family),
[Ghostty1.4 Kitty completion claim](https://ghostty.org/docs/install/release-notes/1-4-0),
[Alacritty configuration](https://alacritty.org/config-alacritty.html),
[Alacritty Vi/hints features](https://github.com/alacritty/alacritty/blob/master/docs/features.md),
[Alacritty control-sequence support](https://github.com/alacritty/alacritty/blob/master/extra/man/alacritty-escapes.7.scd).
Ghostty upstream and the separately maintained Windows port are distinct
baselines; the local Windows-port README was inspected at119b9270c. Its feature
claims do not certify upstream/port parity or ClearTTY behavior. Recheck upstream
references when implementing; this inventory does not compare three benchmarked
binaries or guarantee competitors have no defects.

## Latest user-requested features (2026-11-02)

Current focus is configuration, font coverage, stability and resource management.
Further SVG extensions and graphics diagnosis are deferred by user instruction.

- [x] Native Kitty source scratch now uses the Session's explicit allocator:
  UTF-16 names, same-handle normalized paths and temporary-directory admission.
  All scratch retires at exact original sizes before result publication;
  per-point OOM/capacity rejection leaves temporary sources intact. Exact overlap
  peaks, one-byte-under admission, descriptor retirement, late native errors and
  actual TermIO source-port propagation have formal coverage. Returned tstr and
  other unconverted allocation domains still prevent a complete CPU quota.

- [x] Native test report completion: one explicit TinyTest entry point flushes
  stdout/stderr before process teardown and rejects stream errors without
  replacing the streams or losing existing failure codes. Per-selection JUnit
  files preserve independent startup/tab/interaction/keyboard/Session/detach/
  profile/workspace evidence. A detached job-owned process fixture covers text,
  TAP, assertion/argument failures and unwritable stdout/stderr. The original
  MSVC Session reproduction produced all19 JUnit cases even while its stdout
  tail was absent; final native selections on both compilers have complete
  summaries. Both full graphs build; GNU9/9, MSVC focused Session plus disjoint
  remaining selections pass. The runner regression itself passes6/78 per ABI.
  Later module/driver teardown and historical runs remain separate observations.

- [x] Ship `cleartty-config --config FILE --dpi N [--text TEXT]`: headless
  INI/include/theme/profile/keybinding and font-construction validation, shared
  with native startup. Prints configured limits and exact whole-grapheme nominal
  font selection; exit0 valid,1 error,2 uncovered text. Bounded Unicode input,
  native console/UTF-8 redirected output, explicit source paths and no child shell.
  Original-allocator rollback and independent constructed-font lifetime have
  fault coverage. Runtime archives include the tool and verify it without the
  SDK/vcpkg PATH. Daily96-DPI check confirms A uses FiraCode Nerd Font and 中文
  uses configured SimSun. Full CPU allocation admission remains open.
- [x] Fix the portable minimal INI example to include the required explicit GPU
  storage quota, matching the main/example INIs and shared schema admission.

- [x] SVG2 omitted ellipse rx/ry now use auto and copy the opposite used radius;
  both auto/explicit zero stay empty. Used percentages, CSS precedence and nested
  viewports share the existing bounded geometry path; explicit numeric paths
  remain cached. Negative/invalid values keep the strict error policy.
- [x] SVG embedded PNG/JPEG omitted width/height now use decoded intrinsic sizing
  and aspect ratio, matching explicit auto. Explicit sizes clear auto correctly;
  zero stays empty. Strict URI/decoder/work/allocator limits remain in force.
  Authored explicit-size counterparts cover public font/cache and GPU paths.

- [x] Process-wide GPU logical storage quota: required startup INI limit, shared
  atomic admission, all GL buffer/texture allocations, old+new replacement peaks
  and exact teardown release. Daily/example INIs explicitly select1GiB. Details
  and remaining CPU ownership work are in the GPU quota section below.
- [x] SVG selected storage: fixed owner/palette, Expat/zlib, decompressed XML,
  image pixels and floating-point mask/region/tile/paint/output buffers now use
  the parent font allocator. Precise allocation errors and old+candidate peaks,
  independent raster destruction and constructor rollback have fault coverage.
  This advances resource accounting; aggregate CPU quota remains unfinished.
- [x] Headless VT mutation/chunking-equivalence regression: ten authored seeds
  plus1000 deterministic mutations each; compare semantic graphemes, links,
  colors, transcript, cursor/history and reply/title output, with storage/state
  invariants. Both native compilers run it through TinyTest/CTest; no libFuzzer
  runtime or coverage-guided claim.

- [x] Complete Windows/Vi/Emacs/Tmux terminal-management key presets through
  app.keybinds, strict two-stroke prefixes and explicit literal-prefix sending.
  Spatial pane focus, zoom-aware navigation, repeat/key-up/IME handling,
  reflected action/archive admission and portable installation. Daily selection
  unchanged. Both builds, preset regressions and final native/package checks
  pass; separate split pixel-acceptance failures remain recorded in HANDOFF.

- [x] Explicit font.fallback_families coverage chain, primary Nerd Font plus
  configured CJK families. Whole-grapheme first-face selection, primary grid,
  per-face atlases/combined paint tape, independent retained clones and strict load errors.
  Root explicitly selects SimSun; portable example explicitly none. No automatic
  system fallback. FreeType2.13.3 hash allocation/rollback overlay fixes the BDF
  OOM destructor defect exposed by per-allocation tests. Both compiler builds,
  broad90/90, native lifecycle and portable packages pass; evidence in HANDOFF.
- [x] Explicit complete themes: dark, Solarized Dark/Light, OneDark, Nord,
  Dracula and Gruvbox Dark; pinned upstream provenance and license.
- [x] Required panes_per_tab_max1..32, root/example16; split/availability and
  restore preflight check before child creation. Actual-count render metadata;
  workspace format4, no old-format decoder. Nine real Sessions in one tab tested.
- [x] Shipped cleartty-icat PNG/JPEG sender, existing decoder/Salts Base64,
  bounded chunks, Unicode paths and explicit cell extents. Native ConPTY tests
  cover console reservation and raw streaming. Physical photo/GPU acceptance open.

## Architecture redesign (user-approved order, no compatibility layers)

- [x] One configuration schema: existing functional settings, application launch
  and keybinding entry, colors/cursor and explicit update policies. Resource
  settings are designed here and exposed only with an enforcing owner in step3.
  Schema declaration/defaults/ranges/reload policy and main INI startup/key-file
  selection are now implemented. Cursor shape/reset policy and live blink
  timing and initial foreground/background/selection colors are wired. ANSI
  palette/cursor paint and profile metadata now share their respective bounded
  schemas. Resource units/admission/release are specified in IMPLEMENTATION;
  quota keys remain unaccepted until step3. Focused7, native/package8 and final
  non-e2e63 CTests pass, including dedicated cursor pixel readback.
- [x] Platform-neutral Workspace/Session controllers and explicit native ports.
  Workspace capture now runs in Control through a CMeta source port; Win32
  supplies native views/path resolution and bounded pane transcripts. Partial
  ownership/expired views/byte bounds are covered by a platform-free fixture.
  Runtime pane topology/focus/zoom now also belongs to Control; Win32 bindings,
  split admission, navigation, resize, close, detach and restore consume that
  value. Removed the duplicated per-tab focused TermIO pointer. Strict graph
  admission is shared with persistence. Formal tests cover sparse slots, atomic
  rejection and native worker ACK lifetimes; current results are in HANDOFF.
  Restore scheduling now also runs in Control through a CMeta native target:
  initialize all config/font owners, prepare actual surfaces, preflight every
  hidden/focused archive, launch sessions, activate workers, then publish/focus.
  Native adapters retain component-owned partial cleanup; there is no second
  restore driver. Save scheduling now runs in Control through a CMeta writer:
  resolve/capture/encode, prepare with strict previous-checkpoint validation,
  retire encoded bytes, commit and release once. Only confirmed durable success
  returns a saved path; unknown outcomes remain errors. Native TxF/picker and
  transaction diagnostics stay in the adapter. Window-local tab count, selected
  position, cycling/removal/reorder policy and monotonic ID allocation now belong
  to Control. Win32 publishes the complete model/native owner bundle at worker
  ACK; detach transfers both windows' owners before post-ACK callbacks. Existing
  array bounds remain native capacity inputs. Control Session now uniquely owns
  each native IO through an admitted CMeta create/close/poll backend; slots hold
  Sessions and active/render IO pointers only borrow. Shared launch options
  replace old duplicate request types. Partial constructor failure and all close/
  restore/shutdown paths use one destructor; backend providers outlive owners.
  Process phase/first error/exit code and open/run/collect/shutdown scheduling
  now also belong to Control through an admitted CMeta process backend. Every
  window is fenced before any close; callback-initiated process close defers
  owner release until dispatch returns, with an explicit native queue wake for
  sent callbacks inside GetMessage. Native fixed inventory, HWND operations and
  per-window implementation remain in Win32. Session now also mediates title,
  history/dimensions, transcript export, input modes, scroll, queued input/paste
  and focus reports through the original backend. Text-to-live-before-enqueue
  and focus negotiation policy moved to Control; no terminal-state mirror or
  extra queue. Selection/search now use a separate required borrowed CMeta facet
  admitted before child creation and retained with the original provider. Control
  owns window-local find restart/query ownership; active-Session changes reset it
  at the original post-ACK point, with no extra query copy. Selection/drag/clear/
  copy and literal/regex calls also route through Session. Clipboard/capture/
  scrollbar ordering stays native. Link and IME now use their own required
  provider-owned facets, also admitted before child creation. Control checks
  click generation/exact target and moves independent opening owners; it owns
  link lists/source borrows and stale-list preparation. Preedit/cursor operations
  use Session while IMM, candidate/caret windows and result action-chain dispatch
  stay native. Session interaction/admission has a dedicated native test suite;
  startup, tab topology and input/menu scenarios now run in separately filtered
  CTests sharing the same native fixture/binary and retaining30s per-test limits.
  Render now owns a portable scene through a required four-method CMeta source
  port: source sizing, pane snapshot preparation and composition, grapheme/image
  ownership and cursor/deadline projection. Win32 uses this implementation; its
  old duplicate algorithms are removed. Render pipeline now also owns the active
  backend table, CPU snapshot/row/glyph caches, single-entry/exit obligations and
  typed reconfiguration admission/execution. Win32 publishes one complete copied
  change value into the existing slot; cache/backend transition ordering lives in
  Render, while ACK and verified join still protect all dependency borrows.
  Frame prepare/present and relative idle/image/dynamic deadline merging now also
  run in Render. Native consumes force after prepare and publishes frame counts
  before the deadline query. Pending frame work is consumed once, without a new
  allocation or queue. Oversized successful row counts fail before cache/copy/
  upload. Frame21/267, Pipeline15/228, Scene12/209 and native worker42/638 finish
  with runner summaries. Window Session-exit supervision now runs in Control
  through a required four-method CMeta inventory/poll/remove/close port. It holds
  no Session/IO borrow across callbacks, restarts after compaction, checks strict
  ownership decrease, guards reentry and preserves the last32-bit child code.
  Native close-post failures propagate. Reaper24/721 and focused6 pass; three new
  native cases (failed post, exited tab, exited pane/final code) have explicit OK
  completion. Window first failure/effective exit/fence/close progress now also
  belong to Control. A required seven-method port reports failure, requests closure
  and orders UI quiescence, renderer join, Session release, graphics/font release
  and surface destruction. Cleanup failure stops later stages; unsafe native void
  close aborts. Completed close is idempotent, and latched failure still exits1.
  The old native state fields/cleanup driver are removed; stopped windows deny
  application work while native destruction messages remain enabled. Closure
  during construction fences first and waits for constructor borrows; process-wide
  shutdown also waits for its enclosing callback to return. Window17/691 and
  focused7 pass; four new native closure/post-failure/construction cases have
  explicit OK.
  Non-e2e75 pass; native/package10 report exit0 with the open runner-tail limit
  below. Controller request/ACK policy now belongs to Render through a required
  five-method CMeta publish/wake/cancel/wait/quiesce port. One committed source/
  layout fact replaces the native duplicate fields. Wake errors cannot disappear
  behind successful ACKs; taken requests and failed completion/ACKs join before
  returning, while only untaken requests may cancel. Quiescence wakes old and
  candidate wait sources after fencing, including a switch committed before an
  ACK transport failure. Portable Request20/445 and real worker42/638 finish with
  runner summaries; four new real worker source/layout fault cases explicitly
  complete. Focused5 and final non-e2e76 pass; native/package10 report exit0
  (native runner-tail limit remains). Worker startup/ready/frame/request/error/
  finish ordering and stop fence/wake/join/retire policy now also live in Render,
  through required ten-method worker and four-method stop ports. Ready/ACK/frame
  notification failures are checked. Waiters observe event plus worker handle;
  exit publishes outcomes after backend leave without retrying event signals.
  Normal exit stays joinable, while STOPPING remains controller-owned. Portable
  Worker28/599 and native worker42/638 have full summaries; three new native cases
  exercise actual SetEvent failure on owned waitable semaphores. Focused6 and final
  non-e2e77 pass; native/package10 report exit0 with the runner-tail limit. Frame
  barrier comparisons, one checked monotonic deadline and redraw admission now
  also run in Render through separate required three-method ports. Completed
  observed frames win over later failure/stop; notification wakes re-observe
  without resetting the budget. Clock/deadline errors fail; infinite waits read
  no clock. Redraw rejects recorded error before native stopped publication and
  commits its frame output only after successful wake. Barrier32/307 and native
  worker42/638 have full summaries; new native stopped-barrier/error-admission
  cases explicitly complete. Focused7 and final non-e2e78 pass; native/package10
  report exit0 with the same runner-tail limit. Application bootstrap now runs
  in Control through a required seven-method port around the existing Component/
  Process owners. It releases startup inputs after activation/rollback, reports
  startup error or runs, stops before storage release, and commits loop exit only
  after cleanup; original Process failure still wins. ACTIVE graph disposal checks
  stop; rolled-back/unactivated graphs are freed without invalid second stop.
  Void destroy terminates on unsafe stop failure. Bootstrap19/748 and focused5
  have complete summaries; three new actual native startup/rollback/partial-input
  cases explicitly complete. Final non-e2e79 pass; native/package10 report exit0
  with the runner-tail limit. Source review confirms Control/Render and their
  lifecycle ports keep Win32 synchronization behind adapters. Step2 structural
  separation is complete for the current Win32 implementation. Other native ports,
  sanitizer/device qualification and the unresolved observations remain separate
  tasks; OS clocks/events/waits stay native.
- [ ] Stable dynamic registries and application-wide CPU/GPU/session/thread
  resource accounting; remove fixed product counts from native resource headers.
  First slice complete: CSTL allocator-bound process window registry replaces the
  hardcoded eight-window array. Explicit limits.windows_max is required at native
  application admission, positive uint64 and startup-only; no default or auto-grow.
  Fixed allocated slot capacity follows that configured limit and preserves the
  Process inventory contract. Scoped stable IDs reject stale/cross-owner tokens;
  initial open/detach/restore reserve before constructing. Process finish retires
  bindings only after native teardown and cancels unused restore reservations.
  Capture revalidates tokens before owner access. Registry12/497, Config24/618,
  Source42/566 and focused9 have complete summaries. New native missing-quota,
  nine-slot reservation and restore-constructor-close cases explicitly complete.
  Final non-e2e80 pass; native/package10 report exit0 with the known runner-tail
  limit. Tab/session registries, aggregate thread/CPU/GPU accounting and remaining
  representation/product bounds (including current8-window workspace files) remain.
  Second slice complete: required limits.sessions_max now accounts for all live,
  closing and pending Sessions across windows through the Control Session owner.
  Tab/split creates reserve before PTY construction; detach transfers the existing
  charge. Restore reserves all saved panes before fonts/surfaces/children; partial
  failure closes live owners before cancelling unused units. No default, eviction
  or automatic growth. Removed GTY_MAX_SESSIONS and its eight-per-window runtime
  cap; native nine-Session, full-quota detach and exact/over-quota restore cases
  explicitly complete. Session36/1688, Config26/641, Source52/726 summaries pass.
  Third slice: window-local tab bindings now use allocator-bound CSTL Vec
  snapshots, with scoped monotonic IDs and ownership publication at render ACK.
  Required process-wide limits.tabs_max bounds live/closing/pending tabs; whole
  tab detach moves its lease, pane detach acquires a new tab unit, and restore
  reserves the complete tab/Session plan before native preparation. Counts share
  the extracted GUI-only count-budget/lease primitive with Sessions, without a
  second quota algorithm. Removed GTY_MAX_TABS; actual extents allocate on demand,
  with checked Win32/ID/byte representation bounds and no full-limit preallocation.
  Ten-tab creation/reorder/close/reuse, all candidate allocator failure points,
  full-quota detach and exact/over-quota/mismatched restore have native coverage.
  windows_max/sessions_max/tabs_max/runtime_threads_max/panes_per_tab_max/gpu_storage_bytes_max are accepted; the CPU byte key still rejects.
  Fourth slice: snapshots/capture inventories/restore plans now use bounded
  actual-count CSTL storage too. Removed workspace eight-window/eight-tab/
  eight-Session representation caps. File bytes and graph metadata each retain
  an explicit256MiB bound; capture accounts for complete wire payloads as it
  copies, and decode rejects impossible counts before allocation. Format2's wire
  layout is unchanged, without a legacy parser/migration. Portable9-window/
  10-tab-per-window capture/codec/restore and deterministic metadata allocation
  failure paths have formal coverage. Current native evidence is in HANDOFF.
  Fifth slice: process-owned Session ID registry follows actual constructors,
  using allocator-bound CSTL storage and the existing Session count budget.
  Scoped monotonic IDs survive reorder/detach; pending/closing/stale/foreign
  identities reject. Metadata admits before child construction; destroy hides
  lookup before close and removes registration after the backend joins. Native
  delayed hyperlink previews now retain tokens and resolve each timer read.
  Deterministic allocation failures, full uint64 quota/ID exhaustion, compaction,
  publication/close boundaries and native moves have formal coverage.
  Sixth slice: process tab identities use address-stable Control registrations
  owning existing tab leases. Candidate Vecs borrow until ACK; atomic native
  publication hides removals and rebinds both windows before callbacks. Whole-tab
  detach retains identity; pane detach constructs a new one. Index returns
  window-token/local-ID locations; rename dialogs retain process tokens. Tabs
  and Sessions share one private bounded sorted-ID storage engine, with typed
  ownership contracts.
  Seventh slice: required runtime_threads_max uses the same process count ledger,
  with GUI/render single-unit leases and backend-declared multi-unit Session
  worker leases. Startup/restore reserve complete plans before native resources;
  join/close precedes release. Last whole-tab detach joins then transfers its
  render credit; retaining the source worker requires an extra credit. Native
  exact/over/missing/overflow, close-order and restore/detach cases are covered.
  Eighth slice: Render State/Scene/Pipeline/native-worker constructors now require
  a copied explicit CSTL allocator. Selected allocation covers worker metadata,
  snapshot cell/dirty arrays and fixed row/frame caches, including pane snapshots.
  Actual private allocation extents drive release. Replacement charges both old
  and candidate caches until commit; failure frees partial candidates and fences
  execution without retry. Process metadata and these render allocations share
  a Salts atomic requested-byte tracker, alive until every worker joins and all
  selected owners release. Fault-point, overlap, exact-release and concurrent
  allocation tests cover this boundary. No INI/archive or installed-file change.
  Ninth slice: grapheme stores require an explicit copied allocator; fixed-block
  creation propagates selected failures and destruction releases through its own
  allocator. Copy/clear/import do not allocate or transfer allocator ownership.
  Render and per-pane snapshots now charge these blocks, including old+candidate
  overlap. The subsequent Screen slice extends the original ordinary-heap
  Screen selection. Text/metadata/handles/capacity and INI/archive formats
  are unchanged; allocator lifetime and expanded fault points have formal tests.
  Tenth slice: Screen/Terminal constructors explicitly select all live/bank/
  dirty/token/row-state/history arrays and grapheme blocks; private exact extents
  survive bank swaps/reset. Session and native TermIO metadata, transcript scratch
  and IME metadata/workspaces use the same copied allocator. Backend create takes
  an explicit runtime allocator; app construction uses the process tracker.
  Resize charges old+candidate Screens until commit; construction failure occurs
  before ConPTY resize. Join/close precedes final selected release. Standalone
  workspace transcript validation initially selected ordinary heap storage;
  the thirteenth slice below replaces that internal choice.
  No allocator in configuration/options, legacy overload, fallback or INI/archive
  change. Fault-point, overlap, allocator-copy and teardown tests cover the path.
  Eleventh slice: image stores/shared budgets, animations, pixel metadata and RGBA
  outputs use copied selected allocators. Snapshots/clones retain original pixel
  and budget ownership without duplicate charges; clone metadata uses destination
  allocation. Final reference release frees original extents, including after
  source Screen destruction/on another thread. PNG/JPEG/raw output is adopted
  directly; hyperlink table metadata is selected too. URI/staging tstr and
  codec/vendor scratch remain outside coverage. No allocator override, recovery,
  extra pixel copy or public byte-quota key. Fault/clone/retention tests cover it.
  Twelfth slice: PTY metadata, UTF-16 command/directory conversion and native
  attribute-list storage use explicit copied allocation with exact original
  extents. TermIO forwards its process allocator. Both aligned SPSC controls live
  in a fixed two-element CSTL allocator-bound owner, frozen before publication
  and destroyed after both IO workers join. Ring preparation precedes child
  launch; selected errors propagate without retry. Scratch releases on return;
  native/ring ownership remains charged through close/join. Fault-point, alignment,
  stable-pointer/IO, copied-allocator and scratch-vs-retained tests cover it.
  Thirteenth slice: workspace create/decode/capture/save require an explicit copied
  allocator. Graph topology, transcript validation/encode scratch, restore plan
  and native-grid reflow follow it. Synchronous native saves charge the process
  ledger, including previous-file decoding during prepare. Independent/bootstrap
  graphs explicitly select heap because they can outlive that ledger; no implicit
  constructor or alternate allocator shim remains. Exact-allocation, per-fault
  OOM/capacity, measured peak admission, partial native preparation and writer
  publication tests cover these boundaries.
  Fourteenth slice: PNG/zlib official memory callbacks use invocation-owned
  selected allocators with exact aligned-prefix extents and the existing48MiB
  scratch domain. Expanded Kitty source, PNG metadata/rows/palette indices and
  project-owned JPEG metadata/jump state also charge the selected allocator.
  Mutable PNG cleanup/status lives in the heap owner across longjmp; TLS shared
  counters/status and codec malloc/calloc paths are removed. Only output pixels
  survive return. Per-point OOM/capacity, exact peak, malformed-data cleanup and
  nested success/error isolation tests cover the path.
  Fifteenth slice: Win32 staged replacement/checkpoint preparation require an
  explicit copied allocator for UTF-16 path scratch, security descriptors and
  checkpoint metadata. Original extents survive Windows length out-parameters.
  Native Save selects the process ledger, retaining metadata until checkpoint
  retirement/destroy; replacement scratch frees on return, including own staging
  cleanup after allocation rejection. Per-point OOM/capacity, target preservation,
  exact peak, native/validation failure and copied-allocator lifetime tests cover
  existing/new targets without changing publication or ACL semantics.
  Sixteenth slice: file read/source helpers explicitly select bounded UTF-16
  path/canonical scratch and forward the same allocator into nested physical-ID
  reads. Exact extents release before result publication. Config readers require
  an explicit allocator context; live reload uses the process ledger for config
  and keys, while bootstrap/font discovery/independent consumers explicitly select
  heap. File payload/source text still use independently owned tstr storage.
  Per-point faults, exact peaks, late failures, long-path admission, unchanged
  outputs and real process-config/key propagation are covered by formal tests.
  Seventeenth slice (implemented and verified with llvm-mingw/MSVC):
  font file/sized/family assets require explicit allocation.
  Native discovery uses the process ledger for file paths, opaque SFNT name
  tables and FreeType temporary blocks via its official memory API. Reuses the
  constructor adapter in one private header, preserving128MiB bounds and
  realloc overlap/old-block retention. Ignored library allocation failures remain
  sticky and stop admission. All selected discovery scratch releases on return.
  At this slice's boundary asset content/transport tstr, runtime font ownership
  and other font/vendor domains remained separate; constructor FT scratch still
  selected ordinary heap. Slices18..20 below extend that coverage. Per-point faults,
  exact peaks, realloc preservation and raw font-output regressions cover it.
  Previously blocked direct-loader fixtures now prepare the process owner.
  Independent llvm-mingw23.1.4 and user-selected VS2022/MSVC14.44 graphs build
  with strict warnings. Each passes focused19/19, broad88/88, native startup/
  detach/profile/workspace4/4 and portable-package2/2. Matching pinned Salts
  SDK formal tests pass6/6 per compiler. Actual Praktor full builds also pass.
  The supplied Visual Studio path selects VS2022. Existing
  Msvc-Release output, user INIs and windows-release installation are preserved.
  Eighteenth slice: create/configured-create/clone require a copied explicit
  allocator. Font handles, retained immutable metadata, copied source bytes,
  atlas, glyph records and paint programs now follow it, as does the existing
  FreeType adapter. Native factories and detach clones select the process
  ledger. Shared payload charges remain with their original allocator until the
  last clone retires; each clone charges only its handle independently. No
  implicit constructor or legacy alias. Per-point failures, exact peaks,
  independent clone allocators and original-before-clone destruction are tested.
  Nineteenth slice: font-transport gzip/bzip2 callbacks, the32KiB counting
  window and LZW dictionaries select the same explicit allocator. Decoder
  scratch retires on return, first allocation error stops further admission,
  and failure preserves existing output. Returned decoded tstr remains an
  independent allocation domain. All three codecs have per-point OOM/capacity,
  exact-peak, missing-allocator and output-lifetime tests.
  Twentieth slice: COLRv1 paint plans, RGBA planes and clip masks now use
  selected exact-size allocation. Constructor forwarding shares FreeType's
  first-error state without another counter. Only successful pixels transfer
  through a copied descriptor; plan/masks retire before return and pixels after
  atlas copying. Allocation refusals, exact overlap peaks, empty/error graphs
  and face-before-pixel retirement have formal coverage. SVG remains separate.
  Slices18..20 validation: BOTH full Praktor/compiler graphs pass; each selected
  profile passes focused font5/5, broad non-e2e88/88, native startup/Session/
  detach/profile/workspace5/5 and package2/2. COLRv1197, Source230, Bitmap8588,
  Discovery25 and Raster18 cases pass per compiler. Package extraction/dependency
  closure/startup pass; existing user INIs/installations are unchanged. Raw GL
  investigation, sanitizers, other OS and clean-machine qualification remain open.
  Twenty-first slice: SVG root geometry workspace/palette, Expat/zlib callbacks,
  decompressed XML, image pixel decoding and all coverage/mask/region/tile/paint
  storage now follow the parent's explicit allocator. Prepared parser growth
  accounts for old+candidate blocks; outputs carry a copied allocator/exact size
  and can retire after the SVG owner. Native builders share FreeType's first
  failure state. Ten allocation tests cover OOM/capacity at every selected fault
  in compressed/uncompressed vector and embedded-PNG paths, exact peaks, scope
  independence and parent-font forwarding. No new quota key/default heap/retry.
  Twenty-second slice: native Kitty file/temp/shared-memory UTF-16 name and
  canonical-path scratch selects the TermIO allocator. A required synchronous
  callback context supplies a copied descriptor; independent callers select
  heap explicitly. Original extents and old+candidate overlap retire before
  result publication. Exact peaks, per-allocation OOM/capacity, temporary-source
  preservation, late errors and callback/owner lifetime have formal coverage.
  File content/mapped result tstr remains independently owned. No new INI key,
  alternate allocator, protocol behavior or graphics feature.
  Twenty-third slice: native GUI profile-preview UTF16, Session-launch/workspace
  path conversion and canonicalization, and the64KiB Save as path buffer select
  the process allocator. Original extents and overlapping path peak are retained
  through synchronous native borrows and retire on every completion/error path.
  Both compiler graphs pass;13 new startup cases verify per-point OOM/capacity,
  exact-bound/one-byte-short admission, unchanged output/control and pre-dialog
  refusal. Actual native Save as accept/cancel, captures/restores, Session,
  profile/detach and drop-window regressions pass. Returned tstr, IME result and
  error-dialog scratch remain separate; no complete CPU quota or new key is
  claimed. See [protocol/evidence](IMPLEMENTATION.md#native-gui-scratch-ownership-and-console-input-qualification-2026-11-03).
  Twenty-fourth slice: required copied renderer CPU allocator covers metadata,
  all atlas planes, paint tape, grid/resize and context-entry CPU scratch. Native
  creation/reload forwards the process allocator. Metadata retains its original
  owner while successful updates move the candidate buffer descriptor/extents;
  independently allocated candidates remain valid after their handle retires.
  Both full graphs and matching11 relevant CTest selections pass, including
  CPU5/347 per-point/refusal/maximum-chain cases and native26/603 storage cases.
  GPU logical quotas and upload parameters are unchanged. The public config
  layout requires rebuilt callers and has no compatibility/default allocator.
  See [ownership and validation](IMPLEMENTATION.md#renderer-cpu-allocator-ownership-resource-slice24-2026-11-03).
  Twenty-fifth slice: constructor-only nominal/symbol font Maps now use existing
  allocator-owned CSTL Vec records, frozen once into immutable lookup slices.
  Concurrent clones never enter the single-threaded container API. Equal
  nominal aliases merge, conflicting glyphs fail before publication, and symbol
  aliases retain the last original insertion and both width variants. The
  retained FontData allocator owns storage through the last clone. Both full
  graphs and11 selected CTests per ABI pass, including5/65614 cache assertions,
  real-font allocation faults, concurrent clones, styles, coverage and reload.
  CRT sorting scratch remains opaque; this does not complete CPU accounting.
  See [ownership and validation](IMPLEMENTATION.md#frozen-font-cache-storage-resource-slice25-2026-11-03).
  Twenty-sixth slice: Win32 IME result UTF16 and diagnostic conversion select an
  explicit allocator and retain exact extents through synchronous native borrows.
  Runtime IME/save diagnostics use the process domain; bootstrap explicitly uses
  heap because configuration may fail before the process domain exists. Query,
  read, decode, allocation and native release failures preserve the first error
  and do not publish input. Both full graphs and11 relevant CTests per ABI pass;
  scratch22/168 and final startup64/1146 include exact limits, refusal/cleanup and
  a real MessageBoxW modal-borrow/process-counter case closed via WM_CLOSE.
  Physical IME and diagnostic-button acceptance are not claimed; returned tstr
  and bootstrap ownership still prevent complete CPU accounting.
  See [ownership and validation](IMPLEMENTATION.md#native-ime-and-diagnostic-scratch-resource-slice26-2026-11-03).
  Twenty-seventh slice: detached/restored dynamic window objects now use the
  process allocator with exact sizeof(gty_app) charges. Private adopt/reserve
  operations retain the existing batch-vs-local reservation ownership; refusal
  preserves OOM/CAPACITY and cancels only locally owned reservations. Closing
  HWNDs retains metadata until callback/worker drain and outer Control retirement.
  The initial stack owner stays independent. Both full graphs and9 relevant
  CTests per ABI pass, with final startup72/1289 (8 new fault/lifetime cases) and
  detach23/767 (actual HWND-close -> exact metadata retirement). Full CPU quota,
  retained strings/vendor/bootstrap domains and physical acceptance remain open.
  See [ownership and validation](IMPLEMENTATION.md#dynamic-native-window-owners-resource-slice27-2026-11-03).
  Twenty-eighth slice: immutable link snapshot URI payloads now borrow packed
  snapshot-owned bytes via vstr. Explicit selected CSTL byte storage accounts
  metadata, payload, growth overlap and all cleanup. Empty captures allocate no
  payload owner. Read-only views rebase before publication and survive Screen
  destruction while their allocator context remains alive. Public target.uri
  changes from tstr to vstr; all consumers rebuild, and independent producers
  use the explicit copy factory. Both full graphs,6 focused and7 native CTests
  per ABI pass; snapshot15/5395 includes9 new per-point fault/limit/lifetime cases.
  At this slice's boundary active hyperlink-table, opening and staging tstr
  remained unconverted; this
  completes captured URI storage, not aggregate CPU quota or physical acceptance.
  See [ownership and validation](IMPLEMENTATION.md#immutable-hyperlink-snapshot-storage-resource-slice28-2026-11-03).
  Twenty-ninth slice: active hyperlink URI metadata and exact immutable per-slot
  bytes now use the table's selected allocator. First admission, clone and GC
  prepare before commit; allocation refusal keeps the table, active handle and
  existing cells intact. Resize/reflow clone into independent destination owners.
  OSC8 now distinguishes protocol rejection from allocator refusal and propagates
  OOM/CAPACITY before following batch text. Existing malformed/full-slot rejection
  behavior is preserved. Both full graphs,13 core and7 native CTests pass per ABI;
  new allocation suite20/29138 verifies4095 slots, exact/short bounds, every
  selected refusal and source/destination retirement. Opening/staging/title,
  other retained strings/vendor/bootstrap domains still block full CPU quota.
  See [ownership and validation](IMPLEMENTATION.md#active-hyperlink-uri-ownership-resource-slice29-2026-11-03).
  Thirtieth slice: legacy PCF/FNT charset conversion explicitly selects the
  original allocator. PCF retains one stable decoder with a copied descriptor;
  FNT releases its temporary decoder before publishing the fixed scalar map.
  Unicode identity requires explicit admission but allocates no decoder. Private
  construction, container validation and native discovery forward their existing
  allocator. Both full graphs,7 focused and6 native CTests pass per ABI; charset
  163/10354 includes66 new ownership cases, and the new23/28835 constructor/
  discovery cases verify every selected OOM/CAPACITY point and exact/short bounds.
  Both runtime packages pass2/2. No public font API, configuration or mapping
  change; other retained/vendor domains still block complete CPU accounting.
  See [ownership and validation](IMPLEMENTATION.md#legacy-font-conversion-ownership-resource-slice30-2026-11-03).
  Thirty-first slice: the complete expanded gzip/bzip2/LZW binary font payload
  now selects its allocator, alongside the existing codec scratch. One exact
  length+1 allocation remains until its copied owner closes; plain input retains
  nothing. Failure preserves prior output and retires unpublished bytes. Font
  construction closes the source after copying into retained storage; native
  discovery explicitly copies to its existing public tstr asset, then closes the
  temporary owner. Both full graphs,7 focused and6 native CTests pass per ABI;
  source234/332238 and constructor/discovery41/41339 cover selected faults,
  exact limits and independent input/descriptor retirement. Both packages pass
  2/2. Retained asset/BDF and other text/opaque domains still need coverage.
  See [ownership and validation](IMPLEMENTATION.md#expanded-font-transport-storage-resource-slice31-2026-11-03).
  Thirty-second slice: BDF property records now use the selected CSTL Vec;
  the semantic scanner measures then materializes an exact immutable backend
  allocation. Preparation/admission/discovery share the explicit allocator and
  preserve face-before-buffer retirement. New grayscale allocation faults found
  a FreeType unpublished property-name leak; local overlay2.13.3#2 fixes rollback
  at its owner and preserves the original error. Both complete compiler graphs,
  8 focused and6 native CTests pass per ABI, plus2/2 package checks. New BDF
  owner24/2699 and expanded allocation65/81763 cover256-property bounds, every
  selected refusal and raw/compressed construction. Retained asset strings and
  other text/opaque domains remain open; no complete CPU quota is exposed.
  See [ownership and validation](IMPLEMENTATION.md#bdf-backend-storage-resource-slice32-2026-11-03).
  Thirty-third slice: retained native file/family asset bytes now use an explicit
  copied allocator and immutable vstr. Selected binary reads share existing
  same-handle path/EOF/close checks; compressed sources move decoded storage into
  assets directly. Exactly length+1 bytes survive until destroy. Public asset
  layout/bytes require rebuilt callers; settings/styles/tests use the new views
  with no legacy alias. Both full graphs,5 focused and6 native CTests pass per
  ABI, plus2/2 package checks. File44/1036, discovery50/4295 and allocation75/82083
  include new fault/limit/move/source-retirement cases; config check28/16428 and
  bitmap8588/1171312 pass. Text/config reads and other retained strings/vendor
  domains remain open; complete CPU quota is still unavailable.
  See [ownership and validation](IMPLEMENTATION.md#retained-native-font-assets-resource-slice33-2026-11-03).
  Thirty-fourth slice: ordinary Win32 reads now return one selected immutable
  file-result owner, replacing both the tstr return and separate raw-bytes API.
  Key files, workspace imports, the shipped Kitty sender, font discovery and
  package checks borrow through consumption and retire exact length+1 bytes.
  Both full graphs and7 focused CTests per ABI pass; file46/1108, watcher8/458,
  checkpoint18/438 and config check28/16428 include migrated lifetime/fault checks.
  Seven native selections per ABI are verified (GNU six passes plus corrected
  startup72/1307; MSVC7/7), including real cleartty-icat ConPTY transfers37/1074.
  Key-path AND content refusal preserve bindings and zero process charges.
  Packages2/2 pass per ABI. Canonical config-source reader/clone/replay/archive
  ownership and other retained strings remain open; full CPU quota unavailable.
  See [ownership and validation](IMPLEMENTATION.md#ordinary-native-file-result-ownership-resource-slice34-2026-11-03).
  Thirty-fifth slice: immutable configuration file path/text, canonical native
  source results and retained watch snapshots now use explicitly selected
  allocators. Clone/replay require an independent destination allocator; archive
  source decoding borrows wire views until that copy completes, without a format
  change. The initial window retires its config source before the process CPU
  domain ends; dynamic windows retain source bytes until outer Control collects
  their binding. No implicit allocator or compatibility alias. File-owner
  faults/lifetimes and atomic watch refresh now have formal allocation coverage.
  Both full compiler graphs,13 distinct focused CTests and6 native selections
  per ABI are verified; runtime packages2/2 pass per ABI. File owner16/344,
  native file46/1148 and watcher12/21377 include selected refusal/peak/retirement.
  Decoded values/profiles/hints, source headers and diagnostics remain open.
  See [ownership and validation](IMPLEMENTATION.md#immutable-configuration-file-ownership-resource-slice35-2026-11-03).
  Thirty-sixth slice: gty_config_load now requires an explicit source allocator.
  Opaque source headers, immutable decoded fields, profile/hint IDs and values,
  theme-selection copies and lexer scratch use it; clone/replay select the same
  independent destination for the full parse. Includes borrow admitted names
  through synchronous recursion; each child has separate selected lexer scratch.
  Replacement prepares before releasing the old field. Config/source outputs
  remain atomic on every selected refusal. The new storage suite covers main,
  fixed-theme and dual-theme composition, every OOM/CAPACITY point, exact/short
  peaks and independent source/destination retirement. Diagnostics and transient
  vendor compilation remain separate; a complete CPU quota is still unavailable.
  Both full compiler graphs,12 focused CTests,6 native selections and2 runtime
  package checks pass per ABI. New storage31/7753 and expanded file-owner16/464
  cover selected failures and cleanup; existing semantic/source/archive suites pass.
  See [ownership and validation](IMPLEMENTATION.md#configuration-source-storage-resource-slice36-2026-11-03).
  Thirty-seventh slice: immutable diagnostic path/token copies now have a copied,
  explicitly selected allocator. Load requires this independent report allocator
  as its second argument; native startup/reload reports choose their late-lived
  heap domain explicitly. Manual launch/limit diagnostics and checker/native
  formatting use the same owner. Status-only private replay no longer allocates
  discarded diagnostics. Every report copy is atomic; report-allocation refusal
  propagates without a second store. Separate reload attempts retire the preceding
  report before new loading, while global failure/watcher policy remains unchanged.
  Independent reporting/bootstrap domains still need process-ledger admission;
  this is not a complete CPU quota. See
  [ownership and validation](IMPLEMENTATION.md#configuration-diagnostic-storage-resource-slice37-2026-11-03).
  Both full graphs/13 focused CTests and2 package checks pass per ABI; seven
  relevant native selections are verified (GNU six lifecycle passes plus separate
  diagnostic dialog; MSVC7/7). New diagnostic24/478, profile13/356 and actual
  Unicode-path error dialogs6 (GNU602/MSVC512 assertions) verify retirement and
  reporting. GNU's full font_config_window gate still has positive kind0 blocked
  by LockScreenBackstopFrame; keep its pixel check/all seven cases unchanged.
  The six error cases have a distinct strengthened CTest entry on the same
  executable. This does not close unlocked-desktop/renderer qualification GAP-22.
  Thirty-eighth slice: the application memory owner now opens explicitly before
  bootstrap and closes after final report/application cleanup. Runtime workers
  and native diagnostics/message scratch share the same atomic byte total and
  unchanged selected upstream. Window shutdown ends runtime admission and checks
  that only report bytes remain; live reports prevent final memory close. Native
  parser/manual diagnostics and late modal UTF16 scratch are admitted to this
  ledger before/during/after runtime activation. No phase-based report heap selection,
  counter reset with retained owners or automatic initialization. Bootstrap
  sources, reason/profile-token formatting and other strings/vendor owners remain
  unfinished; no complete CPU quota key. See
  [ownership and validation](IMPLEMENTATION.md#reporting-and-process-memory-lifetime-resource-slice38-2026-11-03).
  Both full compiler graphs,8 native selections and2 package checks pass per ABI.
  Startup80/1574 includes eight new lifecycle/refusal/overflow/rollback cases plus
  retained-report modal and four-worker accounting. Profile13/387 verifies report
  charges persist after native runtime shutdown and prevent premature final close.
  No CPU quota completion or unlocked-desktop/driver qualification is implied.
  Thirty-ninth slice: startup config sources, archive file input/decode and
  temporary startup key input now select the retained Control domain of the
  application's existing memory owner. The private loader requires a storage
  allocator; production explicitly selects retained storage, independent consumers
  select a domain that outlives their snapshots. The report-only private facade
  is renamed directly to retained storage, without aliases. Source/header/decoded
  config and selected archive metadata stay counted through activation and retire
  before final close. Independent capture owners and decoded workspace tstr values
  remain separate. Both full graphs,9 native selections and2 package checks pass
  per ABI. Workspace49/4268 includes nine new complete-lifetime/refusal/peak cases;
  system theme4/196 verifies startup charges survive runtime activation. See
  [ownership and validation](IMPLEMENTATION.md#bootstrap-source-admission-resource-slice39-2026-11-03).
  Fortieth slice: pending capture and independent link-list opening now own exact
  immutable URI bytes through explicit copied allocators; production selects the
  retained process domain through native callback cleanup. Exact/stale/error
  validation moves ownership without allocation, and list validation precedes
  selected copy. No SDK/string allocator shim or compatibility signatures.
  Both complete compiler graphs/core4/4/package2/2 pass. GNU's selected native
  scope is covered by6 passing selections plus the repaired hyperlink-window4/101;
  MSVC native7/7 passes, including Session20/440 post-shutdown accounting. Fixture
  startup failures were a missing GetWindowSubclass loader import, removed by
  direct installation/update of the same callback; no deadline changes. The
  previous MSVC C1002 is superseded by the same graph passing after external
  memory pressure improved. Full desktop/driver gates remain separate. See
  [ownership and validation](IMPLEMENTATION.md#link-opening-ownership-resource-slice40-2026-11-03).
  Forty-first slice: workspace text fields, encoded archives and successful save
  paths now own immutable bytes through copied explicit allocators. Capture pane
  requests/path resolution carry the destination allocator; foreign/malformed
  successful outputs reject and release their original owners. Decode selects
  every field; encode publishes one selected allocation; save transfers the
  prepared path without post-prepare allocation. Native last-save paths remain
  charged in the retained process domain through cleanup. Format4 is unchanged.
  Both complete compiler graphs,5 distinct core CTests and6 native selections
  per ABI pass; both package fixture/tests2/2 pass. Data5 new cases and encode3
  new cases cover exact extents/refusals/provenance; seven provider/save boundary
  cases reject foreign/malformed/invalidly encoded data without rehoming. Native
  startup80/1579 includes retained-path rejection/retirement accounting; current
  workspace49/4538 GNU and49/4536 MSVC pass. No broader physical qualification.
  At this slice's boundary filesystem/Session temporary outputs remained open;
  those two paths are addressed in the next slice below. Independent snapshot
  domains remain separate. See
  [ownership and validation](IMPLEMENTATION.md#workspace-byte-ownership-resource-slice41-2026-11-03).
  Forty-second slice: promote the shared immutable owner to Common as
  `gty_owned_bytes`, with an explicit per-call payload maximum; remove the old
  workspace-specific type/functions directly. Native path UTF8 output and
  Session/TermIO transcript output now allocate directly in the required domain.
  The original backend facet carries that allocator (R4); capture transfers the
  returned owner without a second copy. Restored directory views pass directly
  through spawning. All three native path allocations (input/full/UTF8) are
  counted, including overlap and retained output. No temporary tstr remains in
  those output paths. Bounds, format4 and INI are unchanged. Both complete
  compiler graphs pass, with8 distinct core CTests covered per ABI (GNU's new
  alternate-screen fixture corrected and TermIO rerun),7/7 native selections
  and2/2 package fixture/tests per ABI. Physical desktop gates remain open. See
  [ownership and validation](IMPLEMENTATION.md#shared-byte-ownership-and-transcript-boundaries-resource-slice42-2026-11-03).
  Forty-third slice: external Kitty readers take the store allocator explicitly
  and return Common-owned bytes. Native file/temporary-file/mapping payloads
  now remain counted until release, alongside their original path scratch.
  Core rejects successful foreign/missing/oversized output and releases actual
  partial owners on failure. Payload refusal precedes temporary deletion;
  mapped-view/handle retirement cannot invalidate returned bytes. No alternate
  medium, storage retry or wire/config change. Both complete compiler graphs
  pass; six distinct focused CTests per ABI are covered, including57 allocation
  cases and46 native image-media cases; package fixture/tests pass2/2 per ABI.
  This does not close complete CPU admission or physical/driver gates. See
  [ownership and validation](IMPLEMENTATION.md#external-image-byte-ownership-resource-slice43-2026-11-03).
  Forty-fourth slice: image transfer staging uses allocator-bound CSTL Vec bytes,
  including its owner/backing/alignment/growth overlap and the decoder's NUL.
  Selected continuation failure preserves both staged bytes and pending q/m
  metadata. Partial resize/reflow clones own independent destination storage;
  reset/CAN/completion retire it. Encoded external names now use selected Common
  bytes too. Both complete builds, focused6/6 per ABI (80 resource cases,23 new)
  and package fixtures2/2 pass. The24MiB exact bound and no-allocation rejection
  of the next byte are verified. At this stage Salts decoder output still
  allocated internally; slice58 below replaces the three Kitty/OSC52 paths with
  selected storage through the same underlying codec, without an SDK edit.
  See [ownership and validation](IMPLEMENTATION.md#image-transfer-staging-ownership-resource-slice44-2026-11-03).
  Forty-fifth slice: native OSC0/2 title storage uses a selected frozen CSTL Vec
  owner/backing admitted before workers start. Publication/copy remains allocation
  free under the original lock; active length/generation and NUL/capacity semantics
  are preserved. All43 native constructor points reject both allocation statuses
  without leaks; five new frozen-title cases cover Unicode/max/empty/no-op/overflow.
  Both complete graphs, core3/3, native4/4, tab-specific1/1 (17 cases) and package
  fixture/tests2/2 per ABI pass. App/tab-name storage was still uncovered at that
  boundary and is addressed by the following slice.
  See [ownership and validation](IMPLEMENTATION.md#frozen-terminal-title-ownership-resource-slice45-2026-11-03).
  Forty-sixth slice: committed custom tab names select Common-owned immutable
  bytes in the process domain, including startup/profile/restore and independent
  pane-detach copies. Rename prepares before commit and preserves the old name/
  title state on refusal; clear allocates nothing. Reorder/whole-tab adoption moves
  the original owner; metadata candidates only borrow it. Existing bounds/native
  label failure semantics and format4 are unchanged. Both complete graphs,
  six distinct native CTests per ABI and package fixture/tests2/2 pass;
  84 startup cases and25 detach cases include the six new fault/admission cases. See
  [ownership and validation](IMPLEMENTATION.md#application-tab-name-ownership-resource-slice46-2026-11-03).
  Forty-seventh slice: per-tab launch ID/command/directory/title now own selected
  Common bytes. Copy/profile/initial preparation require an allocator explicitly;
  application calls select the process retained domain across activation/retirement.
  Every field copies independently, whole-tab moves retain original owners, and
  directory replacement prepares before retirement. Capture/restore consume the
  same representation; INI/format4 are unchanged. Remaining application command
  and filesystem profile-path tstr boundaries are tracked separately. Both complete
  graphs, six distinct native CTests per ABI and package fixture/tests2/2 pass;
  startup106 cases include22 new copy/profile failure/lifetime/admission cases.
  Diagnostic retirement now checks live launch+report bytes before stop and only
  report bytes afterward. See
  [ownership and validation](IMPLEMENTATION.md#launch-snapshot-byte-ownership-resource-slice47-2026-11-03).
  Forty-eighth slice: application command/configuration/keybinding paths, startup
  profile and process restore path now own selected Common bytes in the process
  retained domain. Replacements prepare before retiring old values; CLI conversion
  propagates OOM/capacity/invalid UTF16 separately. Startup moves a selected command;
  reload stages its path; restore/detach copy independently. Native conversion also
  covers the Save as picker. All19 new ownership/refusal/conversion cases pass;
  both complete graphs,20 distinct native CTests per ABI and package fixture/tests
  2/2 pass. Startup125 cases include the new coverage. Options survive runtime stop
  for reporting, then final storage release reaches exact zero. INI/format4/SDK
  unchanged. See
  [ownership and validation](IMPLEMENTATION.md#application-option-byte-ownership-resource-slice48-2026-11-03).
  Forty-ninth slice: UTF16 conversion, keyboard probe/raw/repeat/release/join
  packets, IME results/preedit, search queries, rename/palette conversion, copy
  staging, clipboard read results and OSC52 replies now use explicit Common
  owners. Find moves on success and preserves both owners on failure. Clipboard
  service rejects foreign successful results and frees partial actual owners;
  Base64 reply encoding writes directly into one selected bounded frame.31 new
  formal cases cover refusals, overlap peaks, invalid/occupied outputs and provider
  provenance. Both complete graphs,19 distinct related CTests per ABI and package
  fixture/tests2/2 pass; actual native clipboard5 cases per ABI close GAP-03 above.
  See [protocol and evidence](IMPLEMENTATION.md#input-text-and-clipboard-ownership-resource-slice49-2026-11-03).
  Fiftieth slice: drop UTF8 path owners/batches, direct Windows argv batches and
  hint target/executable/directory/all argument owners now use explicit selected
  Common storage. Quoting and expansion validate/measure then allocate exact
  output; the old public tstr argument-append API is removed, with one argv batch
  formatter shared by CMD drops and native command launch. Native UTF16 scratch
  and completed UTF8 output overlap in the same selected domain.57 new cases
  cover every plan/path/result refusal, exact peaks, source independence and a
  Windows argv parser roundtrip including empty/Unicode/quoted/trailing-slash
  values. Both complete graphs,9 distinct related CTests per ABI and package
  fixture/tests2/2 pass. Existing physical Explorer-drop qualification remains
  separate. See [protocol and evidence](IMPLEMENTATION.md#quoted-paths-and-hint-plans-resource-slice50-2026-11-03).
  Fifty-first slice: native profile/hint labels, unknown-profile diagnostic tokens
  and complete startup/save messages now use exact selected Common storage.
  Existing Salts fmt remains the formatter; fixed fields/literals admit the exact
  extent, including its distinct null-view representation, before one bounded
  write. Startup/save reporting uses process retained storage through native
  callbacks and runtime retirement.35 new formal cases and the actual post-stop
  profile diagnostic test verify text/refusals/ownership. Both complete graphs,
  9 distinct related CTests per ABI and package fixture/tests2/2 pass. A stale
  external split-capacity fixture now declares its own4-pane quota; general16-pane
  configuration remains unchanged. See
  [protocol and evidence](IMPLEMENTATION.md#native-formatted-text-ownership-resource-slice51-2026-11-03).
  Fifty-second slice: filesystem name/origin copies, dirname/join scratch and
  exact results now use explicit selected Common owners. Font primary/three style
  paths retain their allocator; bootstrap/profile/key-path callers move selected
  results directly. Length-bearing views reject embedded NUL/invalid UTF8 before
  native string consumption, with no search or substitute directory.46 new cases
  cover all path refusals/overlap and real relative-profile preparation; existing
  font preparation covers every actual selected allocation. Both complete graphs,
  10 related CTests per ABI and package fixture/tests2/2 pass. Daily four-Consolas/
  SimSun INI is unchanged. See
  [protocol and evidence](IMPLEMENTATION.md#filesystem-and-font-path-ownership-resource-slice52-2026-11-03).
  Fifty-third slice: standalone checker arguments/variable report lines now use
  selected Common owners; report writes borrow the final view, with explicit
  selected console UTF16 scratch. Fixed short numeric/scalar lines and ICAT
  cursor commands use bounded stack fmt buffers. The exact native UTF16-to-UTF8
  adapter is shared with GUI options; no duplicate converter or alias. Empty CLI
  input fails before allocation.23 new cases include every full-report admission
  refusal, exact report limit, Unicode/provenance and actual console-write failure
  with no transport retry. Both complete graphs,5 related CTests per ABI (including
  real Unicode PNG ConPTY sender cases), and package fixture/tests2/2 pass. See
  [protocol and evidence](IMPLEMENTATION.md#standalone-cli-text-ownership-resource-slice53-2026-11-03).
  Fifty-fourth slice: required native clipboard HGLOBAL requests now reserve
  their real requested UTF16+NUL extent directly in the shared retained ledger.
  System transfer or confirmed free releases the charge; failed unlock/close/free
  preserves the process-owned obligation and prohibits further operations/retry.
  Bootstrap records final memory-close failure for ordinary nonzero return,
  preserving primary errors and retained state instead of abort. Native reads
  publish only after cleanup; rounded GlobalSize capacity no longer incorrectly
  rejects valid short/empty text.45 new cases cover injected native failures,
  exact charge, Unicode/bounds/reentry and actual process/Bootstrap return. Both
  latest full graphs, six distinct related CTests per ABI with final changed-read
  selection3/3, and package fixture/tests2/2 pass. Actual desktop OSC52 five cases/
  187 assertions per ABI remain passing. Logical requested bytes are accounted,
  not OS allocator rounding/metadata. See
  [protocol and evidence](IMPLEMENTATION.md#native-clipboard-transaction-ownership-resource-slice54-2026-11-03).
  Fifty-fifth slice: color-query batches now return one exact Screen-selected
  reply allocation, preserving operation order and atomic state commit on
  OOM/capacity/sink refusal. Kitty control headers use a bounded stack fmt buffer;
  checkpoint previous-file validation payloads use the required selected owner,
  including overlap/NUL/zero-length and complete refusal cleanup.21 new formal
  cases plus related core, ConPTY, GPU color and native save/restore pass on both
  ABIs (11 distinct CTests each); package fixture/tests2/2 each pass. Audit found
  production Save already uses retained storage: removed its unused direct-heap
  test capture facade and moved it to one explicit-allocator fixture shared by
  workspace/theme scenarios. Independent caller-owned snapshots deliberately
  outlive their source process and aren't a hidden production save allocation.
  See [protocol and evidence](IMPLEMENTATION.md#protocol-replies-and-checkpoint-validation-storage-resource-slice55-2026-11-03).
  Fifty-sixth slice: native App and recording Control Component roots now use
  one fixed allocation through a required copied allocator. Native production
  chooses process retained storage before runtime activation; stop keeps the root
  charged and final destroy releases it after graph quiescence. Constructor
  admission, rollback and exact-limit/lifetime cases add18 formal tests. Direct
  constructor/destroy contract changes have no compatibility aliases. Both full
  compiler graphs and24 of25 selected CTests per ABI pass; package fixture/tests
  pass2/2 each. The remaining external synthetic-IME timeout is tracked below,
  so neither whole selection is reported green. See
  [protocol and evidence](IMPLEMENTATION.md#component-runtime-root-ownership-resource-slice56-2026-11-03).
  Fifty-eighth slice: Kitty direct payloads and external-source names, plus
  OSC52 write decoding, now own their actual Base64 capacity through the selected
  allocator until raster/source-reader/clipboard borrows finish. The private
  Common adapter reuses Salts' underlying aklomp/base640.5.2#1 through the existing
  vcpkg-cache; no replacement codec, installed-SDK edit, allocator hook or fallback.
  Its static link/export dependency and packaged license are explicit.38 new
  formal cases cover independent concurrent owners, exact extents/limits,
  refusal/publication and callback lifetimes. Both full graphs and11 distinct
  related CTests per ABI pass; package fixture/tests2/2 each pass. Physical input,
  full CPU quota and deferred SVG image decoding are separate. See
  [protocol and evidence](IMPLEMENTATION.md#selected-base64-payload-storage-resource-slice58-2026-11-03).
  Fifty-ninth slice: Common JPEG decoding now owns its actual library manager
  and small/large pools through the selected allocator from the first request.
  A local libjpeg-turbo3.2.0#1 overlay adds an explicit per-instance constructor
  and copied callbacks; production never switches to the standard constructor
  or retries smaller pools on refusal. Existing48MiB scratch cap and exact error
  propagation cover real prefixed extents.12 new cases cover direct API/copy/
  no-retry, nested JPEG isolation and JPEG sender refusal; existing matrices
  enumerate every actual allocation and exact/short peak. Both full graphs,
  all11 JPEG-related/adjacent successful CTests per ABI, changed sender15 cases
  and package fixture/tests2/2 pass. The twelfth selected CTest is the unresolved
  native clipboard gate; whole scope is11/12, not green. See
  [protocol and evidence](IMPLEMENTATION.md#instance-owned-jpeg-pools-resource-slice59-2026-11-03).
  Sixtieth slice: TRE0.9.0#1 uses a required copied instance allocator for
  its controller, compile arenas/stacks/state graph and all matcher work.
  INI validation uses the source allocator; Find/hints scans use Screen's domain.
  Exact CAP/OOM propagates, every refusal releases temporary storage and leaves
  outputs unpublished; no retry/default heap substitution.29 new cases cover
  raw API/faults/deep/nested ownership, selected scans/peaks and rule admission;
  config load/clone/replay matrices now include regex hints. Both full graphs,
  all10 distinct selected core CTests,5 native CTests and package2/2 per ABI have
  passing evidence. The initial tag-count pass NULL-arena regression was fixed
  before completion; see
  [protocol and evidence](IMPLEMENTATION.md#instance-owned-regex-work-resource-slice60-2026-11-03).
  Sixty-first slice: a local HarfBuzz11.3.3#1 explicit constructor selects each
  Font handle's buffer object and info/position arrays through final destruction.
  Private prefixes retain exact extents through pointer swaps/partial growth;
  first refusal is terminal with no retry or standard-heap substitution. Clones
  charge destination buffers independently, while immutable data stays retained.
  24 new cases cover nested/concurrent/ref/growth/peak and actual Font shape/refusal
  paths. Both full graphs,10 distinct core CTests and package2/2 per ABI pass.
  Native6/7 per ABI: styles/coverage/watch/Session/restore/reload pass; positive
  startup's visible contrast check hits LockScreenBackstopFrame. Keep that gate
  open without changing its oracle/deadline. See
  [ownership and exact evidence](IMPLEMENTATION.md#instance-owned-shaping-buffers-resource-slice61-2026-11-03).
  Sixty-second slice: HarfBuzz11.3.3#2 explicitly selects retained root blobs,
  derived table objects and writable copies. Font data owns the stable copied
  allocator and Salts atomic byte/first-error state across clone lifetimes;
  constructor borrows are cleared before publication. Queries and shaping stop
  on exact resource errors instead of treating them as missing glyph coverage.
  Concurrent clone users require a thread-safe original parent allocator.
  35 new cases include real lazy GPOS allocation after source-handle retirement,
  every refusal/peak and existing-clone error retention, plus raw nested/shared
  concurrent ownership. Both full graphs,12 distinct core CTests,6 named native
  CTests and package2/2 per ABI pass. The known font-config desktop pixel gate and
  OSC52 gate were not rerun or closed. See
  [protocol and evidence](IMPLEMENTATION.md#retained-shaping-blob-storage-resource-slice62-2026-11-03).
  Sixty-third slice: HarfBuzz11.3.3#3 selects retained face objects/file closures,
  outer OT accelerators and face-owned shape-plan cache nodes in the same original
  Font-data allocator. Exact prefixes release concurrent publication losers;
  explicit cache refusal returns an error instead of an uncached successful plan.
  Legacy BDF/PCF/FNT uses a real empty-table provider with its existing glyph/
  metrics callbacks, removing its unused mutable builder.23 new cases/353
  assertions cover every observed metadata refusal, peaks, nesting, retained
  references and forced concurrent losers. Both full graphs,13 distinct core
  CTests,6 named native CTests and package2/2 per ABI pass. Existing full
  font-config desktop pixel/OSC52 gates remain open and were not rerun. See
  [protocol and evidence](IMPLEMENTATION.md#retained-face-metadata-resource-slice63-2026-11-03).
  Sixty-fourth slice: HarfBuzz11.3.3#4 selects explicit Font/legacy function
  objects, native OT payloads, coordinate/callback arrays and plan objects/feature
  keys. Prefixes preserve allocator identity after Face mutation/destruction;
  callback and named-instance updates preserve committed state on refusal, and
  no partial selected child is published. Font construction directly selects OT;
  rows explicitly request OT and check hb_shape_full's result. Formal tests under
  HB_FONT_FUNCS=ft / HB_SHAPER_LIST=fallback verify actual payload ownership and
  authored GPOS positioning.42 new cases/579 assertions plus expanded real Font
  fault matrices pass. Both complete graphs,14 distinct core CTests,6 named native
  CTests and package2/2 per ABI pass. Existing desktop gates stay open/unrerun. See
  [protocol and evidence](IMPLEMENTATION.md#retained-font-and-plan-storage-resource-slice64-2026-11-03).
  Sixty-fifth slice: HarfBuzz11.3.3#5 selects native payload h/v advance,
  vertical-origin, HVAR/VVAR and gvar scalar caches, plus creation-Face-owned
  outer glyf scratch. Zero entries remain logical, positive refusal is an error;
  no successful non-variable metrics/empty path after selected failure. Late gvar
  metadata refusal is checked before treating a table as absent. Origin invalidates
  on Font serial; coordinate caches use coordinate serial.154 new raw cases/4584
  assertions cover all observed requests, values/peaks/lifetimes and forced
  concurrent candidates/capacity;3 actual variable Font cases extend suite10/882.
  Both complete graphs,16 distinct core CTests (including Emoji),6 named native
  CTests and package2/2 per ABI pass. Desktop gates remain open/unrerun. See
  [protocol and evidence](IMPLEMENTATION.md#native-ot-metric-caches-resource-slice65-2026-11-03).
  Sixty-sixth slice: HarfBuzz11.3.3#6 selects all eight creation-Face-owned
  glyf point/delta/index arrays, including old+candidate growth storage and
  concurrent scratch losers. The cycle detector uses stack links, not heap.
  Consume gvar/GVAR decode results, distinguish malformed data from allocation
  refusal and invalidate the whole failed advance batch before row publication.
  78 new raw cases extend suite232/8843;5 real Font cases extend15/1453.
  Sparse/private/shared points, IUP, compound outlines, all observed CAP/OOM,
  exact/short peaks, growth, malformed tuples and concurrent lifetime pass.
  Both complete graphs,16 distinct core CTests,6 named native CTests and package
  2/2 per ABI pass. Known desktop gates stay open/unrerun. See
  [protocol and evidence](IMPLEMENTATION.md#face-owned-glyf-working-arrays-resource-slice66-2026-11-04).
  Sixty-seventh slice: HarfBuzz11.3.3#7 selects Font-owned GDEF shaping scalar
  cache and Face-owned avar2 scalar/normalized-input/output temporaries. Coordinate
  updates preserve committed values/instance ID on refusal; shaping consumes
  recorded errors. Fix default-filled short design input and avar16.16->2.14
  conversion, keeping authored .5->.75/2px->3px expectations. Actual admission
  faults exposed FreeType2.13.3 partial blend cleanup; local#3 rolls back its empty
  shell at mmvar refusal, preserving original error without crashing.
  162 new raw cases/4572 assertions and10 actual Font cases (suite25/2935) pass:
  all observed OOM/CAP, phase peaks, zero/one/17 regions, long-word deltas,
  committed state, source/primary retirement, scale/coordinate invalidation and
  concurrent candidates/capacity/Face temporaries. Both complete graphs,17 distinct
  core CTests,6 named native CTests and package2/2 per ABI pass. Desktop gates
  remain open/unrerun. See
  [protocol and evidence](IMPLEMENTATION.md#shaping-and-avar-working-storage-resource-slice67-2026-11-04).
  Sixty-eighth slice: HarfBuzz11.3.3#8 admits immutable UCD callback carriers
  through each explicit shaping buffer's original allocator. Reset/NULL provider
  selection reuses its admitted default; retained/derived Unicode refs survive
  buffer retirement and release original prefixes, including on another thread.
  Existing UCD tables/callbacks and standard independent APIs remain intact.
  Raw buffer suite27/289, new Unicode suite24/259 and3 new actual Font cases
  (shared suite28/3036) cover multilingual properties, OT composition/decomposition,
  clone lifetime, all object/growth OOM/CAP, peaks, nested/concurrent contexts and
  independent clone refusal. COLRv1 adds the third clone request to both failure
  matrices (201/5346); chain26/16996 includes both per-face Unicode carriers.
  Both full graphs,18 distinct core CTests,6 named native CTests and package2/2
  per ABI pass. Known desktop gates remain open/unrerun. See
  [protocol and evidence](IMPLEMENTATION.md#buffer-owned-unicode-callbacks-resource-slice68-2026-11-04).
  Sixty-ninth slice: HarfBuzz11.3.3#9 selects the original Font-data allocator
  for actual normalized/required/lookup-output set objects, stable descriptor
  capsules, pages, page maps and compaction work. Copy retains source callbacks
  with independent storage; assignment/algebra retain destination ownership.
  Refusal remains terminal without allocating rollback or successful empty
  substitution. New raw suite71/920 and shared Font suite31/3940 cover ten
  independently checked set operations, every observed OOM/CAP, exact/short
  peaks, nested/concurrent/retained lifetimes and actual GSUB-only output raster.
  Both full graphs,19 distinct core CTests,6 named native CTests and package2/2
  per ABI pass. Remaining internal sets and broader CPU owners stay open. See
  [protocol and evidence](IMPLEMENTATION.md#font-construction-set-storage-resource-slice69-2026-11-04).
  Seventieth slice: HarfBuzz11.3.3#10 routes GSUB/GPOS lookup slot arrays,
  lazy lookup objects and Ligature/PairPos1/PairPos2 caches through the creating
  Face. Positive cache refusal records terminal failure, frees candidates and
  fails shaping instead of disabling cache. Concurrent CAS losers release exact
  original extents; quiescent destruction releases caches before their owners.
  New raw55/1793 and actual Font40/5445 cover expensive/cheap selection, actual
  glyph/advance results, warm reuse, all observed OOM/CAP and phase peaks,
  source/descriptor retirement, nested owners and concurrent/off-thread release.
  Both final full graphs,20 core CTests,6 native CTests and package2/2 per ABI
  pass. Other internal sets and
  plan-builder/global/string/platform owners remain open. See
  [protocol and evidence](IMPLEMENTATION.md#face-owned-gsubgpos-lookup-caches-resource-slice70-2026-11-04).
  Seventy-first slice: HarfBuzz11.3.3#11 routes retained OT plan feature/lookup/
  stage vectors, builder vectors and temporary feature-index maps through the
  original Face allocator. Stable plan-map descriptor copies survive Face
  retirement; local maps borrow only during construction. Consume allocating
  shrink as well as append/rehash failures before further admissions/publication.
  New raw102/5470 plus actual Font49/9062 cover many/colliding/duplicate features,
  global/range/required semantics, real lookup output, exact/short peaks, every
  observed OOM/CAP, multi-pause scripts, nested/concurrent/retained lifetimes.
  Both final complete graphs,21 distinct core suites,6 native CTests and
  package2/2 per ABI pass. AAT/script-specific plan data
  and the other CPU owners remain open. See
  [protocol and evidence](IMPLEMENTATION.md#ot-plan-maps-and-construction-storage-resource-slice71-2026-11-04).
  Seventy-second slice: HarfBuzz11.3.3#12 routes Arabic/Hangul/Indic/Khmer/USE
  script data and USE's Arabic child through the stable plan-map allocator.
  NULL creation marks Face failure before map cleanup/publication; child refusal
  releases its admitted parent. Prefix release remains valid after Face retires.
  Raw132/5918 and Font67/13634 cover real script codepoints/output, Hangul
  composition, USE joining child, row padding/features, all observed OOM/CAP,
  exact/short peaks and nested/concurrent/off-thread retained lifetimes.
  An authored Arabic fixture incorrectly admitted SPACE+BEH ligation; correct
  coverage1..8 to2..9 and retain original output assertions plus row regressions.
  Both full graphs,22 distinct core suites,6 native CTests and package2/2 per
  ABI pass. Arabic synthesized/AAT and other CPU
  owners remain open. See
  [protocol and evidence](IMPLEMENTATION.md#script-specific-plan-data-owners-resource-slice72-2026-11-04).
  Seventy-third slice: HarfBuzz11.3.3#13 routes AAT maps/builders, morx/mort
  chain slots/candidates/subtable sets and shared buffer-glyph scratch through
  original owners. Stable plan-map borrows survive Face retirement; temporary
  vectors borrow only during execution. Checked sizes, complete candidate/CAS
  loser cleanup and consumed allocation failures prevent partial success.
  Raw176/10620 plus actual Font83/19570 cover real substitution/range flags,
  legacy kern advances/offsets, compaction, all observed OOM/CAP and phase
  peaks, nested/concurrent/off-thread retained lifetimes. Initial kern oracle
  incorrectly put the whole pair adjustment on the left; verified HB's half
  distribution and corrected the oracle with exact offsets. Both complete
  graphs,23 distinct core suites,6 native CTests and package2/2 per ABI pass.
  Other AAT state-machine/kerx/positioning and
  remaining CPU owners stay open. See
  [protocol and evidence](IMPLEMENTATION.md#aat-maps-chain-accelerators-and-glyph-scratch-resource-slice73-2026-11-04).
  Seventy-fourth slice: HarfBuzz11.3.3#14 routes native Arabic synthesized
  plans/lookups and their local serializer pool/link/vector/dedup storage through
  the stable plan owner. Bind the dedup map after init resets its descriptor.
  All admitted partial/CAS-losing children release before their parent; refusal
  cannot publish an inert success or attempt another font-data strategy.
  Raw190/6912 and actual Font89/23021 cover single/ligature/no-form/static/many
  font data, native RTL and fixed LTR exact outputs, feature masks, all observed
  OOM/CAP and peaks, nested/concurrent/retained/off-thread lifetimes. Correct
  independent direction and icon-variant test references using current source;
  production shaping/layout unchanged. Both complete graphs,24 distinct core
  suites,6 native CTests and package2/2 per ABI pass.
  Other AAT/VARC/global/string/platform owners and whole CPU admission stay open.
  See [protocol and evidence](IMPLEMENTATION.md#arabic-synthesized-lookup-ownership-resource-slice74-2026-11-04).
  Seventy-fifth slice: HarfBuzz11.3.3#15 routes shared OT/AAT kern and kerx
  record arrays plus both glyph sets through the creating Face. Allocate complete
  record count before populating sets, consume each refusal before another
  admission, and check complete records/Face health before application. Kern
  format3 adds its original range directly to bound sets, removing a temporary.
  Raw480/17694 and Font107/31615 cover actual pair/state/format3 data, many
  records/pages, both directions, feature controls, every observed OOM/CAP/phase
  peak, nested/concurrent/retired/off-thread lifetimes. Actual Font preserves its
  explicit kern=0 grid policy; raw tests retain enabled positioning assertions.
  Both complete graphs,25 distinct core suites,6 native gates and package2/2 per
  ABI pass. Direct AAT state-driver stacks/class filters are
  fixed local storage; glyph sets use these owners or previous morx/scratch.
  Other format conformance and remaining CPU owners stay open. See
  [protocol and evidence](IMPLEMENTATION.md#kern-and-kerx-accelerator-sets-resource-slice75-2026-11-04).
  Seventy-sixth audit corrects VARC scope: selected GNU/MSVC HarfBuzz profiles
  have experimental_api=false; hb-config.hh defines HB_NO_VAR_COMPOSITES.
  Source-only inspection wrongly treated this path as active. Withdraw the
  unqualified revision16 prototype, fixtures/tests and ownership/package claims;
  restore qualified11.3.3#15. Raw0/94 and Font119/127 prototype results establish
  no VARC qualification; ordinary glyf bounds must not replace the expected
  transformed oracle. Experimental VARC needs separate complete renderer/owner
  qualification and is not a blocker for this active graph's CPU quota.
  Restored GNU full build passes; Font107/31615 and Runtime fixture/check2/2
  pass. MSVC retains the unchanged revision15 qualification from slice75.
  See [evidence](IMPLEMENTATION.md#effective-varc-build-scope-audit-resource-audit76-2026-11-04).
  Seventy-seventh slice: HarfBuzz11.3.3#16 binds active CFF dictionary arrays and nested
  operation lists to the creating Face, consume operator-list errors and fence
  format attempts after refusal. Authored CFF fixtures/raw tests and actual Font
  mark-row cases pass: raw66/6856 and Font116/38402 on both ABIs. Both complete
  graphs,26 distinct core suites,6 native gates and Runtime fixture/check2/2
  per ABI pass. CFF2 scalar scratch remained separate here (addressed by slice78).
  Independent CFF1 name APIs have no current product callers; do not
  count them as GUI blockers without an actual call path. See
  [protocol](IMPLEMENTATION.md#cff-dictionary-ownership-resource-slice77-2026-11-04).
  Seventy-eighth slice: HarfBuzz11.3.3#17 binds CFF2 blend scalar shell/float payload to
  its creating Face, preserve atomic scratch leases and stop failures before
  operand access/arithmetic. Raw111/1833 and actual Font128/41442 pass both ABIs,
  including coordinate/Font switches, concurrent/refused leases, every observed
  OOM/CAP/peak and zero-row errors. A worker-thread TinyTest diagnostic caused
  the initial raw abort; remove it without changing product/SDK code. Both full
  graphs,27 distinct core suites, six native gates and Runtime fixture/check2/2
  per ABI pass. Native number_t stacks are fixed; blend_arg_t delta
  vectors belong to independent subset APIs, not this GUI path. See
  [protocol](IMPLEMENTATION.md#cff2-blend-scalar-cache-ownership-resource-slice78-2026-11-04).
  Seventy-ninth slice: HarfBuzz11.3.3#18 binds the active fixed native cmap lookup cache
  to Face and fence scalar/batch/variation callbacks before/after lazy creation.
  Raw174/3568 and actual Font137/47774 pass both ABIs, covering format mappings,
  cache/UVS errors, concurrent candidates and every observed chain admission
  refusal without partial results or another source attempt. Correct authored
  encoding-record order after initial fixture failures; production mapping is
  unchanged. Both complete graphs,28 distinct core suites,six native gates and
  Runtime fixture/check2/2 per ABI pass. Default ordered shapers and independent subset/custom
  Unicode APIs have no selected GUI call path; default language/global interning
  remains active through segment guessing. See
  [protocol](IMPLEMENTATION.md#native-cmap-lookup-cache-ownership-resource-slice79-2026-11-04).
  Eightieth slice: HarfBuzz11.3.3#19 binds GDEF's dynamic mark-set digest vector
  to Face, checks failed pushes before filling elements and consumes errors
  after the existing dependent-table blocklist probe before further admission.
  The fixed glyph-property cache is already inline in the owned outer object.
  Raw84/3096 and actual Font146/50990 pass both ABIs: exact filtering/ligature
  output, every observed OOM/CAP/peak and partial/concurrent/retained cleanup.
  Both complete graphs,29 distinct core suites,six native gates and Runtime
  fixture/check2/2 per ABI pass. Initial failures exposed the missing post-probe
  fence and an incorrect RTL position oracle; no shaping algorithm change.
  See [protocol](IMPLEMENTATION.md#gdef-mark-set-digest-ownership-resource-slice80-2026-11-04).
  Eighty-first slice: HarfBuzz11.3.3#20 binds contextual/chained-context match-
  position scratch and recursive growth to Buffer. Failed apply stops later
  lookup/stage, positioning and postprocessing admissions with exact cleanup;
  it cannot become a healthy nonmatch. Raw55/681 and actual Font158/53758 pass
  both ABIs, covering GSUB/GPOS,64/65 boundaries, repeated growth, every observed
  OOM/CAP/peak and retained/nested/concurrent cleanup. Actual Font faults exposed
  missing downstream barriers; preserve zero-publication/no-later-admission tests.
  Both complete graphs,30 core suites,six native gates and Runtime fixture/check
  2/2 per ABI pass. The public allocator comment documents scratch coverage.
  See [protocol](IMPLEMENTATION.md#contextual-lookup-scratch-ownership-resource-slice81-2026-11-04).
  Eighty-second slice: boundary storage audit confirms the current
  non-SVG first-party path/config/diagnostic/input/PTY producers use explicit
  selected owners. Three stale tstr includes are replaced with vstr; both complete
  graphs and16 existing boundary fault/lifetime suites per ABI pass. Correct
  outdated temporary-tstr claims in CONFIGURATION.md. This is not a new
  allocator implementation or a fix for the unresolved split/title observations.
  See [scope/evidence](IMPLEMENTATION.md#boundary-storage-scope-audit-resource-slice82-2026-11-04).
  Eighty-third slice: HarfBuzz11.3.3#21 adds an explicit process-language scope
  over the original canonical list/default cache. Exact node/string extents,
  concurrent/CAS-loser cleanup and terminal first errors use the selected owner;
  selected close revokes queries until explicit reopen, with no implicit heap or
  dangling atexit callback. Font warms the original default locale before workers
  and consumes errors before further admission. Process owns a concurrent atomic
  language subset in its original CPU total and closes it after all Font/worker
  borrowers, before final memory close. Both complete graphs and52 distinct CTests
  per ABI pass:33 core,12 app/control,5 additional native gates and Runtime2/2.
  New actual raw18/240, independent1/7, Font14/326 and Process9/282 cases/assertions
  pass on both ABIs. Initial empty filter runs were rejected and matching groups
  fixed; existing older runs contain actual cases. This covers the identified
  language list, not opaque locale/CRT/OS storage or a complete CPU quota. See
  [protocol/evidence](IMPLEMENTATION.md#process-language-storage-ownership-resource-slice83-2026-11-04).
  Aggregate CPU admission remains unfinished:
  Audit60 corrects a former blocker: logger instances belong only to independent
  config-check/icat executables, not GUI wWinMain/Component/Process ownership.
  Their storage cannot be charged to the unrelated GUI ledger. CLI logging
  internals remain a separate audit scope; no logger behavior/SDK was changed.
  Remaining dependency call-path qualification and opaque native/process-global
  storage (canonical language list/default cache, OT plan maps/builders, constructor glyph sets, buffers/UCD carriers, source-derived blobs
  and the listed Face/Font/plan/cache/glyf/avar storage now covered),
  retained SVG tstr/Map/Base64 storage and opaque native/platform owners still need
  coverage before exposing a CPU quota. GPU logical storage accounting is now
  implemented below; the CPU byte-quota key remains unaccepted.
  This is not completion of the whole step3 budget ledger.
  Independent subset scalar/delta caches, default ordered-shaper lists and generic
  Unicode/custom-provider attachments stay separate consumer audit scopes; they
  are not blockers for the GUI's explicitly selected OT/UCD path without callers.
- [x] Adopt iniparser4.3.2 through a pinned local vcpkg overlay. The bounded
  line-lexer extension preserves ordered includes and owned locations without
  dictionary folding, temporary FILE IO or global diagnostic callbacks. Removed
  the custom lexer/JSON decoding and public borrowed parser directly; no aliases,
  migration or fallback parser. INI section/key/profile identity is insensitive
  to case; quoted RGB, literal UTF-8/BOM/CRLF, strict quotes and a16384-byte line
  bound have formal coverage. Existing CMeta validation, theme precedence and
  source/replay/clone lifetimes remain. Both full compiler graphs build; each
  passes focused8/8 and broad88/88, with native five-suite and package acceptance.
- [x] Provide a daily configuration and portable complete examples: explicit
  font/shell/profile selection, dark palette, cursor,120x30/history1000,31-entry
  keyboard table and configured process quotas. Current root INI retains the
  user's four Consolas files, explicit SimSun coverage and10/128/128/267 limits.
  Examples ship under share/cleartty/
  examples without an active adjacent INI. Actual native root-config startup and
  extracted-package example -> keys/theme/profile -> child exit23 pass. No
  automatic font/config selection; installed binaries and adjacent user INIs
  remain unchanged.
- [ ] Add other platform implementations against those boundaries.

Existing user data/installations are not cleanup targets. Old source/config
contracts may be removed directly; tests/examples must follow the new contract.

## Existing implementation status

- [x] Strict failure policy: one explicitly selected primary face, exact physical
  weight or admitted variable coordinates, no automatic font substitution.
- [x] Font identity is required in configuration; no embedded/default face or CLI
  font override. No-argument launch reads only executable-adjacent cleartty.ini.
- [x] iniparser INI quotes and ordered includes, owned source/
  diagnostics, physical-ID cycle detection and explicit depth/count/byte bounds.
- [x] Windows runtime DLLs beside the executable and strict Unicode file input;
  native no-argument startup passes with no SDK/vcpkg PATH on the current host.
- [x] Uncovered grapheme clusters retain text/grid with no ink or substitution;
  missing coverage does not close the terminal. Malformed Unicode, full storage
  and rejected configuration retain their error contracts. GPU frame errors stop
  immediately without context recovery.
- [x] Removed legacy fallback CLI/config/API paths and their secondary atlas;
  old options fail. Explicit configured coverage/style atlases remain supported.
- [x] Retain the first GUI failure and stop queued/sent input and modal command
  dispatch immediately; propagate timer/availability errors through owner cleanup.
- [x] Checked font query outputs, native caret/IME error propagation and bounded
  status-title formatting; invalid queries do not manufacture empty values.
- [x] Pinned primary Nerd Font geometry, contextual raster cache, icon-height scale,
  real Regular/Bold assets, installed family/file selection and collection indices.
- [x] Raster PNG comparisons for independently verified covered primary tiles;
  uncovered tiles assert INVALID_DATA. Original PNG files remain unchanged.
- [x] Four synthetic WGL PNG policies and separate GPU-free renderer PNG coverage.
  Historical mixed-font/recovery cases have been withdrawn with those features.
- [x] Typed production Component startup/shutdown and partial-activation cleanup.
- [x] Salts::Unicode grapheme storage, original-text copy/search, history/reflow,
  independent snapshots, pane handle translation and HarfBuzz shaping; bounded to
  16 scalars per cluster and4096 retained values per owner.
- [x] Immutable primary variable axes with identical FT/HB coordinates, reload
  and DPI rebuild. An invalid reload terminates the session after cleanup.
- [x] Single-primary color glyphs: premultiplied RGBA8 atlas, intrinsic palette
  blending, mixed gray/color rows and retained-context format/DPI updates.
  Segoe UI Emoji raster, modifier/ZWJ/flag shaping and native display tests.
- [x] Rectangular selection, captured drag auto-scroll, offscreen selection/copy
  retention with row-version invalidation and clipped whole-glyph highlights.
- [x] Logical-line clipboard export/search and wrapped HTTP/HTTPS lookup across
  retained soft continuations, with hard boundaries and original graphemes intact.
- [x] TRE0.9.0 regex search through vcpkg-cache, explicit native Find mode,
  soft-line anchors, whole-owner selection and strict pattern error propagation.
  Regex units are UTF-16; backreferences/approximate/word assertions are rejected.
- [x] Keyboard link navigation: native Links picker, Ctrl+Shift+L / palette entry,
  unique viewport targets, full preview, native keys and generation-checked opening.
- [x] Renderer IME preedit: original Unicode graphemes, bounded transactional
  updates, target/error styling, caret/wrapping, restore and exact-once commit.
- [x] Per-tab focused-pane zoom, keyboard/palette toggle, hidden-session IO,
  pane cycling and original-ratio restore through the retained render worker.
- [x] Tab reorder through keyboard/palette and native drag/drop; stable session,
  focus, zoom and ratio retention, cancellation and native failure propagation.
- [x] Manual Unicode tab names through shortcut/palette editor; persistent per-tab
  runtime ownership, shell-title reset, active window title and modal input isolation.
- [x] Native tab labels show their current one-based position, support double-click
  Unicode rename/reset and have DPI-scaled close buttons. Stable internal IDs and
  archived names remain independent of display order. Button capture/cancellation,
  background close, reorder numbering and native GDI drawing have formal coverage;
  physical pointer, screen-reader and mixed-DPI acceptance remain separate.
- [x] COLRv0 foreground-dependent palette layers: immutable ordered tiles, terminal
  foreground/inverse colors, CPAL alpha and bounded GPU composition in one instance.
- [x] Kitty direct static images: bounded APC/chunks, RGB/RGBA/PNG+zlib, query/replies,
  IDs/numbers, placements/delete, history/reflow/banks and three clipped GPU layers.
  Uses the Common libpng/zlib codec shared with SVG and the pinned adjacent
  Microsoft ConPTY/OpenConsole runtime.
- [x] Kitty Unicode placeholders and relative placements: original color indices,
  SGR58/59 metadata, high image IDs/left-neighbor inheritance, bounded coalescing,
  text-driven origins, cycle/depth checks, cascading deletion and bank isolation.
- [x] Kitty animation: bounded immutable full frames, delta/canvas upload, frame
  composition/delete, client selection and stop/loading/finite/infinite playback.
  Monotonic deadlines wake the existing single/composite worker without pipe output;
  old versions count against the shared quota. Core, actual ConPTY and GPU coverage.
- [x] Kitty Windows local media: regular/temporary files and named shared memory,
  exact ranges, Unicode paths, handle-bound temporary deletion and uniform read
  errors. Static images, queries and animation frames share the existing codec.
  N=1 is admitted and ignored as the protocol permits; unknown hint bits fail.
- [x] Fixed-strike OpenType bitmap fonts: CBDT/CBLC, PNG sbix and EBDT/EBLC
  1/2/4/8-bit coverage, exact size/weight and actual bitmap-presence admission.
  Uses FreeType PNG with pinned libpng/zlib, bounded constructor allocations,
  native file selection, authored pixel fixtures and GPU readback.
- [x] PNG sbix outline overlays: exact-strike bitmap followed by same-font
  outline in dynamic foreground, checked union geometry, linear-light composition
  and immutable atlas. Empty outlines, inverse/opacity, native file/weight,
  malformed components and GPU readback are covered. Sparse outline-only sbix
  glyphs and non-PNG image types remain outside the strict bitmap profile.
- [x] Monochrome Unicode BDF2.1 via explicit font file: exact strike and physical
  Regular/Medium400 or Bold700 metadata, immutable nominal mapping/metrics, R8
  atlas and HarfBuzz shaping without retained FreeType. Raw row/metric/property
  checks reject decoder repairs. Narrow/wide/supplementary/combining glyphs,
  native file/weight, malformed data, inverse/opacity and GPU pixels are covered.
- [x] Unicode PCF via explicit font file: reuse immutable mapping/metrics/R8 atlas,
  exact strike/weight and strict admission of directories/properties/metrics/
  bitmaps/encodings and optional tables. Both integer/bit orders, compressed and
  uncompressed metrics, row padding/scan units, cross-row swaps, aliases and
  unencoded glyphs have core coverage;10 storage variants have GPU pixel checks.
  Invalid ranges/metrics/default characters and ignored-table corruption fail.
- [x] Non-Unicode PCF mapping for explicit ISO8859, KOI8, Windows/IBM, Thai,
  Big5/GBK and JIS/Korean registry pairs (44 identities including Unicode/ASCII).
  GNU libiconv1.19 supplies strict unit conversion in a constructor-owned
  descriptor<=1KiB, with no locale/transliteration/ignore/replacement. Raw tables
  and glyphs still validate; exact aliases share a glyph, conflicting Unicode
  mappings fail. Converted keys drive shaping/NF handling, including raw
  surrogate/PUA-valued codes.75 mapper and3151 full-font cases pass, with owned
  direct/file/compressed sources and80 new GPU pixel cases. Unlisted identities
  and four-byte source codes remain unsupported; main fonts still need M/space.
- [x] CP1252 monochrome FNT2/3 and NE-FON: explicit numeric weight, nominal size
  and leading, fixed Unicode mapping, column-major pixels and exact face indices.
  Preflight validates all font resources/FONTDIR before FreeType, including
  unselected/undefined-byte glyphs. Core/native-file and GPU A/Euro readback cover
  fixed/proportional widths, leading, weights, malformed data and no substitution.
- [x] Explicit single-byte FNT charsets CP1250..CP1258, CP874 and Mac Roman
  through standalone FNT2/3, NE-FON and PE32/PE32+ language resources. One fixed
  Unicode table/defined mask reuses the strict converter, preserving unassigned
  physical slots without exposing invented characters. Unknown/default/OEM/symbol/
  DBCS tags, undefined default/break declarations and damaged unselected glyphs
  fail.97 mapper/6119 full-font cases and220 added GPU cases pass, including all
  compression layouts, direct/file routes, source destruction and missing-glyph
  rejection. No locale-dependent conversion or decoder/font fallback.
- [x] PE32/PE32+ FON resource sources: checked section/RVA mapping, shifted roots,
  cross-section font payloads, UTF-16 names, multilingual FONTDIR matching and
  exact shared storage. All resources validate before a borrowed raw FNT slice
  reaches the existing decoder. Logical leaf indices and full decoded assets
  retain their identity; exact weight/size/family/style rules remain unchanged.
  Partial overlaps, bad/unselected fonts, invalid trees and explicit bounds fail.
  Full-font2141 cases and80 added GPU pixel-oracle cases pass, including all
  gzip/bzip2/LZW direct/file paths; exact256-font/512-resource limits are covered.
- [x] Same-family/exact-weight FON nominal-size preselection in native file
  loading. The GUI supplies rounded configured-size/DPI pixel height before construction;
  missing/ambiguous bitmap sizes fail. Explicit face indices and the weight-only
  API stay stable. Core/native-file and actual GUI-loader DPI fixtures cover the
  query, resource-order independence, bounds and preserved owners on failure.
- [x] Bounded COLRv1-only solid paint graphs: layers/references, glyph/box clips,
  affine/translate/scale/rotate/skew and Porter-Duff modes0..11. Group clipping
  preserves antialiased coverage; currentColor stays dynamic through SGR/inverse/
  opacity in the existing atlas/renderer. Authored pixels, failure/resource limits
  and actual GPU readback cover the profile. Dual-record glyphs retain v0.
- [x] COLRv1 linear gradients: premultiplied linear-light color interpolation,
  stable stop ordering/discontinuities, pad/repeat/reflect, transformed/oblique
  geometry, transparent/currentColor stops and explicit resource bounds. Corrected
  v1 composition color space with a dedicated cell marker; v0 behavior is retained.
- [x] COLRv1 radial gradients: general two-circle cone/strip geometry, largest
  positive-radius root, shrinking/tangent/identical/zero circles, inverse affine
  ellipses, shared color-line/currentColor handling and bounded numeric/work domains.
  Authored geometry/pixels and actual GPU readback cover the admitted profile.
- [x] COLRv1 sweep gradients: biased font-angle decoding, signed/unwrapped endpoint
  ranges, angular seam, pad/repeat/reflect and equal-angle semantics. Inverse affine
  mapping supports rotation, reflection, ellipses and shear; currentColor remains
  dynamic. Authored directional pixels, malformed/capacity/work and GPU coverage.
- [x] COLRv1 fixed-color Plus and advanced blend modes12..27: separable/HSL
  functions, alpha and protocol-defined saturation/clipping, nested/gradient/
  clipped subgraphs and dynamic foreground outside the blended subtree. Formal
  math/font pixel oracles, foreground-reference admission and GPU readback.
- [x] COLRv1 foreground-dependent Plus/advanced blends: immutable bounded paint
  tapes and baked affine/color/mask planes in the same atlas, render-owner GPU
  evaluation, frame work admission, retained tape/atlas update and explicit errors.
  All16 dynamic modes, gradients/references/nesting/clips, inverse/opacity/midtones,
  immutable borrows and capacity/index failures have core/GPU coverage.

- [x] Bounded OpenType SVG solid vectors: UTF-8/gzip, exact glyph IDs, paths/basic
  shapes, affine/viewBox, sRGB fills, isolated opacity and dynamic currentColor-only
  glyphs. Strict XML/feature admission and resource bounds; no outline recovery.
  Core geometry/pixel/failure tests and actual GPU foreground/inverse/opacity.
- [x] SVG local use references: href/xlink selection, forward/nested/shared IDs,
  per-instance placement/style/opacity and dynamic foreground. Cycle/depth/expanded
  visit admission is explicit; external/missing targets fail without recovery.
- [x] SVG single-outline clipping: local clipPath/userSpaceOnUse, affine transforms,
  clip-rule, direct shape/use geometry and nested element/group/root clips. Whole-
  subtree opacity, empty ink, dynamic foreground and explicit capacity admission.
- [x] SVG objectBoundingBox clips: fractional coordinates, true transformed curve
  extrema, group/use/root geometry bounds, unpainted/degenerate geometry and shared
  definitions evaluated per target. Existing traversal/work/memory limits remain.
- [x] SVG clip-definition intersections: clip-path on clipPath/shape/direct-use/
  target geometry, independent units/transforms, explicit inheritance and active
  cycle checks. Shared content/root depth and mask-memory/work admission, core/GPU.
- [x] SVG linear gradients: object/user coordinates and percentages, transforms,
  pad/repeat/reflect, bounded stops with SVG offset normalization/discontinuities,
  straight sRGB color/alpha interpolation and uniform dynamic currentColor. CSS/
  definition inheritance, clipping, cache ownership and explicit work admission.
- [x] SVG radial gradients with contained point focus: object/user units, percentage
  radius on normalized viewport diagonal, transforms/ellipses, default focal
  tracking, spreads and shared straight-alpha/currentColor stops. Explicit numeric,
  work and unsupported-focus/radius admission; actual GPU readback coverage.
- [x] SVG local gradient templates: preferred href/legacy xlink, forward/chained/
  cross-kind references, per-attribute overrides, post-chain defaults and copied
  stops with receiver style. Cycle/depth/compiled-stop admission and core/GPU tests.
- [x] SVG continuous strokes: open/closed paths, line/basic shapes, solid/currentColor/
  gradient paints, inherited width/opacity/caps/joins/miter, local affine geometry,
  zero-length caps, fill/stroke order and clipping. Refined round geometry,
  bounded constructor ownership/work, core pixel oracles and actual GPU readback.
- [x] SVG finite-domain stroke dashing: inherited lists/offsets, odd/zero/percentage
  semantics, subpath phase reset, positive pathLength calibration, Bezier arc-length
  cuts, closed seams and directed zero-dash caps. Bounded parsed/extracted storage,
  precision/work admission, core pixel oracles and actual GPU readback.
- [x] SVG zero-author pathLength: symbolic infinite numeric calibration, preserved
  zero/percentage distances, signed/periodic and mixed-unit phase residues, inherited
  styles, curves/closed joins/zero caps and cached document replacement. Undefined
  infinite-modulo-finite phase and unresolved numeric precision fail explicitly.
  Core finite pixel references and direct/use gradient/foreground GPU readback.
- [x] SVG paint-order: all complete/partial operation permutations, inherited/normal
  and inline-CSS precedence; fill/stroke composition before isolated opacity/clipping.
  Gradient/dash/transform/cache reference tests and fixed/foreground GPU readback.
  Marker content is now admitted by the bounded vertex-marker profile below.
- [x] BDF1/2/4/8-bit grayscale coverage, versions2.1/2.2/2.3, matching depth
  declarations and strict packed rows/padding. BDF2.2 horizontal global widths,
  per-glyph overrides, CONTENTVERSION/METRICSSET0 and deterministic backend metrics.
  Core pixels/shaping, native source-preserving file selection and GPU coverage.
- [x] BDF2.2/2.3 dual-writing METRICSSET2 source admission: complete global/local
  SWIDTH1/DWIDTH1/VVECTOR validation and per-glyph overrides beside explicit mode0
  rendering. Signed/oblique/zero vectors, axis-specific resolution conversion,
  source preservation and strict malformed/incomplete/overflow rejection. All
  four bitmap depths and raw/gzip/bzip2/.Z direct/file/cache paths are covered.
- [x] Decimal BDF SWIDTH/SWIDTH1 Number admission within the existing scalable/
  device profile: exact decimal quantization with signed half ties, literal signs,
  leading/trailing decimal points and long fractions. Horizontal negative x and
  nonzero y remain errors before rounding; device/origin/property integer grammar
  remains strict. Global/local/overridden/dual-writing and anisotropic declarations
  preserve source bytes and authored device pixels across direct/file/transport/
  cache/SGR routes.197 new CPU cases and80 new GPU pixel cases pass. Broader
  scalable/device metric relationships and other fractional fields remain below.
- [x] SVG non-scaling-stroke: non-inherited/explicit-inherit semantics, host-space
  affine geometry and dash extraction, outer font pixel scaling, original gradient
  coordinates, directed caps/joins and bounded scratch/precision admission. Core
  host-path references and direct/use fixed/foreground gradient GPU readback.
- [x] Bounded SVG vertex markers: global start/end, semantic middle/closed vertices,
  exact endpoint/zero-segment directions, local references/CSS/definition inheritance,
  units/size/ref/viewBox/orient, alpha-mask viewport clips and three-stage paint-order.
  Non-scaling units, cached documents, work/storage/cycle failures and core/GPU oracles.
- [x] SVG context-fill/context-stroke for marker/use instances: recursive source
  paint, currentColor and continuous object/user gradient coordinates, independent
  consumer opacity, absent-context semantics and restored bounded scopes. Core
  affine/radial/CSS/cache/error oracles and fixed/dynamic GPU readback.
- [x] Two-circle SVG radial gradients: nonnegative focal radius, expanding/shrinking/
  equal-radius/tangent/cone geometry, greatest valid circle parameter and transparent
  exterior/identical-circle semantics. SVG on-edge period-average compatibility,
  source transforms/templates/context/cache, numeric admission and core/GPU pixels.
- [x] Mixed fixed/terminal SVG paints and gradient stops: affine five-component
  sRGB composition, ordered fills/strokes/markers, isolated opacity/clipping and
  context/template/cache semantics. Immutable premultiplied basis/fraction planes
  and bounded SRGB_SAMPLE tape reconstruct before linear framebuffer blending;
  core atlas/tape/failure oracles and actual SGR/inverse/alpha GPU readback.
- [x] SVG CSS sRGB colors:148 case-insensitive names, transparent and HEX alpha,
  legacy/modern RGB(A)/HSL(A), numeric/percentage channels and hue units. Retained
  fractional/color-alpha semantics across opacity/stops/currentColor/context/cache;
  malformed/numeric admission, full named catalog and core/GPU pixel references.
- [x] SVG CPAL host variables: strict var(--colorN), palette0 from validated v0/v1,
  straight BGRA alpha, inherited/current/context/template/cache paints and fixed/
  transparent/mixed gradient output. Owned bounded palette copy; malformed tables,
  missing/out-of-range entries and fallback arguments fail. Formal core/GPU tests.
- [x] SVG symbol/nested viewport instances: use dimensions/defaults/overrides,
  percentage placement/sizing, viewBox and aspect mapping, overflow/opacity/clip
  isolation, shared object bounds and context-source viewport restoration. Zero/
  invalid/cycle/depth/clip admission, cache semantics and formal core/GPU pixels.
- [x] SVG embedded PNG/JPEG images: strict memory-only data URIs, affine/aspect/
  percentage geometry, premultiplied quality sampling, opacity/clips/overflow/use,
  mixed foreground planes and cache ownership. Common codec shared with Kitty;
  checksum/warning/palette/scan/aggregate-work failures publish no partial output.

- [x] SVG local alpha/sRGB luminance masks: region/content units and percentages,
  SVG1.1 default regions, definition inheritance/opacity, nested paint/viewport/
  clip/marker scopes and cache ownership. Dynamic currentColor luminance retains
  bounded immutable SVG_MASK/SVG_OVER tape and ordered sRGB composition across
  SGR/inverse/alpha. Missing/cyclic/unsupported/resource-excess masks fail without
  partial output. Formal core admission/ownership and GPU readback coverage.

- [x] SVG constrained coordinate vector effects: non-scaling-size/non-rotation/
  fixed-position and combinations with non-scaling-stroke, explicit inheritance,
  root/viewBox/use/symbol/nested frames and em scaling. Object bounds, clips/masks,
  gradients/context paints, images and marker units share the constrained matrix.
  At-risk SVG2 formulas are explicit; singular size normalization fails instead
  of becoming none under the required strict policy. Formal core/GPU coverage.

- [x] SVG miter-clip joins: existing FreeType variable-miter geometry with the
  corrected half-width clipping distance, inherited/inline styles, transformed/
  closed/curved/dashed/non-scaling strokes and runtime paints. Independent polygon
  and area oracles, clip/mask/cache/admission checks and GPU readback.
- [x] SVG arcs joins: analytic Bezier endpoint curvature, circle/line intersections,
  equal-radius adjustment, arc-distance miter clipping and one-outline union.
  Inherited/CSS styles, Q/C degree equivalence, smooth ellipse subdivisions,
  closed/finite-dash/cap/host strokes, paints/clips/masks/opacity/cache and GPU
  SGR/inverse/alpha are covered. High/undefined edge curvature and unresolved
  numeric/storage/work requests fail; no substitute join. See strict profile
  and calibrated-dash precision limit in IMPLEMENTATION/HANDOFF.
- [x] SVG multi-outline clips: geometric sibling union and nested definition/child/
  use/target intersection before one AA integration, per-leaf fill rules, object/
  user units and transforms. Bounded fixed-grid line/Q/C kernel, strict numeric/
  edge/event/expression/work/storage errors, independent analytic area and authored
  outline tests, immutable runtime paints/cache and actual GPU SGR/inverse/alpha.
  Groups/indirect uses remain invalid clipPath content under CSS Masking1.
- [x] CSS local SVG mask layers: bounded mask-image lists, per-layer mask-mode and
  add/subtract/intersect/exclude composition, cyclic/excess list matching,
  independent inheritance and local-source/mode/operator shorthand reset. Fixed/
  dynamic coverage, root/use/clip/mask/opacity/cache, strict declaration/tape/
  work/storage admission and actual GPU output; inline image integration is below.
- [x] CSS inline PNG/JPEG image masks: position/size/repeat/origin/clip lists,
  source-aware alpha/luminance interpretation, admitted shorthand with slash sizing,
  independent inheritance/reset and mixed raster/local/none composition. Actual
  stroke/view boxes, area-integrated nearest/bilinear tiles, bounded document-owned
  resources and failure cleanup; formal core and GPU coverage. Broader CSS images
  and contextual units remain below; mathematical lengths are recorded next.
- [x] Inline CSS geometry: x/y/cx/cy/width/height/r/rx/ry declarations, strict
  CSS lengths/percentages/math, attribute-independent inline precedence,
  repeated declaration importance/source order and explicit inherit/initial/unset.
  Non-inherited computed declarations follow the actual use-instance parent;
  valid nonapplicable properties remain available for explicit child inheritance.
  Primitive fill/stroke/clip/marker/bounds, nested SVG/symbol/use sizing/position,
  root EM-reference sizes and image intrinsic/aspect layout consume the same
  computed style. Explicit auto sizes/radii are admitted with atomic/work/
  pool/negative/domain failures and no recovery. Omitted ellipse radii and embedded
  image dimensions follow the completed
  [SVG2 auto/intrinsic sizing profile](IMPLEMENTATION.md#svg2-omitted-ellipse-and-image-dimensions-2026-11-02).
  The original inline-geometry slice passed221 CPU cases and44 GPU pixel scenes;
  stylesheets/general cascade, other SVG2 initial-value semantics and contextual
  units remain below.
- [x] SVG used basic-shape geometry: rect x/y/width/height/rx/ry, circle cx/cy/r,
  ellipse cx/cy/rx/ry and line x1/y1/x2/y2 retain percentage/math declarations
  and materialize in the actual viewport/viewBox. Axis/normalized-diagonal
  references, used counterpart-radius copying, clamping and positioned empty
  geometry share the existing path/marker algorithms. Fill/stroke/reference
  bounds, marker placement and single/region/object clipping consume bounded
  synchronous views; object clip contents scope a unit-square viewport.
  Immutable declarations, atomic output, numeric/domain/negative/work errors,
  node/math/storage bounds and raw/gzip/shared/separate/SGR/cache coverage.
  137 new CPU cases and25 new GPU pixel scenes pass; broader SVG/CSS and
  contextual units remain below.
- [x] SVG used dash mathematics: immutable stroke-dasharray/stroke-dashoffset
  expressions, inherited declarations/local overrides, actual normalized
  viewport diagonal and computed Percentage/Length calibration kinds. Atomic
  list append/output, negative used-entry errors, all-zero solid/unused offset
  rules, odd-list single evaluation and existing pathLength=0 symbolic limits.
  Formal SVG suites and32 new GPU pixel scenes cover finite/infinite calibration,
  curves/seams/non-scaling strokes and nested marker/symbol/viewport contexts.
- [x] Finite dimensional multiplication/division: compile-time exponents for
  admitted Length/Angle/Percentage primitives, compound intermediate products
  and inverse units, property-specific roots and typed comparisons/functions.
  Canonical-unit conversion, unknown percentage references and runtime division
  domains stay explicit; cancellation preserves numeric/work/storage bounds.
  Formal math and whole-font tests cover root/frame/stroke/gradient/marker/mask/
  clip/image/dash consumers. Broader unit lexing and CSS conformance remain below.
- [x] SVG marker orientation mathematics: Number/Angle expressions reduced to
  radians, Number roots interpreted as degrees, typed percentage ratios and
  inner functions. Exact parse/operation/depth and radians-underflow admission,
  no retained code/glyph work; legacy literal spelling/unit conversion and
  auto/auto-start-reverse geometry remain supported. Formal SVG suites cover
  authored pixel pairs, SGR/cache and stroke/non-scaling-stroke placement.
  All38 new orientation/algebra GPU cases pass; the formal SVG math
  GPU CTest provides an independent focused gate alongside the full matrix.
- [x] SVG used marker length mathematics: markerWidth/markerHeight resolve in
  the referencing viewport; refX/refY resolve after the used marker dimensions
  against its own viewport/viewBox. Immutable expressions, directional keywords,
  signed refs, negative-size errors, explicit empty sizes/viewBoxes/zero stroke
  scales and atomic layout output. Numeric strokeWidth/non-scaling-stroke/context
  paint/clipping behavior stays shared with measurement and rendering; formal
  SVG suites cover same-marker nested-context reuse, raw/gzip/shared/separate
  documents and SGR. All20 new GPU pixel cases pass; other used-length consumers
  remain below.
- [x] SVG used gradient coordinate mathematics: linear x1/y1/x2/y2 and radial
  cx/cy/r/fx/fy/fr expressions, immutable template inheritance and local literal
  overrides, with focal defaults following resolved centers. Object unit-square
  or actual paint-source viewport axes/normalized diagonal references; viewBox
  percentages independent of meet/slice/none. Strict used radius/domain/range/
  work checks and atomic coordinate output. Formal SVG suites cover same-gradient
  nested-context reuse, raw/gzip/shared/separate documents and SGR/cache;
  all24 new GPU pixel cases pass. Other used-length consumers remain below.
- [x] Outer SVG percentage/math width and height: actual head.unitsPerEm initial
  embedding reference, attribute-order/viewBox independence and atomic root
  viewport admission. Shared typed fixed-reference folding retains no bytecode
  or glyph work; strict positive/finite/range/domain/resource errors. Twelve formal
  SVG suites and16 new GPU pixel cases pass; broader SVG embedding/conformance
  remains below.
- [x] SVG used frame mathematics: nested SVG/symbol/use/image and local-mask
  x/y/width/height expressions, axis-specific parent viewBox/viewport percentages,
  normalized object mask regions and independent mask-content units. Per-axis use
  overrides, symbol geometry attributes, negative positions, zero sizes and strict
  used domain/range/work failures share one resolver. Twelve formal SVG suites
  and20 new GPU pixel cases pass; other used-length consumers remain below.
- [x] SVG used stroke-width mathematics: retained Number/Length expressions,
  percentage hints resolved at the current viewport, declaration inheritance and
  literal overrides. Shared outline/stroke-box/marker resolution, valid zero
  widths and explicit domain/negative/range/work failures. ViewBox normalized
  diagonals also drive literal percent widths/dashes across meet/slice/none.
  Twelve formal SVG suites and19 new GPU pixel cases pass; other used-length
  consumers remain below.
- [x] SVG constant length mathematics: one typed compiler for scalar shape,
  frame/gradient/marker lengths and stroke widths/dash offsets/array components.
  Absolute px/in/cm/mm/Q/pt/pc, SVG Number roots/literal spelling, bounded folding
  without retained bytecode, existing geometry/range/used-value checks and balanced
  dash separators. Twelve formal SVG suites and14 new GPU pixel cases pass;
  contextual units and broader CSS geometry/cascade remain below.
- [x] CSS sin/cos/tan/asin/acos/atan/atan2 and pi/e constants: explicit internal
  Number/Length/Angle/Percentage types, radian or angle forward inputs and typed
  inverse results. Consistent-unit atan2, percentage references, signed-zero axes,
  exact degree quadrants and finite domain/range errors share the bounded math
  owner. Formal math/full-font/cache tests and63 new visible GPU cases pass;
  contextual units and other SVG math consumers remain below.
- [x] CSS pow/sqrt/log/exp functions: number-typed arguments/results with explicit
  unit scaling, natural/optional-base logarithms, valid zero results and bounded
  finite arithmetic. Constant/used domain failures, overflow/zero-producing
  underflow, small nonzero values, operand/instruction limits and immutable
  full-font cache behavior are covered by formal tests;45 new visible GPU cases pass.
- [x] CSS hypot/round/mod/rem functions: consistent typed vector norms and stepped
  values for mask lengths/positions and gradient angles/stops/hints. Four rounding
  strategies, negative steps, signed remainders, specified numeric step defaults,
  used zero-step errors and bounded operation/work/numeric admission. Formal
  rational/pixel/cache tests and45 new visible GPU cases pass; valid zero sizes
  construct with zero drawable cells. Device-context line-width rounding remains below.
- [x] CSS abs/sign functions: typed unary evaluation for mask lengths/positions,
  gradient stops/hints and angles. Percentages resolve before sign evaluation;
  dimensionless sign divisors fail on actual zero, with atomic compile/use errors.
  Signed-zero semantics, shared operation/work limits and full-font cache behavior
  are covered by formal tests;18 new visible GPU scenarios pass. Broader math
  functions remain in the SVG extension item.
- [x] CSS mask length mathematics: absolute px/in/cm/mm/Q/pt/pc, percentages,
  typed calc/min/max/clamp with nested arithmetic and optional clamp bounds.
  Used-size range checking, edge-offset percentage references, inheritance/
  shorthand/cache, immutable bounded document bytecode and strict grammar/type/
  zero-division/numeric/work/storage failures. Formal numeric, mutation, full-font
  and GPU coverage; other SVG lengths and contextual units remain below.
- [x] Gradient angle mathematics: deg/grad/rad/turn, typed calc/min/max/clamp,
  nested arithmetic and optional clamp bounds. Context-independent degree
  reduction retains no document bytecode; root types stay distinct while typed
  inner functions may consume other units. Exact grammar/type/numeric/depth/op/work failures,
  mutation tests, full-font layout/inheritance/cache and24 new visible GPU cases
  pass. Existing zero-draw gradient GPU acceptance remains open below.

- [x] CSS linear/repeating-linear transition hints: typed length/percentage hints,
  joint color/hint fixup, premultiplied power interpolation and analytic clipped
  triangle integration. Bounded declaration/math/work/storage admission, atomic
  failure and immutable SGR/cache behavior pass CPU tests.21 new visible GPU
  scenarios pass;3 new zero-draw cases join the deferred observation below.
- [x] Gzip font sources (single/multiple members): content-based decoding before all raw
  font admission and direct/file selection. BDF/PCF/FNT/NE-FON and SFNT fixtures
  retain exact bytes/metrics/pixels/cache/index/weight/strike behavior. CRC/ISIZE,
  headers, truncation/trailing/nested transport,64MiB encoded/decoded bounds and
  bounded zlib workspace fail explicitly; no implicit decoder retry. Up to4096
  individually validated members concatenate into one font; empty members count,
  empty aggregate fails. Exact aggregate allocation follows bounded validation.
  Published file assets own decoded content. Formal source/full-font/file and
 72 gzip GPU cases pass, including48 multi-member cases.

- [x] Bzip2 font sources: single/concatenated same-codec members and block sizes1..9,
  including empty members with a nonempty aggregate. Shared64MiB byte/4096-member
  admission and32KiB validation window,8MiB decoder workspace, strict CRC/data/
  truncation/trailing/mixed/nested failures and no decoder retry. Direct and
  native file paths preserve raw font/weight/index/size/cache/pixels. libbzip2
  is integrated through vcpkg with runtime/export/license declarations; formal
  source/full-font/file tests and72 new GPU cases pass.

- [x] Unix compress .Z font sources:9..16-bit block/nonblock LZW, width growth,
  CLEAR/repeated CLEAR, full dictionaries and KwKwK. One strict two-phase state
  machine validates/counts then emits exact owned bytes, at most768KiB metadata
  per phase and64MiB encoded/decoded. Header/code/padding/nested/quota errors
  fail before publication, with no decoder retry. Physical EOF has no checksum
  or independent members; valid changed/shortened code streams cannot be
  detected without external integrity.209 source and1466 full-font cases pass,
  including direct/file/weight/index/size/cache routes;72 new GPU cases pass.

## Remaining implementation work

- [ ] Complete CSS linear/repeating-linear gradient GPU acceptance. Declaration
  parsing, bounded stops/angles/fixup, source-aware rendering, inheritance, mixed
  layers and whole-font/cache output are implemented and pass CPU tests. Visible
  gradient GPU cases pass;11 zero-draw scenarios report INVALID_DATA (tracked
  below). Keep this acceptance open and continue other features while graphics
  investigation is deferred. Public syntax is now admitted by the build; the
  installed executable remains at the previous mask-math stage.
- [ ] SVG extensions outside the current vector profile:
  additional CSS image sources (radial/conic gradients,
  alternate interpolation spaces, image-set/external resources),
  contextual length units, device-context line-width rounding and additional functions/syntax beyond the admitted
  mask-length math profile; percentage-reference consistency outside the admitted
  consumers, general CSS geometry/cascade/stylesheets and other SVG2
  initial-value semantics beyond the completed ellipse/image sizing profile,
  additional image precision/color-profile/format
  variants, CSS/color/unit syntax and metadata namespaces;
  exact correlated subpixel clipping coverage; full OpenType SVG conformance.
  Bounded dash calibration also retains an observed capacity rejection for a
  128x128 rounded rect (rx16, pathLength512, dash64/32, stroke16), for both cached
  and used geometry. Formal regression pins that result; its cause and broader
  admissible numeric range remain unestablished.
- [ ] Remaining font formats and variants outside the admitted profiles
  (vertical-only BDF, additional fractional fields and broader scalable/device
  metric profiles, other compressed containers
  outside gzip/bzip2/Unix compress, unlisted PCF encodings; other FNT
  DBCS charsets and vector/color/ABC formats).
  Unsupported formats fail.
- [ ] Standalone release packaging and clean-machine runtime/dependency acceptance;
  CPack Runtime-only Windows ZIP and SHA256 output, selected-toolchain compiler
  runtime, adjacent DLL/ConPTY deployment and license/explicit-font instructions
  are implemented. Formal artifact extraction checks normal/delayed PE import
  closure and runs the extracted executable without SDK/vcpkg PATH. Clean-machine
  runtime/dependency and physical driver acceptance remain open.

## Tracked extensions

- [x] Native tab detach: preserve sessions, split topology/ratios/focus/zoom and
  custom names; independent per-window config/font handles/render/input ownership,
  with immutable CPU font payloads shared by clones. Windows use the explicit
  process quota on one GUI thread and process Component graph. First failure shuts down
  the process; normal close affects only its window.
- [x] Mouse tab transfer: drag outside the source window to detach near the
  pointer, or insert into another same-process window's tab bar with a native
  insertion marker. Whole Session/split/name/launch ownership and process identity
  move without restarting PTYs. Merge retains the destination's font/settings,
  assigns a collision-free local ID, works at full count quotas and closes an
  empty source. Escape, capture loss and invalid targets cancel. Independent
  processes cannot merge; physical pointer and mixed-monitor acceptance remain
  separate from native message/ownership regression evidence. See
  [tab dragging and editing](CONFIGURATION.md#tab-labels-and-editing).
- [x] Pane detach: move the focused session into an independent native window;
  retain survivor sessions, expand their layout and preserve the source worker.
  Single-pane detach moves the tab. Palette and configurable/default shortcuts.
- [x] Per-tab launch profiles: explicit command/directory/title, bounded named
  configuration sections with include/clone diagnostics, native picker and
  palette/keyboard entry, explicit initial --profile selection, retained launch
  snapshots through new-tab/split/reload/reorder/detach/window close. User-confirmed
  scope is launch settings; font/render configuration stays window-owned.
- [ ] Persisted sessions: confirmed scope is layout, launch settings, terminal
  text and scrollback, with new shell processes on restore. Complete transcript
  export/import, locked TermIO capture/pre-child import, immutable config-source
  replay and bounded version4 workspace codec are implemented and tested.
  Native capture and multi-window activation now restore independent windows,
  tabs/profiles/splits/names/focus/zoom and archived text into new shells. Explicit
  --restore-session FILE passes actual-executable Unicode-path acceptance.
  Production save/save-as shortcuts and palette commands now capture and commit
  through one local transactional NTFS provider. Native picker accept/cancel,
  overwrite identity/security/mandatory-label/ADS preservation and actual saved
  file -> executable restore are covered. No autosave or fallback writer.
  Snapshot window/tab storage and capture/restore plans are now dynamic within
  their byte budgets; the former eight-entry archive restrictions are removed.
  Other filesystems/remote shares and EFS support remain unimplemented; TxF's
  future Windows availability is limited. Broader filesystem publication and
  crash/power-loss acceptance remain open, so full persistence stays unchecked.
  See the protocol and validation evidence in IMPLEMENTATION.md.

## Acceptance and measurement work

- Kitty compatibility limits remain explicit: local-drive file paths only;
  compressed/PNG shared-memory sources require S. No automatic eviction or disk
  cache. Full protocol compatibility and native-window acceptance are not claimed.
- [ ] Unlocked-desktop UI regression for config includes, pane zoom/order/names/detach;
  previous samples were obscured by LockScreenBackstopFrame; current adjacent
  splits samples report Chrome_WidgetWin_1 over the tested points. Native detach
  owner/state/posted-input tests pass, without establishing physical pixel acceptance.
- [ ] Physical modern IME GCS composition/result, language/DPI and candidate-window acceptance.
- [x] Deterministic VT byte-mutation and streaming-equivalence regression on both compilers.
- [x] First-party headless VT AddressSanitizer qualification2026-11-04:
  win-msvc-asan-user provides isolated configure/build/test/install presets,
  selected VsDevCmd runtime and nonincremental RelWithDebInfo linking. The full
  439-step graph and12 existing CTests pass,391 actual cases/75335 assertions;
  deterministic mutation remains16/16048, with original deadlines/oracles.
  Both existing Release full graphs and their16/16048 VT fuzz scopes also pass.
  No SDK/vendor instrumentation or whole-product memory-safety claim. See
  [profile and evidence](IMPLEMENTATION.md#instrumented-vt-qualification-stability-slice85-2026-11-04).
- [x] Bounded VT coverage-guided campaign2026-11-04: shared oracle/C libFuzzer
  entry and isolated win-msvc-fuzz-user configure/build/test/install profiles,
  using MSVC ASan and its actual /MD runtime. Complete125-step graph and formal
  CTest pass,4096 executed units,9888 inline counters, feedback features2806->6001,
  peak RSS354MiB. The source16-file corpus stays unchanged;502 new active corpus
  files remain in the build tree, no crash/timeout/ASan finding in this campaign.
  All three affected existing profiles pass their16/16048 deterministic oracle.
  No MinGW flag/ABI substitution; no whole-product coverage claim. See
  [campaign/limits/evidence](IMPLEMENTATION.md#coverage-guided-vt-campaign-stability-slice86-2026-11-04).
- [ ] VT conformance suites, longer/broader coverage-guided campaigns (including
  boundary input sizes) and broader sanitizer qualification, including SDK/vendor,
  native desktop and concurrency scopes. The current LLVM-MinGW GNU compiler
  rejects fuzzer-no-link; runtime archive presence does not establish capability.
- [ ] Measure allocation behavior, sustained resize latency and rendering performance.

## Unresolved observations (cause not established)

- [x] HIGH dependency correction2026-11-04: reverse OT tag conversion could
  dereference NULL after language intern refusal or a nullable default result.
  Original GNU formal CTest reproduces SegFault at the first OOM/node case.
  HarfBuzz11.3.3#22 returns the invalid language before suffix work, preserving
  script output and the first error, with no replacement language or retry.
  Twenty-one new cases cover every four intern admission OOM/CAP, terminal/closed
  scope, legitimate defaults, optional outputs and exact native mappings/reuse.
  An authored DFLT round-trip oracle was corrected to the existing native dflt
  result without changing production mapping. Both complete compiler graphs,
  four language suites (63 cases/1125 assertions per ABI) and Runtime fixture/
  check2/2 pass. The reverse API has no current GUI caller; this does not establish
  a cause for the separate split exit observation or complete CPU admission. See
  [protocol/evidence](IMPLEMENTATION.md#dependent-language-conversion-failure-stability-slice84-2026-11-04).

- [ ] MED: resource slice61 font_config_window positive startup kind0 fails its
  visible contrast check on both ABIs (app_test.c:971). Input desktop Default;
  sampled window is LockScreenBackstopFrame PID8368/root0x5C8206E, not the tested
  ClearTTY HWND. Six error cases pass; whole native selection is6/7 per ABI,
  GNU20.62s/MSVC21.38s. Offscreen styles/coverage, watch, Session, restore/reload,
  all10 core CTests and both packages pass. Logs hb-owner-{gnu,msvc}-native.log.
  These observations do not prove a HarfBuzz/font/driver defect or physical pixel
  acceptance. Keep the original oracle/deadline and all seven cases; repeat only
  the missing desktop gate after an established availability change.

- [ ] MED: resource slice59's desktop OSC52 regression stops at its original
  system clipboard snapshot on both ABIs: OpenClipboard false/native5,
  GTY_TIMEOUT,5/5 cases fail before sentinel/protocol trigger. Logs
  `jpeg-owner-{gnu,msvc}-tests.log` preserve the result. Read-only OS metadata
  reports Default input desktop, chrome/Chrome_MessageWindow clipboard owner,
  no GetOpenClipboardWindow holder. These observations do not establish why
  access was denied; do not label it a secure-desktop or JPEG/driver defect.
  No content was read by the diagnostic, no retry/skip or clipboard policy
  change. Repeat only the missing desktop selection after an established
  availability change; retain the11 successful scopes. Earlier5/187 passes are
  historical evidence, not this run's result.

- [x] MED test-fixture correction2026-11-03: the external strict-capacity split
  case tried a fifth pane after assuming a4-pane maximum, while its primary INI
  allowed16. Its timeout did not exercise a quota refusal. That scenario now
  writes its own explicit4-pane/8-tab INI and derives triggers from the same quota
  constants. Both compiler strict-failure scopes pass8 cases/147 assertions. The
  general16-pane fixture and product's configurable limit are unchanged. This
  does not resolve the separate intermittent split exit1 observation below.

- [ ] HIGH observation: supplementary-plane input into a ConPTY child using
  ReadFile with CP_UTF8 produced two U+FFFD values for an emoji; Chinese bytes
  were preserved. Evidence: drop-gnu-native.log and drop-gnu-window-diagnostic.log
  (exit204, exact byte diagnostic). The same complete paste passes through
  ReadConsoleW, including its original UTF16 surrogate pair and bracket framing
  (drop-gnu-window-wide.log, drop-msvc-tests.log). Follow-up2026-11-03 formal
  qualification directly injects the same UTF16 records using WriteConsoleInputW
  INSIDE the child, bypassing ClearTTY GUI/formatter/queue/pipe for target data.
  Both direct and transported cases retain the exact Chinese/emoji pair via
  ReadConsoleW, while ReadFile returns the same Chinese plus two U+FFFD values.
  Thus the failure boundary is the pinned1.25.260930003 console host's raw byte
  conversion, independently of ClearTTY's input path. Both compiler PTY suites
  pass29/214 including these characterization cases; this does NOT certify
  correct legacy UTF8 input. Keep the dependency limitation open until a reviewed
  host fix and exact original-byte acceptance replace the failure expectation.
  Current upstream [ReadCharacterInput](https://github.com/microsoft/terminal/blob/main/src/host/stream.cpp)
  passes one UTF16 unit at a time to
  [InputBuffer::Consume](https://github.com/microsoft/terminal/blob/main/src/host/inputBuffer.cpp),
  consistent with the observed split conversion; this source comparison is not
  a claim that the precise pinned binary commit was audited. No product decoder fallback, glyph
  substitution, retry or original-input rewriting was added. Keep this open.

- [x] MED: native application CTests omitted their last result/summary. The
  same-run original MSVC Session JUnit has all19 cases/no failures and a closed
  report, establishing buffered output loss for that reproduction. Explicit
  checked stream completion in the test entry point restores the final results
  and summaries. Independent JUnit files and process-boundary failure tests now
  preserve verification evidence. This does not retrospectively certify earlier
  incomplete logs or explain later native module/driver teardown behavior.
- [ ] HIGH: intermittent application exit1 after creating a split; external-window
  diagnostics confirm process exit without a captured unhandled exception. Exact
  failure origin remains unknown; passing private-loop/full samples are not a fix.
- [ ] MED: intermittent title/pixel/config-reload readiness observations.
- [x] HIGH: external `cleartty_app_test` synthetic-IME case
  `consumes user chords before translation and routes IME characters once`
  times out waiting10s for cmd to exit8 on both compiler ABIs. Slice56 logs
  `component-owner-gnu-tests.log`, `component-owner-gnu-tests-fixed.log` and
  `component-owner-msvc-tests.log` retain the failures. Waiting for an explicit
  child-shell title before input succeeds but does not eliminate the timeout.
  Resolved2026-11-03: STARTCOMPOSITION called the generic cancellation path,
  which used PeekMessage to delete queued commits, END and following text/Enter.
  It now cancels old key/surrogate/prefix state without purging the new
  composition. Other existing owner/mode/focus cancellation fences retain their
  queue policy. A new queued Chinese/emoji/end/following-text regression validates
  exact ordered bytes and once-only delivery. Both ABI7/7 selections pass,
  including the original cmd exit8/once-only contract (window9/229); package
  fixture/tests2/2 each pass. No deadline/expected-result/skip or product fallback
  change. Root accounting was not the cause. Physical IME acceptance remains
  separate. See [evidence](IMPLEMENTATION.md#queued-ime-transaction-preservation-stability-slice57-2026-11-03).
- [x] MED / test-fixture isolation: numbered-tab Save as acceptance reported
  Native=2/dialog=0/posted=0/timedout=0 on both ABIs (workspace48/49 at that stage).
  workspace_stop removed only WM_QUIT; an ordinary queued message could defer
  quit generation and leak it into the next native modal dialog. One seeded
  WM_NULL/restart/real-picker regression reproduces the exact original failure
  on both ABIs before correction. Retiring the whole private queue after all
  fixture windows/workers stop fixes it. Final four-CTest selections pass on
  both ABIs, including workspace50/50 and real native acceptance/decode. Production
  app.c and both GUI executable hashes remain unchanged; no picker retry,
  substitute, error suppression, skip or relaxed oracle. Earlier same-code logs
  remain historical evidence, not proof that every occurrence shares this cause.
  See [causal evidence](IMPLEMENTATION.md#native-save-as-fixture-isolation-review-2026-11-04).
- [ ] MED: ConPTY height-large readiness timeout observed in the height-resize stage.
- [ ] MED: GPU golden CTest reported6575.77s elapsed despite its30s timeout
  (theme-palette-regression.log). Unchanged30s single-test retest passed1.16s,
  then the full non-e2e63 selection passed75.84s. Elapsed-time cause is unknown;
  this is not a confirmed rendering bug or a timeout fix. Keep graphics diagnosis last.
- [ ] MED: rendering/readback reports GTY_INVALID_DATA when the first SVG glyph
  emits no drawable cells (negative used mask size, a hint coincident with its
  opaque endpoint, or fully transparent mixed mask). Gradient CPU admission/output
  passes. Priming a same-face outline does
  not remove it; without readback,last_status still returns INVALID_DATA. Initial/
  follow-up evidence: svg-linear-integration-gpu-initial.log, non-e2e.log,
  gpu-startup-final.log and gpu-final.log (same svg-linear-integration- prefix).
  Cause is not established. Graphics investigation remains last.

## Recently completed

- [x] Explicit color themes compose through the same configuration schema/walker,
  with main settings taking precedence, exact defining paths, strict shared
  budgets and immutable save/restore inputs. No theme search or fallback. Effective
  live recoloring is completed in GAP-10. Light/dark switching and images remain
  separate work. Runtime package includes an explicitly selected example theme.
- [x] Font clones retain one immutable CPU payload/atlas and own independent HB
  buffers. Checked Salts atomic references preserve payload/callback lifetime
  across root destruction and concurrent rendering. GPU contexts/textures stay
  window-owned. A keyed process-wide font cache and aggregate resource quotas
  remain pending; independent constructor calls are not deduplicated.

- [x] Missing font coverage no longer terminates the terminal. Only explicitly
  configured primary/style faces and coverage faces supply glyphs. Selection uses
  the requested style's primary and the shared whole-grapheme coverage chain;
  unavailable styles or uncovered clusters emit no ink with original
  text/grid/background/cursor/selection retained. Runs split at missing
  clusters; shaped glyph0 also omits its complete cluster without .notdef ink.
  Core coverage/copy/width/capacity/corrupt-handle tests, bitmap/golden oracles,
  focused GPU clearing and a real cmd Chinese-output -> next-command/exit23 case
  verify the behavior. Normal cmd startup is restored; no banner workaround.

- [x] Actual system clipboard paste (user verified).
- [x] Primary width reflow and ConPTY-compatible height-only resize/history behavior.
- [x] Word/visual-line selection and row-token retention for unchanged visible rows.
- [x] OSC 8 and soft-wrapped HTTP/HTTPS Ctrl-hover/open routing.
- [x] Tabs, split panes, divider ratios and keyboard/palette pane resizing.
- [x] Search, command palette, configuration generation reload and system IME integration.

## Deferred graphics investigation (after missing features, per user)

- [ ] HIGH impact observation: NVIDIA/CNG teardown access violation; independent
  bare-WGL reproduction and crash dumps retained. Cause is unconfirmed; this is
  not classified as a ClearTTY bug. Existing passing regressions prove no fix.
  During pane-controller validation, app_detach_test also exited with c0000005
  in bcryptPrimitives.dll+0x2eb39 near its final dialog-gating case
  (topology-native.log; Windows event1000/1001). Its temporary WER dump was no
  longer present and no local debugger was available. Unchanged binary retest
  passed19.56s (topology-detach-repeat.log). This observation does not establish
  the same cause as the retained earlier dumps, or a fix; keep diagnosis deferred.
  During render allocation accounting validation, app_interaction_test also
  reported c0000005 near its final caret-positioning failure case. Windows
  event1000 names bcryptPrimitives.dll10.0.26100.9711+0x2eb39, report
  9c9f9a4c-82cb-45ef-b47e-316033dae70a (render-allocation-adjacent.log).
  Standalone repeat passed3.17s (render-allocation-interaction-repeat.log), but
  the final legacy case omitted its result/summary. Root cause is unconfirmed;
  matching the earlier fault offset and passing a repeat establish no fix.
- [ ] Hardware/driver TDR and GPU OOM validation.

## GPU logical storage quota (2026-11-01)

- [x] Required startup `limits.gpu_storage_bytes_max`, positive uint64; daily and
  portable examples explicitly select1GiB. Restore requires matching limits.
- [x] Process-owned atomic ledger shared by render workers/windows. Every
  BufferData/TexImage2D charges buffers, all font atlases, frame targets and Kitty
  textures; old+new replacement peaks are admitted before native storage calls.
- [x] CPU candidates borrow the same owner; GPU errors keep reservations until
  teardown, named resource retirement returns bytes exactly once. No eviction,
  retry or implicit limits. Logical bytes are not physical VRAM/driver metadata.
- [ ] Complete CPU storage admission still needs allocator-aware retained SVG
  tstr/Map/Base64 and opaque native/platform/dependency boundaries. The identified
  HarfBuzz language list now has an explicit process owner. No CPU quota key exposed.
