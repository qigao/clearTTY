# ClearTTY HarfBuzz process-language storage extension

Local revision 11.3.3#21 adds language-owner-allocator.patch after the twenty
qualified patches. Pinned source/hash and original notices remain unchanged.
The existing canonical language list/default cache receive an explicit process
allocator scope; there is no second pool or Face/Buffer allocator substitution.

Open/close require quiescence of all language/Font/Face/plan/Buffer borrowers.
Opening over an existing native-heap list or an active scope fails unchanged.
Selected node/string blocks use exact checked prefixes, preserving canonical
aliases, native length semantics and CAS publication/loser cleanup. Callbacks
support concurrent/nested admission and remain valid through close. First selected
failure is atomic/terminal, with original OOM/CAP/provider error and no later
admission. Already admitted concurrent work may finish before observing failure.

Close using the same descriptor ends all language borrows, frees the entire list,
clears the cached default and revokes queries until another explicit open. It
does not restore native heap allocation. Selected scopes register no atexit
callback using the caller's context. Consumers that never select a scope retain
native heap/atexit behavior. Locale/canonicalization/shaping algorithms remain.

This adds a local public scope/status API, not a general global allocator, new
dependency, container, worker, pool lock or CPU quota. Rebuild port/consumers and
roll them back together; no ABI promise between local revisions. The twenty-first
note ships with original copyright. Other native/global/CPU owners remain separate.
