# ClearTTY HarfBuzz set storage extension

Local port11.3.3#9 preserves pinned source/hash, upstream patches and original
COPYING/src/ms-use/COPYING. set-owner-allocator.patch follows the previous eight
ownership patches. Rebuild paired consumers; rollback pin/port/callers together.

hb_set_create_with_allocator requires a complete copied descriptor. It admits
the public object and stable descriptor capsule, then pages/page map/temporary
compaction workspace use the original callbacks. NULL construction result on
invalid descriptor/refusal; no empty-set/default-heap recovery or retry. Context
and code outlive every retained reference/copy. Mutation/destruction exclusive;
last release may occur on another thread, and independent sets may allocate
concurrently, so parent callbacks must support that actual topology.

The small capsule has stable storage so existing vector borrows survive successful
move/swap/value relocation. It adds a pointer per bitset and one selected capsule
request. Page/map/workspace payloads use exact original callback extents, including
vector error-capacity cleanup and overlapping old/candidate growth. Workspaces
expire before their set. Final cleanup frees/unbinds empty vectors before capsule
release. All heap public Set objects use the existing exact prefix (standard mode
too); stack/inert objects retain non-owning object semantics. No new container,
Unicode table, global/TLS allocator or general allocation framework. No measured
performance benefit claimed; sparse-set complexity/growth policy is unchanged.

Copy inherits the selected source descriptor with independent storage. Assignment
and algebra retain destination mode. Selected source failures propagate; failed
selected copy source returns NULL without admission. A refused operation is
terminal through clear; allocation_successful must be checked before consuming
set data, whose values after failure are unspecified. Failed resize does not
perform an allocating rollback, and subsequent operations admit no new storage.
No partial selected child or successful empty substitute.

ClearTTY rasterization's normalized/required/lookup-output sets use the retained
Font-data owner. Required construction short-circuits at the first refusal;
original parent OOM/CAP propagates before Font publication. Generic Set user-data
and unrelated internal shaper/accelerator sets remain separate. No new first-party
signature, config/archive format or process CPU quota key. Original copyright
plus all nine local notes ship under share/cleartty/licenses/harfbuzz.
