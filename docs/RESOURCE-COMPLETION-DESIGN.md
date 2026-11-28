# ClearTTY resource completion and native acceptance

Date: 2026-11-28. Status: implementation proposal. The allocator interfaces,
CPU quota activation and expanded acceptance scopes below are planned work.

> Roadmap update (2026-11-28): [Stun/gCanvas migration](STUN-GCANVAS-ROADMAP.md)
> and [#16](https://github.com/qigao/clearTTY/issues/16) supersede the implementation
> order in this document. Preserve the ownership, resource and failure semantics.
> #4–#6 are conditional/deferred until the shared font and current SDK decisions;
> #7–#15 remain open with revised scope. The original plan and evidence follow.

## Decision and scope

Complete the approved configuration, font coverage, stability and resource work
using the existing Control, Render and Win32 owners. The next implementation
sequence is selected SVG storage, allocator-bound associative storage for SVG
and PCF, complete GUI allocation coverage, and enforcement in the existing
process CPU ledger. Controlled font and native UI acceptance runs alongside
that work. Broad SVG extensions and graphics/driver investigation keep their
existing later priority.

This follows [the execution order](TODO.md#ghostty--alacritty-gap-tracker-2026-11-02)
and [the approved architecture](TODO.md#architecture-redesign-user-approved-order-no-compatibility-layers).
Control/Render extraction, dynamic identities, count/thread leases, explicit
font chains, VT/navigation, and GPU logical accounting already exist. Their
remaining work is qualified below, rather than scheduled as new subsystems.

## Verified baseline

The source baseline is merge commit
[`17ec30fa25f6c5d930d562469f846183c2c82dca`](https://github.com/qigao/clearTTY/commit/17ec30fa25f6c5d930d562469f846183c2c82dca).
[Native run 46097251135](https://github.com/qigao/clearTTY/actions/runs/46097251135)
tested PR head `dcd9427b710c85c53e3b8cd8368945f73984080a`; the merge has the same
file tree. Complete pinned-SDK and ClearTTY builds passed on Windows LLVM-MinGW.
All 27 selected CTests passed: 1,221 TinyTest cases and 301,176 assertions, with
no failed, skipped, filtered or TODO cases inside those suites. Source/SDK/patch
identities, JUnit and complete TinyTest output were reconciled in the
[evidence artifact](https://github.com/qigao/clearTTY/actions/runs/46097251135/artifacts/15244605407).

| Capability | Current status | Design consequence |
| --- | --- | --- |
| Control/Render/platform ownership | Implemented | Preserve current typed owners and ports |
| Window/Session/tab identities and count/thread limits | Implemented | Preserve reservation, transfer and retirement semantics |
| Selected CPU allocation accounting | Implemented for many actual paths | Complete remaining coverage; current total is not a configured limit |
| CPU byte quota setting | Reserved design name; unsupported | Activate only after coverage and startup admission are complete |
| GPU logical buffer/texture quota | Implemented | Preserve logical-byte scope and replacement peaks |
| Core VT/text/ConPTY regression gate | Current native baseline passed | Retain and extend through formal product tests |
| Installed fonts, visible UI, physical IME and GPU/driver acceptance | Outside the current 27-suite baseline; retain feature-specific historical results | Require current scope-specific environment and external-result evidence |

Historical MSVC, desktop and package results in IMPLEMENTATION/HANDOFF remain
historical observations. The native baseline above does not qualify every
registered CTest or physical device. Packaging/installer/consumer tests and
MSVC CI are outside this plan.

## Ownership and execution boundaries

```mermaid
flowchart TD
    P["Process: registries and resource owners"] --> W["Window and Workspace control"]
    W --> S["Session and TermIO"]
    S --> T["Screen and VT state"]
    W -->|"request and ACK"| R["Render Scene and Pipeline"]
    T -->|"locked copy into owned snapshot"| R
    P -->|"selected allocation lifetime"| F["Font and image owners"]
    F -->|"retained assets"| R
    R --> G["Native graphics backend"]
```

| Owner | Authoritative facts | Lifetime boundary |
| --- | --- | --- |
| Process | Registries, count/thread budgets, selected CPU total, language subset, GPU budget, first process failure | Outlives every admitted window, worker and retained allocation |
| Window | HWND/services, committed config/source and resources, UI state, renderer control | Fences work before ordered native teardown |
| Session | Unique native IO ownership, stable identity, original provider, launch facts and leases | Moves/detaches with its identity and existing charges |
| TermIO/Screen | PTY and IO workers, bounded input, terminal lock, parser, banks/history/graphemes and first IO error | Worker joins precede storage retirement |
| RenderState/Scene/Pipeline | Independent snapshots, composite handles, caches, backend entry/exit and frame work | Successful replacement ACK releases replaced dependencies; active dependencies survive until their own replacement or verified join |
| Workspace owners | Captured topology/config/launch/text and save/restore scheduling | Strict format4 snapshots; restore creates new child processes |

The source contracts are [Session](../include/cleartty/session.h),
[TermIO](../include/cleartty/termio.h), [RenderState](../include/cleartty/render_state.h),
[Scene](../include/cleartty/render_scene.h), [Pipeline](../include/cleartty/render_pipeline.h),
[render requests](../include/cleartty/render_request.h) and
[workspace restore](../include/cleartty/workspace_restore.h).

Session lifecycle remains reserved -> constructing/unlookable -> live ->
closing/unlookable -> native joins -> identity/charge release. Normal child
exit alone does not destroy retained terminal history or release the Session.

There is one Screen damage consumer. Search, copying and diagnostics must not
consume renderer damage. Render text/grapheme storage is owned independently;
numeric handles from different stores cannot be interchanged without import.
Input translation also has one owner: the native adapter correlates key,
repeat/release and committed text with the current Session context.

## Preserve commit and failure semantics

| Operation | Before publication | After publication or native execution |
| --- | --- | --- |
| Session create | Reserve counts/threads and prepare storage before child creation | Close any transferred partial backend exactly once before releasing leases |
| Screen resize | Charge old+candidate; preparation refusal preserves current geometry | Publish under terminal lock, unlock, then notify ConPTY; a native/wake failure latches and retires the owner |
| Renderer/config change | Prepare and admit candidate owners while existing owners remain valid | A taken request may have mutated resources; ACK failure requires quiescence/join, not presumed rollback |
| Workspace restore | Validate graph/config/limits and reserve complete count demand before native preparation | Original component owner retires all adopted partial resources |
| Workspace save | Capture/encode/prepare through the existing writer | Publish the saved path only for confirmed durable success; uncertain commit remains an error |

Same-size TermIO resize stays a true no-op after error admission. It does not
allocate, notify ConPTY, wake damage, advance namespace, expire selection or
release synchronized output. For a real resize, ConPTY has no exact byte-stream
frame boundary: already buffered old-geometry output can arrive after local
publication. The terminal lock must remain released during the native resize.

Render request ACK and visible presentation are different observations.
`out_after_frame` is the pre-apply frame count; presentation requires the existing
frame barrier to observe a newer completed frame. A successful request alone
cannot qualify desktop pixels. See [render_request.h](../include/cleartty/render_request.h).

Shutdown retains the original first error and orders: fence admission, finish UI
borrows, join renderer, close Sessions and join IO, retire graphics/font owners,
destroy surfaces, retire registries, then close process-wide storage/dependencies.
A failed join never authorizes freeing borrowed storage.

## Complete selected CPU storage

### Current ledger and accounting unit

The native Process already owns an atomic requested-byte total plus retained
bootstrap and concurrent language subsets. Allocation charges before invoking
the selected upstream allocator; failure releases that reservation. The current
`gty_app_cpu_charge` checks uint64 overflow, not a configured maximum. These
facts are in [app.c](../src/apprt/win32/app.c).

Keep one authoritative total. Reuse the copied `stl_allocator` descriptor and
exact original deallocation extent. Shared backing storage is charged once to
its original allocation owner; references prolong the charge without duplicating
it. Runtime, retained and language classifications explain the total and must
not introduce a second competing admission counter.

The already reserved setting, `limits.cpu_storage_bytes_max`, means charged
owned CPU storage, including pending replacements. It does not mean RSS, child
process memory, driver/OS-private storage, or physical VRAM. Project-owned native
buffers and reachable vendor allocations require real hooks or an explicit
checked reservation contract; an invented estimated size is not sufficient.
The full unit definition remains in [IMPLEMENTATION.md](IMPLEMENTATION.md).

### Bounded coverage inventory

For each actual GUI producer, record original owner/allocator, requested extent
including alignment/terminator overhead, temporary and retained lifetimes,
old+candidate overlap, error propagation, and final release point. Audit reachable
calls, including optional admitted font formats. Independent CLI logging and SDK
APIs with no GUI caller remain separate consumer domains.

The next confirmed gaps are:

| Storage | Existing path | Planned change |
| --- | --- | --- |
| SVG IDs, paint/clip/marker/reference names | `svg_private.h`, `svg_parse.c`, `svg.c` retain ordinary `tstr` | Own immutable bytes through the parent selected allocator; use borrowed `vstr` only while that owner lives |
| SVG normalized image payload and decoded Base64 | `svg_image.c` uses `tstr` and `tn_base64_decode_ex`/`free` | Reuse selected byte storage and the existing Common `gty_base64_decode` owner |
| SVG ID associative storage | `svg.c` calls ordinary `map_init_bytes` | Select the proposed allocator-bound Map owner below |
| PCF property associative storage | `pcf.c` calls ordinary `map_init_bytes`; private admission lacks allocator input | Forward the Font allocator and select the same Map owner |
| Remaining reachable native/vendor calls | Coverage is not yet closed | Establish real allocation hooks, exact ownership, or the already defined OS-private exclusion |

SVG work/temp/XML bounds remain separate from global allocation accounting.
Retain percent decoding, wrapped Base64 whitespace, padding-bit validation and
the existing decoder errors. The selected Common Base64 result keeps allocation
capacity distinct from decoded payload length; destroy its storage owner rather
than freeing the borrowed decoded prefix. See
[base64.h](../src/common/base64.h), [owned_bytes.h](../include/cleartty/owned_bytes.h)
and [svg_image.c](../src/font/svg_image.c).

Preserve immediate, case-sensitive duplicate-ID rejection and forward references
resolved after successful XML parsing. Index keys borrow stable owned ID bytes;
clear the index before releasing those bytes. PCF property names/string values
borrow the constructor input and must not escape it.

### Associative storage decision

The pinned SDK at `6cf093dc053db98bb21b1788eb2fc1ada4df195e` has
[allocator-bound Vec](https://github.com/qigao/cmeta/blob/6cf093dc053db98bb21b1788eb2fc1ada4df195e/cstl/include/cstl/vec_alloc.h),
but [Map](https://github.com/qigao/cmeta/blob/6cf093dc053db98bb21b1788eb2fc1ada4df195e/cstl/include/cstl/map.h)
has no selected-allocator constructor. Its tree, nodes and aligned key/value
payloads use ordinary heap storage. Merely changing the ClearTTY call argument
is not an available solution.

Prefer a narrow allocator-bound opaque Map extension, modeled on `vec_alloc`,
in the pinned SDK plus a tracked source patch. This is a proposed interface,
not an existing SDK API. It must copy the allocator and account for owner/tree,
nodes, key/value payloads, alignment overhead and replacement staging. Existing
value replacement allocates the new value before freeing the old value; preserve
that transactional behavior and charge the overlap.

Keep comparator, ordering, duplicate/entry-limit behavior and raw-byte semantics.
Any immutable view permits lookup only; ordinary Map mutation/destruction cannot
be used through that borrow. Container accounting does not automatically account
for allocations performed inside arbitrary managed-element traits. The SVG/PCF
consumers use byte records and explicitly borrowed string views.

The evaluated alternative is a private immutable ID/property index using the
existing allocator-bound Vec. It avoids SDK changes, but changes two consumers'
lookup/insertion algorithms and needs immediate duplicate detection, stable key
owners and relocation-safe access. Ordered insertion has bounded quadratic
movement. The shared Map extension preserves the current associative semantics
and avoids two application-specific implementations. It is the selected design;
there is no runtime choice between these representations.

Map extension acceptance includes ordinary Map/Set regressions if shared tree
code changes, and formal selected-owner tests for constructor/node/key/value
failures, replacement overlap, alignment, clear/reuse and exact destruction.
Build the complete configured SDK graph and run its affected formal tests through
CTest. Then validate actual SVG and PCF construction using the resulting SDK.

### Enforce the existing total only after coverage closes

For admitted limit L, live requested bytes U and request B, require
`U <= L` and `B <= L - U`. Atomically reserve B before upstream allocation;
reverse only a failed allocation's reservation. Release B once through the
original owner after its final use. Distinguish capacity refusal from allocator
OOM. Content-dependent CPU/GPU storage is admitted at actual allocation points;
count/worker demand that is known in advance is reserved before child creation.
Do not invent a prediction of every future glyph, driver or child allocation.
This refines the earlier complete-plan wording in IMPLEMENTATION: count demand
is planned up front, while content-dependent bytes use actual allocation
admission and the owning operation's commit/failure protocol.

Old resources, candidates, temporary conversion storage and retained snapshots
can overlap. Admit that actual peak. Releasing old storage first to fit a new
candidate would change failure semantics and is not permitted.

Bootstrap needs an explicit boundary. Accounting opens before a configuration
quota is known. During that preparatory phase, existing input/format bounds apply.
At the first process configuration admission, check all still-live bootstrap and
language charges against the selected limit before registries/fonts/workers/
children proceed. Preserve the current total: do not reset it or charge those
owners twice. Pre-admission temporary peaks remain separately reported; an
unknown configuration limit cannot be claimed to have enforced them.

Once admitted, the limit stays attached to the original memory owner through
retained diagnostics and language cleanup until successful memory close.
Ending runtime admission (`cpu_active`) does not disable byte admission for
allocations whose owners remain live. An already-latched operation failure
remains authoritative if subsequent error reporting cannot allocate; reporting
failure does not authorize another allocator or suspension of the limit.

After coverage and admission tests pass, expose the already planned positive
uint64 startup-only key in the single schema. Require agreement for restored
process-wide configurations. Reject live limit changes before side effects.
Update schema, replay/archive admission, examples and documentation together;
reject missing/incompatible saved configuration without an automatic migration.
No numeric default is selected by this design.

Final closure requires all runtime joins, retained owners and language storage
to retire before the existing memory owner closes at zero. Normal shell exit,
request cancellation or a close request alone does not authorize a byte release.

## Configuration and font qualification

Retain one immutable configuration source and candidate publication through the
existing reload owner. Validate startup-only fields before side effects.
Temporary renderer candidate contexts may retire at their documented successful
ACK boundary. Adopted font/backend resources remain owned through presentation
and their later replacement or shutdown; active backend borrows do not end at
the ACK that selected them. Config/watcher/keybinding owners follow their own
commit or cleanup boundaries, and config/source publication still waits for the
successful transaction. Existing Sessions retain their copied launch facts;
reloaded profiles affect later launches. Workspace format4 captures topology,
launch settings and terminal text, not live process/IME/parser/graphics handles.

Separate deterministic font-data tests from installed-font integration:

| Scope | Inputs and oracle |
| --- | --- |
| Font-data and resource tests | Explicit licensed fixtures/bytes, fixed hashes and face indices; exact styles/axes/coverage, selected-allocation failures and retained lifetime |
| Installed-font integration | Versioned Windows image with explicit SimSun, YaHei UI/TTC, Consolas, Bahnschrift and Segoe UI Emoji (`seguiemj.ttf`) requirements for the cases that use them; verify real discovery and aliases |
| Renderer output for font/config changes | Existing authored framebuffer tests for changed styles, coverage, theme and synchronized output |

Give the shared test font fixture explicit asset inputs. Reuse existing authored
or licensed assets when they represent the required capability. An asset that
lacks color glyphs, variable axes or a TTC face cannot substitute for such a
test. Preserve installed-font tests as integration tests rather than changing
production discovery to make generic runners pass.

Whole-grapheme font selection remains explicit and ordered. Missing coverage
preserves original text/grid/background/cursor/selection with no glyph ink;
invalid configured faces and resource failures keep their own errors. No
automatic font substitution or synthesized style is introduced.

## Native acceptance scopes

Append capability labels to existing CTest registrations; retain their current
labels and formal executables. Proposed scopes are core/resources, ConPTY,
font-data, installed-fonts, visible-desktop, GPU-framebuffer and physical-input.
Matching test presets share the complete LLVM-MinGW configure/build graph.
Packaging remains disabled for this CI graph. Test selection does not reduce
the build graph.

Before broadening the current 27-suite selector, reconcile the configured CTest
inventory with the intended scope. This is selection metadata, not a synthetic
product test. Every enabled scope runs actual tests through CTest, fails for an
empty selection, and preserves test/child exit status and complete reports.
A missing required environment leaves that acceptance incomplete; it does not
become a passing skip or a retry that hides the original failure.

| Scope | Execution environment | Completion evidence |
| --- | --- | --- |
| Core, ownership and ConPTY | Current Windows hosted LLVM-MinGW job | Existing core baseline plus affected formal allocation/control tests |
| Deterministic font data | Explicit fixture assets | Exact selection/coverage, fault-point and retained-owner results |
| Installed fonts | Provisioned image with selected font capabilities | OS/image/font identities and actual discovery/selection results |
| Visible UI and compositor | Exclusive interactive Windows desktop | Real focus/layout/caret/clipboard/pixels and normal process exit |
| Physical keyboard/IME | Specified keyboard layout, IME and display setup | Actual input sequence, child-observed bytes, composition/candidate placement and cancellation |
| Deferred GPU/driver | Selected adapters/drivers and existing diagnostic fixture | Framebuffer, presented pixels, lifecycle and process-exit results kept distinct |

Use the existing application fixtures for reload, tabs/panes/detach, preedit,
selection, keyboard and workspace. Exercise composition across focus, Session,
language, DPI/geometry and close transitions. Check exact child-observed bytes,
no duplicate committed text, no stale Session routing, and candidate/caret
placement. Posted `WM_IME_*` messages and injected translation are useful native
protocol tests; they do not establish physical IME/AltGr/dead-key acceptance.

Desktop agents need an interactive session; a locked or disconnected session can
invalidate visible-UI testing, as described in
[Microsoft's UI-testing guidance](https://learn.microsoft.com/en-us/azure/devops/pipelines/test/ui-testing-considerations?view=azure-devops).
Use dedicated acceptance execution for reviewed revisions. Keep arbitrary public
PR code off persistent desktop machines, following
[GitHub's self-hosted runner guidance](https://docs.github.com/en/actions/reference/security/secure-use#hardening-for-self-hosted-runners).
Record the tested revision and relevant environment alongside the actual results.

Framebuffer readback, desktop composition and process teardown have different
oracles. Existing golden tests read renderer pixels; transparency tests observe
DWM-composited desktop pixels. Preserve the authored tolerances. Existing WGL
diagnostics observe failures after main, so completed test output alone cannot
qualify normal final process exit. Broad raw-SVG/WGL/TDR investigation remains
after the configuration/font/resource milestones.

## Stability and measurement

Extend existing VT oracle and product tests with explicit boundary-size and
state-transition workloads: feed, snapshot, resize/reflow, bank switch, source
retirement and retained snapshot use. The current coverage harness limits inputs
to 4096 bytes and small geometry/history; whole-feed versus chunked-feed agreement
does not qualify maximum protocol payloads, large grids or lifecycle interleaving.
See [the existing oracle](../tests/fuzz/vt_fuzz_oracle.c).

Assert valid committed text, whole-grapheme preservation, stable version/identity
checks, one damage consumer, first-error retention and complete final release.
Use barriers/handshakes for causality; timeout remains a failure rather than a
reason to lengthen every test or retry it into success.

Measure allocation counts/peak bytes, resize completion, input-to-child delivery,
and frame preparation/presentation separately. Record workload, history/geometry,
font set, OS and device alongside distributions. Establish baselines before
choosing numeric performance limits; this proposal makes no speedup claim.

## Delivery sequence and exit criteria

| Phase | Concrete delivery | Required evidence |
| --- | --- | --- |
| P0 Baseline and coverage | This design; current native evidence; reachable owner inventory; test capability map | Source-linked implemented/planned distinctions, no reopening completed owners |
| P1 SVG bytes and decoding | Selected immutable name owners; selected normalization and existing Base64 payload owner | Every newly reachable OOM/capacity point; exact peak/one-byte-below; no partial publication; retained raster after source retirement |
| P2 Associative ownership | Narrow pinned-SDK Map extension; SVG and PCF selected consumers | Container regression and allocator contracts, duplicate/forward-reference/PCF semantics, complete SDK/product builds and affected CTests |
| P3 CPU admission | Closed reachable coverage; bootstrap adoption; existing total enforces explicit limit; schema/replay/examples updated together | Exact limit, overflow, old+candidate/shared retention, partial restore, detach, shutdown and final zero |
| P4 Configuration/font/native stability | Deterministic font inputs, installed-font scope, broader formal resource tests and controlled UI execution | Correct selected faces/coverage, reload publication, native input/pixels and process exit on exact revisions |
| P5 Deferred qualification | Physical IME/layout/mixed-DPI, broader conformance and measured performance; then driver/device investigation | Separate reproducible external-result evidence; earlier passing scopes do not close later ones |

P1 can start without changing the SDK or exposing a configuration key. P2 can be
developed in parallel behind its producer tests. P3 requires P1/P2 and the actual
GUI/native/vendor coverage inventory to be complete. Font fixture/classification
work in P4 can proceed alongside P1/P2. Relevant focused rendering accompanies
font changes; broad driver investigation keeps its deferred order.

Extend existing `font_svg_allocation_test`, PCF/font-source tests and
`allocation_fixture`, then existing process/config/workspace and render-owner
suites. Check exact extents, original allocator lifetime, old+candidate peaks,
every observed allocation refusal, no subsequent admission after terminal
failure, and zero usage after the correct teardown boundary. Do not add
source-marker tests, compiler probes, target-restricted CI builds, installer or
consumer tests. Native CI remains LLVM-MinGW; external tool/package downloads
use the established curl route.

Each phase is a reviewable implementation change with its actual HEAD and CI
evidence. Designs and tests use the current APIs; proposed SDK/config interfaces
become available only in the phase that implements and verifies their owners.
Revert an unsuccessful phase together with its schema/examples/test changes;
do not leave a selectable but unenforced quota or automatic alternate allocator.
User configuration and workspace files are not rewritten by this plan.
