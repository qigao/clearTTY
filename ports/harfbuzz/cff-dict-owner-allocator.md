# ClearTTY HarfBuzz CFF dictionary ownership extension

Local revision11.3.3#16 adds cff-dict-owner-allocator.patch after the fifteen
qualified ownership patches. Upstream source/hash and original notices remain.
CFF top-dictionary operation lists, font/private dictionary arrays and their
nested operation lists use the creating Face descriptor. The complete record
arrays are sized before population; nested storage borrows Face, never a moved
record. Original vector checked growth charges exact capacity and replacement
peaks. Retained source-table spans remain valid through the accelerator blob.

The dictionary interpreter checks list growth after each operator. Refusal stops
parsing, records terminal Face failure before cleanup and prevents another format
attempt. Existing lazy publication releases partial and concurrent losing
candidates. Destruction releases nested lists before arrays while Face remains
live. Allocator callbacks support concurrent candidates; mutation/final release
require quiescence. Missing tables preserve their normal font-data semantics.
No alternate heap, retry, successful empty outline, global/TLS hook, lock/thread,
public API or CPU quota key is introduced.

CFF2 blend scalar scratch, CFF1 glyph-name caches and other listed CPU domains
remain separate owners. This patch does not claim whole CFF or whole CPU quota
completion. Standard independent library consumers preserve their allocator
mode. Rebuild local extension consumers together; rollback port/pin and consumers
together. No binary compatibility promise across local revisions. This sixteenth
note ships with the original copyright in Runtime packages.
