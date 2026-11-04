# ClearTTY HarfBuzz AAT map and chain ownership

Local port11.3.3#13 retains source/hash, original notices and previous twelve
ownership patches. Rebuild paired consumers; rollback pins/port together. No
public API, INI/archive change or whole process CPU quota setting is introduced.

Persistent/per-execution AAT maps borrow the stable OT plan-map descriptor.
Builder, event and active feature vectors borrow Face only during the call.
Nested chain vectors use a private explicit realloc_move binding: the existing
trivial-only binder is unchanged and arbitrary managed types remain inadmissible.
No vector layout change; AAT map adds one pointer. Inner vectors borrow the plan
descriptor outside their relocated array. Every push/copy/shrink/compile and
event-count calculation consumes failure before another admission/tail access.
Root rollback explicitly finishes AAT arrays before OT map storage, including
raw failed-plan release; retained plan arrays remain releasable after Face dies.

Face owns morx/mort chain slots, lazy candidates and subtable bit sets; bitset
capsules/pages/maps use existing stable binding. Checked arrays/flexible sizes
include all original bytes. Stop dispatch on failure and destroy partial/losing
sets before freeing their candidate. CAS losers previously freed only the outer
object. No successful empty table, null-accelerator set or disabled optimization
after refusal. Borrowed Face reads follow existing inert index bounds.

Shared AAT buffer-glyph scratch objects/capsules use Face prefixes, including
morx/kerx/legacy kern callers. Failed acquisition/collection returns error rather
than using linear scanning as allocation recovery; normal short-buffer strategy
remains size-based. Failed scratch is released, not cached. Exclusive move
assignment releases its prior cached owner. Existing atomic cache leases and
candidate publication remain; final destruction requires quiescence and context/
code outlive retained refs/leases. Parents support actual concurrent admissions/
releases; already admitted work may finish before a concurrent failure publishes.

Original OOM/CAP reaches first-party row consumers without partial publication.
No new container, worker/lock/drain/global allocator or performance claim.
Other AAT state-machine/kerx/positioning internals, Arabic synthesis, sets/VARC/
global/string/platform resources stay separate. This thirteenth local note and
original copyright ship under share/cleartty/licenses/harfbuzz.
