# ClearTTY FreeType variation allocation rollback

Local port2.13.3#3 keeps the original pinned source/hash, upstream patches and
LICENSE.TXT/docs/FTL.TXT/docs/GPLv2.TXT. It adds
variation-allocation-rollback.patch after the existing hash and BDF-property
rollback patches. All consumers rebuild together; rollback pin/port together.

TT_Get_MM_Var first allocates/publishes an empty GX_Blend, then allocates its
mmvar storage. If the latter allocation is refused, no blend-owned allocation
has yet succeeded. Free/clear that exact empty shell before propagating the
original failure. The old path left it for face destruction, where tt_done_blend
dereferenced its NULL mmvar. This is construction rollback at the owning failure
edge, not a defensive destructor guard, alternate font, retry or swallowed error.

FreeType uses the supplied FT_Memory callbacks; the parent owner and callback
code outlive the Face/library. Construction/destruction remain exclusive. No
extra resource, thread, lock or public API/config/archive format is introduced.
Formal first-party tests refuse every observed variable-font admission request
with OOM/CAP, verify original status, no published Font and exact final release.

This note ships with the original FreeType copyright under
share/cleartty/licenses/freetype. No general FreeType allocator/lifecycle
completion or total process CPU quota is claimed.
