# ClearTTY HarfBuzz GDEF mark-set digest ownership extension

Local revision11.3.3#19 adds gdef-owner-allocator.patch after the eighteen
qualified ownership patches. Pinned source/hash and original notices remain.
GDEF's mark-set digest vector uses the creating Face's stable descriptor and
existing checked vector storage. The fixed512-byte glyph-property cache is
already inline in the Face-owned accelerator; no second charge is introduced.
Coverage, bloom digest and native lookup algorithms remain unchanged.

Coverage collection checks each failed push before filling its returned element,
stops immediately and marks terminal Face failure before returning the candidate.
Failed digest queries do not use partial summaries. No mutation of shared dummy
storage, allocation retry, digest disable or successful partial plan. Existing
Font/plan error admission propagates the original first-party OOM/CAP without row
publication. Zero sets and healthy absent/empty coverage keep their semantics.

Outer lazy/CAS owns partial and losing candidates; vector storage releases before
the retained table and Face descriptor expire. Candidates build privately;
immutable readers use existing cache atomics. Original callbacks/context support
concurrent requests and last-reference-thread release. Mutation/final destruction
require quiescence. Standard independent allocator mode is preserved.

No new container/cache, thread/lock, public API or CPU quota key. Other active CPU
owners remain separate. Rebuild local consumers together; rollback pin/port and
consumers together. No ABI promise across local revisions. The nineteenth note
ships with original copyright in Runtime packages.
