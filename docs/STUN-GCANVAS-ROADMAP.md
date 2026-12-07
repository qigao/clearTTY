# ClearTTY: portable terminal core and Stun/gCanvas application

Date: 2026-11-28. Status: migration design and first target-boundary change,
not completed cross-platform product qualification.

Tracking: [#16](https://github.com/qigao/clearTTY/issues/16).
Reviewed ClearTTY [5c2d76d](https://github.com/qigao/clearTTY/tree/5c2d76d36e77aa4b81f59f19ab2e06802d6b9572)
and Stun [765950a](https://github.com/qigao/stun/tree/765950a6d027db3f570a9e24692dd9b678191913).
The verified existing Windows native baseline is PR #1's 27 selected CTests.
It is not evidence for this new architecture.

## Decision

Retain the C11 terminal model and its actual ownership/behavior. Use gCanvas
for the new backend-neutral terminal view, and FlexUI for the application
shell once the linked Widget and SDK graph are qualified. Do not replace
the terminal with a UI text control, nor create an Element per cell. Do not
maintain a second independent GL/Vulkan/GLES renderer inside ClearTTY.

```mermaid
flowchart TD
    H["Platform / FlexUI owner thread"] --> A["Application: tabs, layout, commands"]
    A --> S["Session owner / stable identity"]
    S --> T["TermIO: async read/write and resize"]
    T --> P["ConPTY or POSIX PTY"]
    T --> V["VT / Screen / history"]
    V -->|"owned snapshots + damage"| B["TerminalCanvas CPU preparation"]
    B -->|"positioned, bounded commands"| C["gCanvas Context on host owner thread"]
    C --> G["GL / GLES / Vulkan"]
    A -->|"one native input translator"| T
```

### Source facts and gaps

| Boundary | Confirmed at the reviewed revisions | Migration decision |
| --- | --- | --- |
| Terminal libraries | Existing Common, VT, Term, Render, Font, Control static targets | Preserve their source and tests; no cosmetic directory rewrite |
| Windows graphics | Platform links opengl32/GLAD and native WGL renderer; not a GLFW dependency in the inspected ClearTTY target | Retire private renderer after parity; keep native services that remain necessary |
| Native I/O | pty_win32 and termio_win32 are independent of GL; TermIO also directly uses the Win32 local image-source service | M1a separates the real transport target; later replace native image-source callback and native synchronization as appropriate |
| gCanvas | Core/GL/GLES/Vulkan/AndroidEGL and optional GLFW Window export; Context is owner-thread confined | Select backend explicitly, no fallback; use public Context/host contract |
| Text | ClearTTY builds positioned shaped rows, multiple R8/RGBA8 atlases and layered/linear/COLR/SVG paint instructions; gCanvas Font currently has codepoint-based measurements | Keep ClearTTY Font owner and terminal glyph placement until qualified common equivalents; plain draw_text is not a replacement |
| Images | gCanvas supports source rectangles and retained image pixels but public images/fonts live until Context teardown | Qualify bounded independent retirement and region batching, not Context recreation as normal cache eviction |
| Tango | Stun #342 tracks GPU cell-grid work; #344/#374 were verified open Draft | Reuse common cell-grid and fence designs after merge; no direct dependency on Draft stacks or a second VT model |
| FlexUI | Package config exposes PluginSDK/Services/PluginHost, not installed Core | M2 can use gCanvas directly. M3 uses actual linked native Widget and real export contract, tracked upstream |

Sources:
[ClearTTY render.h](../include/cleartty/render.h),
[render backend](../include/cleartty/render_backend.h),
[font API](../include/cleartty/font.h),
[PTY API](../include/cleartty/pty.h),
[gCanvas host protocol](https://github.com/qigao/stun/blob/765950a6d027db3f570a9e24692dd9b678191913/shared/gcanvas/docs/host-and-resource-protocol.md),
[gCanvas Context](https://github.com/qigao/stun/blob/765950a6d027db3f570a9e24692dd9b678191913/shared/gcanvas/include/gcanvas/context.hpp),
[FlexUI package config](https://github.com/qigao/stun/blob/765950a6d027db3f570a9e24692dd9b678191913/flexUI/cmake/FlexUIConfig.cmake.in).

## M1: actual dependency migration, not target aliases

Stun selects SaltsBase 0.1.8, CMeta 0.1.7 and SaltsUtils 0.1.4. ClearTTY
currently consumes monolithic Salts from 6cf093dc plus its alignment patch.
Do not link both graphs. The following table records source-confirmed target
names and remaining migration work; it is not an ABI compatibility claim.

| Historical dependency | Current target or candidate owner | Work |
| --- | --- | --- |
| Salts::Core | SaltsBase / Salts::Core | Update old flat vstr/tstr and other includes to canonical headers (e.g. core/vstr.h), audit ownership and signatures |
| Salts::Unicode, Salts::TinyTest | SaltsBase / same targets | Preserve Unicode version and current strict terminal semantics, run real existing tests |
| Salts::UriParser | SaltsBase / Salts::URI | Confirm actual URI parser header/API and replace old target |
| Salts::Concurrency, Salts::Platform | SaltsBase Core and NativeIO are candidates | Map each used ring/atomic/thread/filesystem API and its actual export; no blind target alias |
| Salts::CSTL | CMeta::CSTL | Use current allocator contract, audit Map/Vec and exact allocation extents |
| Salts::CMeta | CMeta::CMeta | Migrate actual descriptor/projection callers |
| Salts::Component | CMeta ACE/Provider | Rewrite or simplify actual component host/provider lifecycle, not a link-name change: src/control/components.c uses salts_component_context/deployment APIs |
| SaltsUtils | Only if actual current application needs an exported module | Do not import all Stun dependencies into terminal core |

Source references:
[SaltsBase v0.1.8](https://github.com/qigao/salts-base/tree/v0.1.8),
[URI target](https://github.com/qigao/salts-base/blob/v0.1.8/parser/uri/CMakeLists.txt),
[CMeta v0.1.7](https://github.com/qigao/cmeta/tree/v0.1.7),
[current CSTL allocator](https://github.com/qigao/cmeta/blob/v0.1.7/cstl/include/cstl/allocator.h),
[current Map](https://github.com/qigao/cmeta/blob/v0.1.7/cstl/include/cstl/map.h).
The inspected ordinary Map API still has no explicit allocator parameter.
Whether a shared Map extension is necessary depends on retained font paths.

M1a is deliberately small: build ClearTTY::Transport from pty_win32,
termio_win32 and image_media_win32, link the existing Platform to it, and
link existing real PTY/TermIO/notification/progress/image-media tests directly
to Transport. Export the actual new static target. Condition the existing
GLAD WGL dependency on Windows in the manifest. Keep the complete configured
Windows graph and existing native workflow. This does not remove the Windows
SDK/graphics configure dependencies from that full profile and does not
implement POSIX transport or complete the SDK migration.

Next: map the real source/header dependencies and update the actual SDK
restore and CMake graph (including the exported config and existing tests).
Enable explicit native headless library builds on Linux/macOS. Keep graphics
and native provider dependencies at their target boundaries; do not add
dummy native services or consumer/installer/probe projects.

## TerminalCanvas and host lifecycle

Screen is the authority for grapheme, wide-cell continuation, reflow, selection,
history and VT attributes. Existing C11 font shaping/atlas and paint semantics
are authoritative until the shared replacement is verified. The C++ bridge
must expose real C linkage and correct ownership; current render.h contains
std430 layout assertions and GPU-oriented packed records. Do not pass these as
a new cross-library C++ ABI without a reviewed conversion and actual build.

A frame carries immutable snapshot identity, logical grid metrics, positioned
glyphs/atlas pages, bounded damage and ordered draw commands. CPU preparation
may be asynchronous; only the owning host thread creates, uses, resizes,
presents and destroys the gCanvas Context and Window. A coalesced wake and
bounded snapshot/command handoff feed that thread. No second UI loop, no
render worker accessing the same Context and no platform-independent sleep loop.
One Screen damage consumer. A rejected preparation preserves current state;
post-submit errors fence admission and retain the first error through retirement.

Use gCanvas source-region draws as the first real integration primitive and
extend shared positioned batches/page upload only where needed. The shared
API must distinguish monochrome mask, intrinsic color, linear premultiplied
and layered paint semantics; preserve clip/draw ordering and terminal cell
position, not the ordinary UI text advances. Existing GL/GLES batch limits,
glyph page admission and resource retirement require upstream work. A submitted
or presented frame and actual GPU fence retirement are distinct; a native
request ACK alone proves neither. Do not free a borrowed image/atlas merely
because a new frame has been queued.

First native proof: real Windows ConPTY child plus gCanvas GL, then Vulkan.
Compare authored framebuffer pixels and child-observed bytes, including CJK,
combining/wide glyphs, color attributes, cursor, selection, clipping, images,
resize and resource replacement. Keep complex COLR/SVG/linear paint parity
as an explicit renderer-removal gate. Use Linux GL/Vulkan with real POSIX PTY
once available; macOS Vulkan needs a qualified portability implementation.
Android uses GLES/EGL with a real Surface lifecycle; compile alone is not
device qualification. Keep existing private WGL renderer only until equivalent
behavior is qualified, then remove it and its obsolete dependencies.

## Upstream reuse and roadmap

- Stun [#342](https://github.com/qigao/stun/issues/342): Tango GPU cell-grid.
- Stun [#74](https://github.com/qigao/stun/issues/74),
  [#408](https://github.com/qigao/stun/issues/408),
  [#409](https://github.com/qigao/stun/issues/409): shaped runs, bounded atlas
  pages, ordered texture batches.
- Stun [#159](https://github.com/qigao/stun/issues/159),
  [#410](https://github.com/qigao/stun/issues/410): GPU lifetime and measurements.
- Stun [#375](https://github.com/qigao/stun/issues/375),
  [#31](https://github.com/qigao/stun/issues/31): linked widgets and Core SDK.
- Stun [#403](https://github.com/qigao/stun/issues/403): native pointer capture.
- Stun [#414](https://github.com/qigao/stun/issues/414): optional effects;
  not a prerequisite for a terminal.

| Stage | Issue | Completion gate |
| --- | --- | --- |
| M0 | #17 | Actual source/SDK/owner contract and initial integration evidence |
| M1 | #18 | Canonical SDK, portable real C11 build/tests, independent native providers |
| M2 | #19 | Real positioned gCanvas terminal frame and child bytes, resource and parity evidence |
| M3 | #20 | One linked FlexUI TerminalCanvas, native commands, tabs, split and workspace |
| M4 | #21 | Real POSIX PTY, argv/env/cwd, resize/cancel/exit; native host services |
| M5 | #22 | Android GLES/EGL, touch/IME, real local or remote terminal and Surface replacement |
| M6 | #23 | Same workload/backend performance and optional bounded visual effects |

M4 can proceed alongside M2/M3 after the portable transport contract is ready.
Keep #3 as resource acceptance tracker: #4–#6 conditional/deferred, #7–#15
retained with the new shared boundaries. The old resource plan defines useful
invariants, not an obligation to implement a renderer that will be replaced.
CPU quota applies only to an explicitly proven accounting domain; no claim
about whole RSS, driver-private allocations or shell memory.

Use normal full configured builds and formal CTest tests; Windows LLVM-MinGW,
Linux/macOS host Clang; curl for external downloads and selected immutable
SDK/cache identity. No MSVC CI, Mono, installer/consumer tests, probes or
fallback. Record exact revision and actual tested platform, API, driver and
environment. The headless core, real child, GPU readback, visible desktop,
physical input and normal final process exit are separate acceptance scopes.

## M1b: reusable Session provider and native service graph

After #24, extract the actual typed native Session dispatch and required
selection/link/IME facets from the private Win32 application component graph
into Transport (session_native.h / session_native.c). The old app uses the
same binding and lifetime; its injected fixtures retain the actual callbacks,
not wrapper copies. A new host supplies its own stable borrowed identity and
uses the existing Session admission/registry/count leases. Binding performs
no allocations or I/O. Native construction, input, exit and retirement still
use the original TermIO owner.

Separate Win32Render (legacy renderer and native render worker) from Platform
(native services) and Transport. The app and GPU tests explicitly link
Win32Render. CLI/settings and native services no longer pull in that target.
The full Windows graph still configures and compiles the old renderer until
replacement parity. A new formal native_session_test uses real ConPTY and the
extracted provider, without creating a window or linking the legacy renderer;
it observes child titles, input and exit status, worker/session admission,
registry expiry and selected allocation release. Run it in the existing
native CTest gate; no new workflow or probe executable.

The split SDK migration remains separate. Current CMeta v0.1.7 and SaltsBase
v0.1.8 need real API mapping, not target aliases. The source-level boundary
change is not evidence of a migrated SDK, POSIX PTY or gCanvas/FlexUI app.

## M1c: remove historical dynamic Component graph from fixed linked owners

The recording service has one statically known backend; the existing Win32
application has three linked factory views and one host open/run/close owner.
Do not port these fixed graphs to a second service runtime just to preserve
the retiring WGL application. Bind the existing CMeta typed interfaces directly,
without changing Session providers, application bootstrap, VT, or graphics.
Future FlexUI application integration can use its actual host and service graph;
this does not replace CMeta ACE in Stun or introduce a generic graph engine.

The application root copies the selected allocator and linked service views,
opens once before publishing the root, and closes exactly once even on
partial open failure. The original error is returned. Withdraw surface
admission before close; keep services and allocation live through callbacks.
Reject stop during run or close; only after successful close may services
be withdrawn and the root released. The recording service still owns one
allocation and invalidates the borrowed service before release.

Remove the historical Salts::Component link dependency from Control. Retain
the existing owner tests, add a reentrant-close regression, and include
control_test, app_components_test and session_test in the normal Windows
native CTest gate. This is a source-level prerequisite for the current
SDK migration, not evidence that the new SaltsBase/CMeta SDK already builds.
The remaining native filesystem publication APIs (cmeta_fs.h), Unicode
names and current CMeta reflection/container contracts still need migration.

## M1d: selected released SDK graph (historical migration record)

This migration branch starts from the M1c qualified file tree; do not merge it
before all production and test sources and build profiles have been ported and
normal exact-head CI passes. The new CMake graph selects SaltsBase 0.1.8 and
CMeta 0.1.7, not the historical Salts package. The restore script records real
published release SHA256 values for Windows LLVM-MinGW x64, Linux Clang
x64/ARM64, macOS ARM64 and Android x64/ARM64; Windows ARM64 and macOS x64
remain absent at the selected versions. Only the Windows x64 workflow is wired
at this stage, not a declaration that all these platforms work.

The existing native workflow replaces the historical patched source build with
curl-based immutable release restoration and provenance. The script is adapted
from the reviewed Stun restore implementation because vcpkg-cache v0.1.9
currently accepts ZIP/tar.xz, whereas these SDK releases use plain tar. No
alternative SDK, fallback or compatibility header is introduced.

Initial source migration replaces canonical Core/Unicode/FS headers and names
at reviewed terminal and native call sites. Remaining header/source/fixture
inventory, current CMeta metadata/allocator API differences and native
platform ABI are still open. Keep old test semantics and require the full
configured product and original 31 formal suites before the migration is ready.

### M1d source migration continuation

Swept all 185 production C/H files, 79 public headers and 255 test C/H files
for the known legacy Core/Unicode/FS/thread import and symbol families. Updated
canonical SDK imports and actual unicode_*, fs_* and sync_* call sites. Keep
existing tests and fixtures, including allocator and threading cases. Source
sweep alone does not prove ABI or build correctness; the real released SDK
product build and the existing 31-test gate are required.

The existing Windows-only font/render golden tests depended on the historical
bundled cmeta_sha256 implementation. Use the platform BCrypt SHA-256 provider
in a test-only helper, retaining the original expected digest bytes and error
assertion. The old unregistered package test source is likewise adjusted but
is not added to CTest. No new crypto library, installer/consumer test or
alternate hash algorithm. Linux/macOS golden portability is separate work.

### M1d native acceptance

PR #27 merged as `7c9b4bc714e1937aad6b611da18c6474af2a62d3`. [Native Windows #21](https://github.com/qigao/clearTTY/actions/runs/46152564543) succeeded on `a5cd2f74ac785815f0b6a80d7737717ec2274441`: the released SaltsBase 0.1.8 / CMeta 0.1.7 archives, complete Windows build (507/507), and all 31 selected core/ConPTY tests (13.53 s). The previous source migration notes above are historical, not a current claim of missing Windows build evidence.

## M1e: first Linux native headless profile

M1 (#18) is not finished by the Windows migration. Select Linux x64 first, using the existing immutable linux-clang-x64 SDK profile and host Clang, with the product-owned allocator overlays and canonical curl/files vcpkg bootstrap (x64-linux). Configure and build all six production library targets and every registered headless test executable. Do not add fake transports, a graphics host, package or installer tests, or an SDK probe.

The Linux application and native PTY are not implemented in this slice. The headless preset explicitly disables the application and package; requesting the existing Windows application outside Windows is an error. Linux libm dependencies and the static HarfBuzz C++ link closure must be expressed in real target exports, not supplied by test executables or a legacy compatibility library.

The first Linux formal CTest selection contains 39 existing suites: the 26 portable suites in the Windows #21 gate, five workspace suites and eight render command/worker/ownership suites. The existing Windows 31-suite preset and complete Windows graph remain unchanged. The rest of the headless executables still build; execution of other suites, installed-font and full GPU qualification remain separate. No new probe tests or source-marker assertions. Record the actual exact-head SDK restore, full build and both formal CI results before merging. Linux ARM64 and macOS ARM64 follow after Linux x64 qualification; Windows ARM64 and macOS x64 require matching published SDKs. POSIX PTY remains #21 (M4); gCanvas TerminalCanvas remains #19 (M2).

### M1e native acceptance

PR #28 merged as `36d7f513788de85da0d4a5e3540bdbabfc98b941`. Exact tested head `a72c40492631f0831e7127f611e4eca815eb8d44`: [Linux #14](https://github.com/qigao/clearTTY/actions/runs/46159710592) completed the full 351-task headless build and 44/44 formal CTests (7.23 s); [Windows #36](https://github.com/qigao/clearTTY/actions/runs/46159710577) completed the full 507-task product build and 36/36 CTests (21.78 s). The former 39/31 planned gate counts above are historical: both gates additionally execute the existing charset, COLRv1, SVG, vector and arcs suites. GNU libiconv 1.19 caller-owned descriptor, selected static/shared zlib and LP64 FreeType conversions are qualified on these two x64 platforms. No tests were removed.

## M1f: native ARM64 headless core

Extend the qualified headless graph, without changing production terminal behavior. Keep Linux x64 and add real native Linux ARM64 (`ubuntu-24.04-arm`, `arm64-linux`) and macOS ARM64 (`macos-15`, `arm64-osx`, explicit ARM64 CMake architecture). Use the already pinned platform-specific SaltsBase 0.1.8 and CMeta 0.1.7 release archives, host Clang and the existing product-owned allocator overlays. Each profile builds all six production libraries and all registered headless executables, then runs the identical 44-suite formal selection. Windows x64 keeps its existing full product build and 36-suite gate unchanged. No cross-compilation, emulation, substitute SDK, installer/consumer test or probing workflow is added.

The existing Native Linux workflow is named Native Portable Core and has an explicit three-profile matrix; each job retains independent architecture-specific cache and SDK/build/CTest evidence. Preserve the established x64 dependency cache key prefix and separate the ARM64 cache prefixes. All four exact-head native jobs must pass before this slice is qualified. The additional ARM64 profiles are not established by the x64 results. Windows ARM64 and macOS x64 are still outside this slice because the locked producer graph does not contain those architecture-matched releases. POSIX PTY, the native macOS/Linux application, and the gCanvas terminal renderer remain separate #21 and #19 work.


### M4a — Native POSIX PTY transport

M4 can proceed independently of the gCanvas SDK release (#19/#21). The first native
Linux/macOS slice builds `ClearTTY::PosixPTY` from production C11 code and a real
controlling-terminal child. Launch requires an exact absolute executable, explicit
argv and envp, and an optional absolute child cwd. There is no shell parsing or
implicit PATH lookup. The child creates a session, attaches its controlling
terminal, duplicates standard streams and executes the image. A close-on-exec
report pipe reports setup/exec failure before publishing ownership.

The master is nonblocking; poll admits readable/writable directions with a single
monotonic timeout budget, partial byte transfers retain the unconsumed caller
span, and resize uses the native window size/SIGWINCH path. Child exit is reaped
once; normal output drain is independent of exit observation. Explicit close
terminates the original owned process group before reaping and releases the
master. This is not Windows Job Object containment: descendants creating other
process groups or sessions are not covered. No independent input half-close.

The current owner is serialized: the host coordinates native launch and
descriptor creation, uses CLOEXEC on unrelated descriptors and does not reap
the owned child independently. Darwin's pipe descriptor setup in particular
must not race a foreign fork/spawn. Full multithreaded launch/cancel/join,
TermIO integration, Session provider, retained parser state, platform GUI
services and native terminal pixels are separate milestones. No platform stub.

The existing formal native CTest graph now includes `cleartty_pty_posix_test`
on Linux x64/ARM64 and macOS ARM64. A real child asserts session leader/foreground
terminal identity, argv/env/cwd, initial size, SIGWINCH and resized dimensions,
exact 8192-byte binary input/output, EOF, exit status, close/reap, failed exec/cwd,
and selected allocator failure. Windows ConPTY and its existing gate are unchanged.
Native evidence is pending until the exact candidate HEAD passes CI.

### M4b — Interruptible native POSIX owner wait

M4a #32 merged at `d116efe0f21bcdc711c9de3cd102b68051563cfb`. Exact tested HEAD
`5ed2c39e295e7864eb36b2851e68b5713c5dbbb2` passed [Native Windows #48](https://github.com/qigao/clearTTY/actions/runs/46210792860) (510/510 build, 41/41 CTests)
and [Native Portable Core #26](https://github.com/qigao/clearTTY/actions/runs/46210792893) (360/360 build and 49/49 CTests on each Linux x64/ARM64 and macOS ARM64).

The existing native PTY now owns a separate nonblocking CLOEXEC wake pipe.
Only wake publication is concurrently callable. The serialized I/O owner polls
READ, WRITE and/or WAKE against the same timeout budget. A wake is independent of
child output/exit, consumes a bounded batch of notifications and is not a counted
request queue. Full-pipe notification coalescing preserves pending work without
blocking producers. The caller still owns publication/synchronization of control
requests and the lifecycle fence. Both wake descriptors remain pinned after PTY
close until all producers join and the owner is destroyed. Launch failure and
forked-child paths retire the private descriptors; the existing Darwin descriptor
creation/fork coordination requirement is unchanged.

The existing real native PTY suite now verifies simultaneous child output and
preposted wake, cross-thread owner notification followed by join, a 131072-wake
burst with bounded drain and idle timeout, and wake lifetime through close.
No test exclusions or additional CI probes. Full native acceptance is pending.
Actual input/control queue integration, cancellation request admission, I/O worker
termination and complete TermIO/Session support remain separate tasks.

### M4c — Native POSIX terminal owner pump

M4b #33 merged at `98fef90ca4108c7ac67046df8299cc33499d5f0e`. Tested HEAD `ca547785da5faf31973f06b76fbf7544bc877225` passed [Windows #50](https://github.com/qigao/clearTTY/actions/runs/46217719198) (510/510 build, 41/41 CTests) and [Portable #28](https://github.com/qigao/clearTTY/actions/runs/46217719157) (360/360 build, 49/49 CTests each on Linux x64/ARM64 and macOS ARM64).

The new production `ClearTTY::PosixTermIO` is an explicitly host-driven serialized owner of the existing terminal, VT parser, Screen and native PosixPTY. Two bounded existing Salts SPSC rings carry admitted input and parser replies; the owner preserves partial native writes and arbitrates channels only at the admitted span boundary. The pump bounds each read/write turn and advances the shared monotonic terminal timer. A real EOF releases synchronized output and retains the final screen; the natural child wait is distinct from terminating stop. A first parser/transport execution error fences later pump/snapshot operations, without replay. Resize prepares the existing reflowed screen before issuing native resize. The only concurrent operation is the pinned wake notification; publication of external control data and producer quiescence remain the host responsibility.

The native child regression verifies DSR bytes, explicit SGR color, input bytes, resize/SIGWINCH, alternate/primary bank restoration, synchronized-output release at EOF and exact exit status; separate cases verify queue admission, wake and malformed VT failure. Added to the three native POSIX profiles (50 CTests each); all previous gates retained. Exact-head CI remains required. This slice does not yet implement complete cross-platform Session/TermIO ABI, worker cancellation/join, keyboard/IME/clipboard, external media or gCanvas pixels.

### M4d — Controller admission and owner-only retirement

M4c #34 merged at `86c4791e71812ab9c37751fb89a48a4b8ee6d167` after [Portable #39](https://github.com/qigao/clearTTY/actions/runs/46225116494) (364/364 build and 50/50 CTests on Linux x64/ARM64 and macOS ARM64) and [Windows #61](https://github.com/qigao/clearTTY/actions/runs/46225116562) (510/510 build and 41/41 CTests). The macOS failure in #37 was a native group-signal/leader-exit race, not a VT parser error. The selected Darwin process observation recognizes the committed exit phase before the leader is waitable; native regressions now pass. A green CTest does not itself prove which scheduling interleaving occurred.

PosixTermIO now admits input and stop publication from one serialized controller concurrent with the unique I/O owner. A short Salts Core plain mutex serializes producer admission with the stop/EOF/first-error fence; the existing SPSC rings and native nonblocking wake remain the transport. The owner never holds the admission lock across parser, native data I/O, poll, wait/reap or snapshots. A nonempty admitted input wakes the owner; failed notification retains the first error without replay. A stop request closes input admission before notification. Pump services it at bounded turn boundaries, executes native close/reap on the owner only, then returns CLOSED. Already executing work may finish; a successful request acknowledges publication, not termination. Failed retirement fences reuse and is not retried. Host must join/quiesce all callers before destroy; a separately allocated worker service, resize mailbox/acknowledgements and Session binding are subsequent gates.

The existing formal POSIX TermIO suite adds two real Salts thread cases: controller input observed by the actual PTY child and its retained Screen, and concurrent stop publication followed by rejected late input, owner-only child retirement, unchanged rejected tick, exact signal status and join. Preserve both prior malformed-VT tests and their original first error. No forced scheduler ordering, additional test workflow or replacement parser. Exact-head native acceptance pending.

### M4e — Bounded resize mailbox and exact operation acknowledgement

M4d #35 merged at `69167b5c7ccf5c7ba98a571bf3d6cde3df25eb58` after [Portable #41](https://github.com/qigao/clearTTY/actions/runs/46226494150) (364/364 build and 50/50 CTests on each Linux x64/ARM64 and macOS ARM64) and [Windows #63](https://github.com/qigao/clearTTY/actions/runs/46226494074) (510/510 build and 41/41 CTests). Concurrent controller input/stop publication passed the real native child and owner-thread regressions.

M4e adds one fixed resize mailbox to the existing PosixTermIO admission gate, not another worker or transport. A controller submits validated dimensions and receives a monotonic nonzero token; the owner claims one request per pump, executes the existing Screen reflow and native PTY resize without holding the admission lock, then publishes one exact status. The slot remains occupied until the matching ACK is consumed. Wrong/stale tokens and attempts to replace pending/unconsumed work reject without mutating output. Same-size requests acknowledge without changing geometry. Successful changed geometry is reported by the owner's tick; an already serviced entry request cannot be delayed by an infinite wait. ACK means native operation completion, not child redraw or rendered frame completion.

Stop/EOF/write closure or first execution failure terminalizes untaken resize requests. A claimed operation completes before owner stop, and its result is not overwritten. Precommit allocation/reflow failure returns an error ACK and retains the old screen; a native failure after screen commit retains existing first-error fencing. Request publication wake failure retires the untaken slot with no token and fences admission. The existing direct owner resize shares the same implementation and rejects while a controller slot is occupied. Host still owns join, controller serialization and snapshot access, and must not mix direct resize with live controller transactions.

The existing native TermIO suite adds actual child-observed SIGWINCH/new size and new last-row output following a controller request, same-size/no-op, bounded slot and exact-token ACK checks, stop before claim with unchanged grid, and selected allocator failure before reflow commit. The first parser-error tests also verify that new resize admission returns the original error. All native acceptance pending; claimed-stop interleaving has not been forced independently. Managed worker, complete Session provider and gCanvas terminal pixels remain subsequent work.

### M4f — Managed POSIX I/O worker

M4e #36 merged at `e8ea4dba18ee96ef1d9283407aed638778c2940f` after [Portable #43](https://github.com/qigao/clearTTY/actions/runs/46227167863) (364/364 build, 50/50 CTests on each Linux x64/ARM64 and macOS ARM64) and [Windows #65](https://github.com/qigao/clearTTY/actions/runs/46227167864) (510/510 build, 41/41 CTests). The existing real child resize and exact ACK, cancellation and allocation failure cases passed.

The new managed service owns one existing PosixTermIO and one Salts Core thread; it lives beside the owner pump so it can reuse its private admission/retirement protocol without exporting raw terminal borrows or another transport. Launch publishes only after thread creation. The serialized controller sends input through existing admission, requests synchronous resize through the existing exact-token slot, and borrows one initialized render snapshot until the sole worker acknowledges completion. A separate short gate and condition protect completion, snapshot publication, and a monotonic coalescing activity sequence. No gate held during pump, parser, snapshot execution, native wait/reap or thread join. Actual native output, geometry changes and Screen generation/timers advance activity; wake-only requests are not damage or frame ACKs.

The service distinguishes worker completion, native child exit, and resource retirement. Natural EOF ends the pump without killing the child. Join transfers ownership; explicit wait_exit then preserves natural status. Stop publishes one owner stop, joins, and retires the underlying owner after transfer if it already completed on EOF/error. A failed stop notification, join or retirement fences reuse and never authorizes releasing still-borrowed resources. First execution error remains separately observable after successful cleanup. Synchronous controller calls are deliberately serialized; indefinite activity wait/join do not support simultaneous stop from another controller. Timed/selectable GUI notifications, the full Session provider and rendering remain later work.

Extend the existing native TermIO suite through the production managed service: real child VT query/reply and SGR, live snapshots, activity wait, same-size and changed-size synchronous resize, alternate bank, natural EOF and exact child exit; managed stop/join and retained Screen; malformed-VT first error separate from successful retirement; selected allocation rejection before publication. Existing native test graph remains unchanged; no installer/consumer/probe workflow. All new native acceptance pending.

### M4g — Native selectable worker activity and completion

M4f #37 merged at `28f3ac6342f350d718d73939e5a0c39de6e05f09` after [Portable #45](https://github.com/qigao/clearTTY/actions/runs/46228380425) (364/364 build and 50/50 CTests on each Linux x64/ARM64 and macOS ARM64) and [Windows #67](https://github.com/qigao/clearTTY/actions/runs/46228380434) (510/510 build and 41/41 CTests). The production managed worker passed the real child VT/resize/snapshot/EOF/stop and first-error regressions.

Reuse the native PTY descriptor creation/retirement and monotonic poll-budget primitives. Each managed worker owns a private nonblocking CLOEXEC notification pipe with one binary latch protected by its existing publication gate. Actual owner activity advances the existing sequence; completion publishes even with no new output. A consumer atomically removes the byte and copies the latest sequence, completion flag and execution result. Subsequent publication makes the FD readable again. No counted message queue, independent polling thread, or frame acknowledgement. The borrowed read FD is only for native readiness registration, never for external reads, close, duplication or flag changes. Join/stop retain the descriptor; deregistration and verified join precede final destroy. Broken private descriptor invariants terminate rather than silently losing a GUI wake.

The controller may use a nonblocking, finite monotonic, or indefinite wait-and-consume operation. An already consumed terminal notification returns CLOSED; the terminal event itself carries the exact worker execution result. Existing condition-based sequence observation remains nonconsuming. The public controller remains serialized, and the host still coordinates descriptor creation/fork on Darwin. A worker completion notification does not assert child reap, frame completion or native GUI integration.

Extend the actual native TermIO suite with two independently launched managed sessions, simultaneous native poll selection, CLOEXEC/nonblocking descriptors, exact isolated child response, coalesced output/completion, idle timeout, wake-only snapshot without false activity, terminal error and stop notification even without new output, retained FD after join and EBADF after retirement. Include selected allocator refusal after notification construction. All existing tests and native profiles remain selected. Fresh native CI is required. The next boundary is the shared Session provider and GUI event-loop binding; actual gCanvas rendering still requires the published SDK.

### M4h — Real POSIX implementation of the shared RenderSource

M4g #38 merged at `3342e99c46cead74b7d3ab0d51483c3e6505ee81` after [Portable #47](https://github.com/qigao/clearTTY/actions/runs/46229993079) (364/364 build and 50/50 CTests on each Linux x64/ARM64 and macOS ARM64) and [Windows #69](https://github.com/qigao/clearTTY/actions/runs/46229993134) (510/510 build and 41/41 CTests). Both native PTY and managed TermIO suites passed, including the two-terminal selectable notification gate.

The POSIX managed worker now supplies the platform's concrete opaque `gty_termio` identity, allowing the existing `gty_render_source_backend` to use its real pointer without cast, proxy owner or alternate scene implementation. Implement all six required methods: dimensions, resize, cell_metrics, sync, end_synchronized_output, and rebase_colors. Generalize the existing synchronous snapshot handoff to a single typed presentation request, with the existing exact-token resize mailbox unchanged. The worker executes the shared Screen operations outside the publication gate and acknowledges their actual result; after terminal completion the same operations may execute on the transferred owner only after verified join. No borrowed Screen escapes, and the first execution failure remains fenced. All callers must serialize the controller, and only one damage consumer may own a source at a time. The production provider uses the existing CMeta interface; no graphics dependency or fake backend.

Extend the existing POSIX TermIO regression to run an actual shared RenderScene over two independent real PTY children. Verify child-observed resize and last-row output in the first pane, independent indexed/default foreground and OSC overrides in the second, focused background/cursor, metrics, theme rebase, stable unchanged rows, and explicit synchronized-output release with peer-verified DSR and final visible content. The finite mode2026 timeout may also release the hold; this test does not force a particular hold-expiration interleaving. Existing native profiles and formal CTests are preserved.

This is a real render data-source provider, not a complete Session backend or native GPU rendering gate. Existing Session admission requires platform launch options, full selection/links/IME and other controller facets. Do not bind placeholders or reinterpret POSIX argv as a Windows command line. Complete these contracts in subsequent work. gCanvas SDK publication is still pending; actual TerminalCanvas pixels remain a separate gate.

### M4i — Shared native launch and Session state operations

M4h #39 merged at `0fec97d45fdb1f118ce8fb0d81668cf291829e92` after [Portable #49](https://github.com/qigao/clearTTY/actions/runs/46230881846) (364/364 build and 50/50 CTests on each Linux x64/ARM64 and macOS ARM64) and [Windows #71](https://github.com/qigao/clearTTY/actions/runs/46230881857) (510/510 build and 41/41 CTests). Real POSIX dual-source RenderScene integration passed.

The shared Session options now discriminate the Windows command line and POSIX absolute executable with explicit argv/envp. Pure shared validation rejects mixed/unknown representations and malformed POSIX directory views. Each native boundary rejects the other representation. Remove the separate POSIX TermIO options type; both host-driven and managed POSIX owners use the shared options. The existing Screen transcript constructor restores the complete bounded archive, baseline colors, cursor and metrics before child creation. A selected temporary NUL-terminated directory copy preserves the exact bounded view through exec; no command parsing, PATH search or synthesized environment. Enabled unsupported clipboard/keyboard-extension/notification capabilities reject before allocation/child launch, rather than silently downgrade.

Extend the existing synchronous owner request slot (no extra thread or parser) to implement the already declared Session-facing TermIO history/scroll, transcript, title, input modes, OSC7 directory, progress and paste operations. Title callback copies bounded text and generation on the actual parser owner. Transcript count/copy uses the existing Screen exporter and caller-selected allocator. Bracketed paste snapshots the real negotiated mode and commits framing+payload as one bounded ring claim under admission. Controller waits through acknowledgement; first execution error and natural completion/retained Screen semantics are preserved. No raw Screen escapes.

Real POSIX child regression verifies explicit native launch, non-NUL directory view, restored archival row, baseline color/cursor, OSC metadata, mode changes, viewport scroll, bounded transcript, exact framed and unframed paste and retained state after natural exit. Shared Session admission tests reject mixed/unknown representations; native Windows regression rejects valid POSIX representation without entering ConPTY. Existing formal test graph remains unchanged; fresh native CI required. Full Session provider still needs remaining selection, links, IME, native services and lifecycle/exit integration. Actual GUI/gCanvas remains a separate milestone.


### M4j.1 — POSIX text and hyperlink queries

M4i #40 merged at `3fec7b6525911f04d795fa60ef994bf394a4fc13` after [Portable #51](https://github.com/qigao/clearTTY/actions/runs/46231947221) and [Windows #73](https://github.com/qigao/clearTTY/actions/runs/46231947240) both succeeded on exact HEAD `87db7be290638e8efa5327f5719b49a5e0a114d9`.

Implement the existing public TermIO viewport text, dimensions, cursor and hyperlink queries through the POSIX worker's single synchronous owner request. Share generation/URI target revalidation with the Windows provider; the same Screen exporter and snapshot owner supply both. No additional parser, damage consumer, OS clipboard or URI opener. A real child extends the existing Session-state regression with OSC 8 and plain HTTP links, exact copy/capacity results, invalidation on viewport/output change, retained owned snapshots, natural exit and first-error fencing. Fresh native CI pending. Full logical selection (including shared drag/token state, snapshot overlay and clipboard export), search/browse and native Session/service binding remain separate implementation gates.


### M4j.2 — shared selection owner and native POSIX binding

M4j.1 #41 merged at `a6fa62dd3b18e2f135daedfcaa138cd0e29a6bee` after [Portable #53](https://github.com/qigao/clearTTY/actions/runs/46234499738) and [Windows #75](https://github.com/qigao/clearTTY/actions/runs/46234499649) succeeded on `ab51c48f8a3e351cd3f4c4c0253ee9faf046467f`.

Move the existing TermIO selection state and row-token retention, viewport projection, begin/extend/end/clear/copy and snapshot overlay into a single private Term static-library implementation. Windows retains native lock/lifecycle/wake; POSIX uses its existing single worker request and parser owner, invalidates selection on a real grid replacement or changed parser batch, and paints only successful non-held snapshots. No new public API, allocator call per selection, duplicate parser or native clipboard claim. Extend the existing real child tests for exact selected text, capacity, projection after scroll, snapshot colors/restoration, row overwrite expiry, unchanged-row retention through natural exit, same-size resize preservation, real resize and alternate-bank drag cancellation. Existing Windows white-box tests bind the moved state directly. Fresh native CI pending; search/browse/regex and full Session/IME/native services remain separate.


### M4j.4 — shared terminal navigation and native POSIX binding

M4j.2/3 #42 merged at `39aec61fbffbacf38cb02d3a54b3de4d5fca2abe` after [Portable #55](https://github.com/qigao/clearTTY/actions/runs/46236786280) and [Windows #77](https://github.com/qigao/clearTTY/actions/runs/46236786238) passed on `d804ff795c6c12580a8ad99a1a249262663362bf`.

Move the existing native search, OSC133 action, browse and regex capture/current operations to one private Term navigation owner. Windows supplies its terminal lock and native wake; POSIX uses its existing synchronous worker request and first-error fence, retaining normal EOF reads. POSIX now assigns a nonzero Screen namespace at launch, increments it only after actual grid replacement, and rejects exhaustion before allocation. Same-size resize preserves captures; actual replacement expires them before any token comparison. No public API, new parser, duplicated search engine, CI or dependency. Existing native tests remain; real POSIX child output qualifies exact search/regex repeat, browse selection and cursor isolation, semantic output navigation, immutable capture bytes and stale/current row validation after natural exit. Native resize regression qualifies snapshot lifetime. Fresh native CI pending. Full Session binding and platform IME/clipboard/services remain separate.


### M4k.1 — Shared preedit owner and POSIX composition

Based on M4j.4 #43 (`0c07afb7f408d5dd83d93fd6f5584f21043b7f19`). Reuse the existing selected-allocator preedit workspaces, whole-owner cursor layout and snapshot overlay for both native transports. POSIX owns composition before child launch, destroys it after owner retirement, and executes update/cursor queries through the same synchronous owner request. A successful composition update publishes activity without changing the terminal Screen generation or emitting input bytes. Retained-model updates after verified join also publish activity on the existing latch; the finished bit remains true. Browse, history and synchronized-output suppression follow the existing shared snapshot policy. The actual Session-state PTY regression qualifies caret separation, rejected composition preserving the accepted state, non-destructive text export, history suppression, redraw notification, overlay removal and retained-state composition after natural exit. No new public API or CI. Physical IME input translation, platform services, root-child exit polling while the worker is live, and complete Session provider admission remain separate. Fresh native CI pending.


### M4k.2 — Non-consuming root exit observation and managed lifecycle

M4k.1 #44 merged at `58fa94a00672ec6b0c42cfd48c4d2de8281f6698` after [Portable #59](https://github.com/qigao/clearTTY/actions/runs/46238784247) and [Windows #81](https://github.com/qigao/clearTTY/actions/runs/46238784253) passed on `7fce80fee2fbd4ea9f22120e33375edfc4d1ffb7`.

Implement existing `gty_termio_poll_exit` on the actual POSIX managed identity and migrate/delete the separate worker poll-exit API. Poll is a synchronous owner request containing a native WNOWAIT/WNOHANG exit observation; it is independent of parser failure, PTY EOF, worker completion and explicit wait/reap. Never reap merely to discover exit: retain the initial leader PID/group identity for close, and retain the existing exact-child wait and status after explicit reap. Share Linux close's waitable-child check with the same native observation primitive. The existing raw PTY regression proves polling preserves an already-exited, still-owned PID. Real managed child cases qualify active TIMEOUT, clean final output, repeated non-consuming observation, sole reap, and EOF completion while the child remains deliberately alive until a native signal. No busy loop, extra worker, PID reuse guess or new CI. Fresh native CI pending. The ordinary natural-exit case does not force root exit before worker EOF; complete Session facet/provider admission and OS services remain separate.


### M4k.3 — Single native Session provider and canonical managed TermIO API

M4k.2 #45 merged at `8599e9853fef44e103b08f5378f84c5145eec9fd` after [Portable #61](https://github.com/qigao/clearTTY/actions/runs/46240208911) and [Windows #83](https://github.com/qigao/clearTTY/actions/runs/46240208915) passed on `880f2d8b8833d629b4c1f3f0d668556fa03f0372`.

Move the existing CMeta native Session provider table and its required selection/links/IME facets from win32 to `src/platform/session_native.c`, compiled into the selected native transport library. No duplicate provider, casts, compatibility façade or new dependencies. POSIX binds its real managed identity to the existing TermIO launch, enqueue, resize, sync, stop and destroy methods and removes the duplicate worker-specific API/type alias; platform-only activity, join and native wait remain distinct operations. Existing RenderSource uses the same metrics/theme/sync/resize methods. Worker admission charges one actual POSIX worker vs two Windows workers. For the admitted POSIX disabled OSC52 and notification policy the service contracts are empty (no callbacks, notification TIMEOUT); enabled clipboard, notifications and Kitty keyboard capability still reject at native launch before allocating/starting a child. Do not claim enabled service or physical input support. Extend the existing native POSIX TermIO executable with real Session registry/budget admission, required facets, selection, links, composition, denied OSC52/notifications sent by the actual child, exact paste/input, natural exit, transcript, registry expiry, and selected allocation cleanup. No additional CI job or mock child. Fresh native CI pending. M4l enables the platform service queues and physical host integration separately.


### M4l.1 — Single bounded OSC52 clipboard owner

M4k.3 #46 merged at `9466b4e78260d89d0bd9c0a01c3c598b98f2acae` after [Portable #63](https://github.com/qigao/clearTTY/actions/runs/46242196980) and [Windows #85](https://github.com/qigao/clearTTY/actions/runs/46242196943) passed on `83060a4314009cb84250ce0863ad4c1c1843cca4`.

Move the existing selected-allocator OSC52 request ownership and native-port reply encoding into one private Term implementation. Retain 31 pending entries and 64KiB including the active controller borrow. The fixed pointer FIFO is exclusively accessed by the native terminal owner, so remove the Windows clipboard SPSC ring control. Both transports use the same validated parser sink and immutable message. Windows takes/completes under its native lock; POSIX uses the existing worker ACK, and the supplied port runs only on the serialized controller outside the gate. EOF cancels pending native access; completion releases the active record even after parser failure, latches the first live failure and never retries native side effects. Raw host-driven POSIX launch still denies enabled OSC52 because it has no controller service. The managed canonical Session path admits explicit READ/WRITE permissions. No clipboard OS implementation is claimed: the host supplies the existing port. Existing Windows queue/allocator tests migrate directly; real POSIX Session tests verify UTF-8 write/read, controller affinity, exact child-observed reply without bracketed paste framing, denied permissions, no retry and selected cleanup after a native-port failure. Fresh native CI pending. Notification and Kitty/native host services remain separate.


Native Portable Core #65 failed on Linux x64/ARM64 and macOS ARM64 at the new successful OSC52 exchange (49/50 CTests on each target); Windows #87 passed on `89f862f649a3c3438667bad18693cc92205df2fa`. The test child's C literal `\x07CLIP-READY` consumes `C` as a hexadecimal digit and emits `0x7c` instead of BEL followed by `C`. The query remains unterminated, preventing the READY handshake and reply. Split adjacent C literals to preserve the required BEL and marker bytes. No production algorithm, CI timeout, test exclusion or dependency change. Fresh exact-head CI required.


### M4l.2 — Single bounded terminal notification owner

M4l.1 #47 merged at `9fc20c3436953c7b998446889c84135fcf809d71` after [Portable #66](https://github.com/qigao/clearTTY/actions/runs/46244873469) and [Windows #88](https://github.com/qigao/clearTTY/actions/runs/46244873480) passed on `9b3082d7b9b6e6e3e9148f9c37fda79f25eba5b2`.

Move Win32's terminal notice ownership into one private Term typed FIFO. Preserve 31 records and one selected allocation only for an enabled policy; eliminate the third SPSC ring control and 2048-byte padding slots, with the two native byte rings unchanged. Only the native owner accesses the queue. Windows preserves native wake after commit; POSIX installs the existing OSC/semantic parser sink before child launch, uses the existing native read activity and synchronous request/ACK, and drains copied records after normal EOF. No second timer, FD, allocation per notice, notification UI or duplicate decoder. Enabled policies are admitted on managed POSIX, still rejected on the host-driven pump that cannot consume them. Existing Windows queue tests migrate directly and the real POSIX Session child validates OSC9/777, UTF-8 and semicolon payload, command exit metadata and unfocused policy, FIFO, empty results and retained notices through natural exit. Fresh native CI pending. Actual OS notification delivery, keyboard capability and host integration remain separate.


### M4l.3 — Explicit POSIX Kitty keyboard protocol capability

M4l.2 #48 merged at `01d043afe49affcb959754a62fb91699aef4b4af` after [Portable #68](https://github.com/qigao/clearTTY/actions/runs/46246428181) and [Windows #90](https://github.com/qigao/clearTTY/actions/runs/46246428125) passed on `9a510b7b36d1739e41a022a7394072a359ee64a5`.

Managed POSIX launch now honors the same explicit host keyboard capability as Win32, enabling the existing parser only after binding the reply sink and before child exec. Default remains disabled. Host-driven pump rejects this capability because it lacks the managed Session mode snapshot; no silent downgrade. The original Screen keyboard stacks, resize/RIS behavior, Control normalized-event encoder and native reply/input queues are the sole implementations. Extend the existing POSIX Session regression and actual child protocol to verify disabled negotiation (only DA reply), enabled primary/alternate flag queries, exact shared-encoder repeat/release/Unicode packets, raw input despite bracketed paste, native resize ACK, preserved stacks and reset replies. No new API, worker, dependency, CI or OS key mapping. Native CI pending. The physical Linux/macOS host key adapter, IME event translation, OS clipboard/notification services and gCanvas/FlexUI presentation remain separate.


### M4l.4a / M2 preparation — One native RenderSource provider

M4l.3 #49 merged at `ff7d81e8bd22922e2dd12464158fd6bb3a54b2d1` after [Portable #70](https://github.com/qigao/clearTTY/actions/runs/46247335626) and [Windows #92](https://github.com/qigao/clearTTY/actions/runs/46247335864) passed on `bc8f84fbda4af459aed594fa6a9abb7538eb567b`.

The Stun releases list is still empty at this review; #19 remains blocked on the actual gCanvas producer SDK, not a missing portable PTY or Session. Move the identical six RenderSource methods out of the retiring Windows render thread and POSIX TermIO into a single native transport source `src/platform/render_source_native.c`. Publish only `gty_native_render_source_backend` in `render_source_native.h`, remove the POSIX-only factory/header, and migrate both consumers. No private GUI/GL dependency in the provider; every source borrows the actual canonical TermIO and retains its platform-specific controller/owner contracts. No duplicate source table, proxy, compatibility layer or new CI. Existing real two-PTY RenderScene regression uses the same provider; extend the existing native Win32 Session regression to consume real ConPTY cells through RenderScene without graphics, including color rebase and retained text. Fresh native CI pending. This is host-independent source wiring, not gCanvas pixels, a physical keyboard/clipboard/notification adapter, or native GUI completion.


Native Portable Core #72 passed on `1ac4df1798b960c4410a10f1bab460a8dfacf8dc`. Windows #94 failed during complete-graph compilation at `tests/render_thread_test.c:247`: the native render worker fixture still bound the removed private `gty_render_io_vtable`. Migrate it directly to `gty_native_render_source_backend(worker)`; retain its actual native render worker and all existing tests. No production, CI or dependency changes. Fresh exact-head native CI required.


### M4l.4b — Shared explicit font-file discovery

M4l.4a #50 merged at `100e6bb7c029afe05007e80a7e07d9efbfd3e6ef` after [Portable #73](https://github.com/qigao/clearTTY/actions/runs/46249207257) and [Windows #95](https://github.com/qigao/clearTTY/actions/runs/46249207264) passed on `9b40f8da1d36cb87753d02280982e908e56c85b4`.

Move the existing physical face selection (FreeType, collection/name-table/weight/strike selection, legacy BDF/PCF/FNT, selected allocator) into `src/font/asset.c`, with admission and destruction. `src/platform/font_file.c` owns the one public file decode/select pipeline on Windows and POSIX. Windows retains the existing native Unicode file reader and GDI installed-family enumeration; POSIX reads exact UTF-8 regular files through one CLOEXEC descriptor, rejects nonregular inputs before reads, verifies size/EOF/close and retains the selected allocation. Publish actual `ClearTTY::Platform` on Linux/macOS with file services. No guessed system-font fallback or duplicate font selection. A shared production regression uses existing regular/bold Nerd Font assets, exact weight/sized admission, retained allocator extents, real glyph row construction and input/allocation refusal. Include in the existing formal native CTest selections, no new workflow or SDK. Installed font discovery on Linux/macOS, OS host adapters and actual gCanvas rendering remain separate. Fresh native CI pending.


### M4l.4c — Native installed font family discovery

M4l.4b #51 merged at `2d631aa828774f8fd8cd4a135338eba2a030fa8f` after [Portable #75](https://github.com/qigao/clearTTY/actions/runs/46249766145) and [Windows #97](https://github.com/qigao/clearTTY/actions/runs/46249766149) passed on `e93d68d13df1d2326f41cb82b17ab0818783430b`.

Expose the existing family API across supported desktop platforms. Centralize UTF-8/control/UTF16-unit and allocator admission. Retain GDI exact name-table identity; Fontconfig selects a real family and physical index; CoreText selects an upright descriptor of the exact installed family and resolves its file URL/PostScript name. The shared read/decode/FreeType selector verifies actual identity, SFNT/outline shape and physical weight. No default family substitution. CoreText trait distance ranks descriptors only; Linux named-instance FC_INDEX beyond physical bounds rejects. Linux Fontconfig is an explicit native system dependency; existing Linux jobs install libfontconfig-dev and DejaVu Mono. macOS links system frameworks. Extend the existing formal font regression with actual installed regular/bold families, selected allocation ownership and refusal, no new workflow. Fresh native CI pending. GUI input/clipboard/toast adapters and gCanvas pixels remain separate.

## Shared FreeType dependency (Stun #471 / ClearTTY #53)

Select FreeType 2.13.3#0 in both ClearTTY and the gCanvas SDK. The pinned builtin registries of both projects resolve that version to the same upstream port tree `8a2c633dcc14eaabdb31cf4637242f4e3c2f3fa2`. The former local FreeType revision3 recipe and all three private rollback patches are removed; no shared #3 overlay, unpublished cache commit or new cache release is required. Retain the published vcpkg-cache v0.1.9 action and other product-owned overlays. Retain the existing production and fault regressions pending actual #0 native evidence; previous vendor-specific rollback guarantees must not be claimed for this unpatched version. Recipe equality is not sufficient for binary ABI equality: compare compiler, triplet/linkage, feature closure and released SDK provenance before direct linking. No gCanvas consumer migration is claimed yet.

## Native key transaction integration (Stun #471)

Stun merged #503 at `6ef208335dc6d452c58905868842dda09addd6a5`:
[qualified native input transaction contract](https://github.com/qigao/stun/blob/6ef208335dc6d452c58905868842dda09addd6a5/shared/gcanvas/docs/host-and-resource-protocol.md).
Its Cocoa provider emits physical key, zero or more actual associated
TextInput commits, and KeyInputComplete under one Window-local ID.
Do not use timing/last-key heuristics or encode both the key and its associated
text independently. Completion means all associated bytes have arrived;
composition_observed is not proof that an IME consumed a key.

Control owns normalized Kitty wire policy and the selected-allocator packet
batch. The existing Win32 application now delegates enhanced packet ownership
and repeat expansion to the same encoder used for future completed gCanvas
transactions. The native adapter still owns translation, key release state
and the explicitly negotiated legacy route; no parallel Kitty serializer.

Consumer gate: existing application remains Win32/WGL on this baseline.
M2/M3 must link a real gCanvas/FlexUI target and select one qualified dependency
graph. Both ClearTTY and Stun select upstream FreeType 2.13.3#0; actual
triplet, linkage, compiler and feature/ABI provenance still require alignment. Do not consume draft artifacts, enable
Kitty negotiation for unqualified providers, or claim a complete shared
host integration from this encoder refactor. Future terminal owner buffers
associated commits per native ID, completes once, retires pending state on
focus/session retirement or error, then uses existing normalized packet and
TermIO queue contracts. Unassociated IME commits stay separate. Stun #500
still blocks reliable Windows Shift-only mapping; Linux clipboard/IME and
non-Cocoa native input association are also open.

## Shared desktop native dependency closure

ClearTTY #54 merged as `75b44864`; native Windows #105 42/42 and
Portable #83 51/51 on Linux x64/ARM64 and macOS ARM64 passed with
FreeType 2.13.3#0. The actual FreeType ABI hashes still differ from
Stun #503 SDK #85 on all four profiles. The SDK selected libpng 1.6.58
while ClearTTY used a local 1.6.59 port; the host vcpkg CMake helper
versions differ as well. Windows also used distinct dynamic triplets.
Do not downgrade PNG to obtain a matching hash.

Align both manifests to the explicit upstream microsoft/vcpkg Git registry commit
`5ee006c0f6b08462a0b1fe6005939b4ec57100a5` (libpng 1.6.59#0 tree
`49b90a0bb7a74b5d9ff7cf3c494492855c65c375`), retain FreeType
2.13.3#0 and zlib 1.3.2#2. The official PNG recipe has the same source
SHA512 and common build patches as the removed local recipe; the
optional APNG/tools paths are not enabled. Use the published cache's
canonical qigao-x64-windows-llvm-mingw triplet instead of the local
x64-mingw-dynamic-release profile. Other product-owned dependency
overlays and exact overrides are retained. No new cache release.
Native Windows #107, Portable #85 and gCanvas SDK #87 failed because the
v0.1.9 toolchain checkout at `04a9d8e5212d01ee1dd9478eadd9caade4f8b0d4`
contains only the old libpng version database. Embed an explicit Git registry
in each manifest, pin its reference and baseline to the newer registry commit,
and retain the existing toolchain checkout and exact overrides. The existing
manifest-based cache keys include this configuration automatically.
Compare actual FreeType/PNG/zlib/helper package ABI hashes on all four
new exact-head native jobs against Stun #504 before adding a released
SDK consumer. Registry and triplet alignment are not by themselves
proof of binary identity. The shared dependency closure does not
qualify TerminalCanvas or the retired vendor rollback patches.


### First gCanvas desktop host

Use the gCanvas 0.0.9 Window and OpenGL Context on their owner thread.
The C bridge opens canonical native TermIO and binds the shared
RenderScene to its native source provider. The bridge owns one bounded
snapshot and copies input into the existing queue. The renderer in
`src/render/gcanvas` borrows that snapshot during each frame. It submits
backgrounds before graphemes and retains no cell views. Resize prepares
the replacement snapshot before asking RenderScene to resize the PTY.
Shutdown removes window subscriptions before retiring TermIO.
A full replacement of the Win32 application needs the positioned glyph,
media, normalized input and application-shell contracts above.

Direct gCanvas provides a published cross-platform window and renderer
for this stage. The old Win32 application has been removed. The `release-mingw` profile
continues to build standalone tools and core regression targets. The Linux and macOS profiles
share the same host code and use the existing POSIX PTY implementation.
The smoke mode hides the window, suppresses the cursor, checks actual
gCanvas pixel readback for rendered child text, and requires the native
child's exact exit status. Windows is locally verified; Linux CI adds an
Xvfb smoke run, and macOS CI builds the host.


#### Desktop library boundaries

| Responsibility | Owner |
| --- | --- |
| Window, scale, resize and normalized desktop events | gCanvas Window in the desktop host |
| Frame commands and presentation | The gCanvas renderer consumes a ClearTTY RenderScene snapshot on the window thread |
| Cell content, graphemes, row damage and snapshot validation | Shared ClearTTY C core |
| Child launch, I/O, exit, window-size propagation, file services and system integration | Native ClearTTY providers |
| Clipboard and IME | Use the gCanvas Window capabilities when available. ClearTTY owns selection, paste framing and OSC52 permissions. |

Keep the existing WGL library API and its regression fixtures while
the gCanvas renderer is qualified. The desktop executable links the
gCanvas renderer and native transport. Advanced text and terminal image
parity need a bounded atlas and media lifecycle. gCanvas can update
image pixels and draw source rectangles. Context-owned images persist
until context teardown, so the terminal must reuse its storage across
frames. Existing core consumers can continue to use the same C render
and transport interfaces during migration.

#### Inline terminal images

The desktop renderer consumes retained RGBA image entries from RenderScene.
The C bridge crops destination and source rectangles together. Images are
ordered by z-index and image ID and drawn between the default background,
explicit cell backgrounds, and glyphs, or above glyphs and cursor. Image
textures use straight RGBA and gCanvas blending.

The SDK's public image API keeps dimensions fixed after creation. The window
owner packs the visible immutable image versions with edge padding into
the smallest suitable 256, 1024 or 4096 square atlas. It creates at most
one texture per size and uploads again only when the visible image set
changes. An unchanged set reuses the same atlas even as placement and
clipping change. Retaining snapshot image references protects identity
during reuse, including when a child overwrites an existing image ID.
The owner releases those references when their atlas content is replaced
or when the view no longer contains images.

The three RGBA8 sizes total 68.25 MiB of nominal texture storage if all
are used, plus the Context's retained CPU copies and one temporary upload
buffer of at most 64 MiB. If the padded visible set cannot fit in the
largest atlas, the renderer reports a capacity error. This limit concerns
painting a frame and is independent of the terminal image-store admission
limits. Reuse of fixed textures avoids Context recreation while the public
SDK ties image lifetime to its Context. Native PTY fixtures can exercise
direct Kitty input without changing the existing protocol parser.

#### Positioned text and intrinsic color glyphs

The desktop `--shaped` path uses the existing ClearTTY font reader,
HarfBuzz row shaping and glyph geometry. The reader supplies the same
bounded exact-file input on each desktop platform. The window thread owns
one font and uploads one immutable 4096 × 4096 texture with nearest filtering.
The texture uses `CoverageR8` for a monochrome atlas or straight RGBA for a
color atlas. Fixed-color glyphs use their original RGB and terminal opacity.
Monochrome glyphs in either atlas use the terminal foreground. The row's
240-record stack buffer is reused between rows. Capacity errors, layered
glyph paints and backend errors end the operation explicitly.

Direct gCanvas text remains the default. The window thread uploads the atlas
when `--shaped` opens a font. A full atlas copy occupies 16 MiB in R8 or
64 MiB in RGBA. A 64 MiB scratch buffer converts the premultiplied color atlas
at startup and is released after the Context takes its copy. The font is
destroyed with the view, and the Context retires its texture on window teardown.
