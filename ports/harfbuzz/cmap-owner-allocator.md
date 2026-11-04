# ClearTTY HarfBuzz native cmap cache ownership extension

Local revision11.3.3#18 adds cmap-owner-allocator.patch after the seventeen
qualified ownership patches. Pinned source/hash and original notices remain.
The fixed1024-byte native OT cmap lookup cache uses its creating Face and the
existing exact prefix. Existing mapping, format-selection and atomic cache-entry
algorithms remain. The outer lazy accelerator owns cache/table storage; partial
and concurrent losing candidates release completely through their original owner.

Table errors stop before cache admission. Cache refusal records terminal Face
failure; scalar, strided-batch and variation callbacks fence both before lazy
access and after construction. Missing coverage and valid UVS selection retain
their healthy meanings. Refusal cannot become a successful variation mapping,
cache disable, alternate heap or allocation retry. Standard independent callers
preserve allocator selection and exact cleanup. Immutable queries may run
concurrently; original callbacks/context outlive every retained reference and
support final release on another thread. Mutation/destruction require quiescence.

No new container, cache type, worker/lock, public API or CPU quota setting. Subset
Unicode-collection caches belong to their separate API consumers. Other listed
CPU domains remain incomplete. Rebuild consumers with the local revision;
rollback pin/port and consumers together. No ABI promise across local revisions.
The eighteenth note ships with original copyright in Runtime packages.
