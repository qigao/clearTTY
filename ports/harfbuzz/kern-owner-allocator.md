# ClearTTY HarfBuzz kern/kerx accelerator ownership

Local port11.3.3#15 retains source/hash/notices and previous fourteen ownership
patches. Rebuild paired consumers; rollback pins/port together. No public API,
configuration/archive change, global allocator or whole CPU quota key.

OT/AAT kern and native kerx share Face-owned subtable record storage. The private
record admits HB relocation: bitset payloads borrow stable external capsules and
the class cache is fixed scalar storage. The known complete record array is sized
before populating any set, so this builder never relocates live records. Each
left/right set binds to the same original Face descriptor; exact original array,
capsule, page/map and compaction extents are admitted, without another container.

Every array/capsule/collection refusal stops before the next admission and marks
terminal Face failure. Pair/class collectors consume left failure before touching
right storage. Kern format3 adds its original glyph range directly to both sets,
preserving union semantics and removing an unbound temporary. Apply requires a
healthy Face and complete record count before indexing; no partial success,
empty replacement table, ignored set or cache disable after refusal.

Partial/losing accelerator destruction releases sets/capsules before their array
while the Face descriptor is live. Existing outer lazy loader/CAS owns candidates;
no new lock/worker/queue. Parents support concurrent admissions/releases, final
destruction is quiescent, and already admitted work can finish before observing a
concurrent error. Context/code outlive every retained reference and callback.

Native state-driver stacks and class filters are fixed local storage; glyph
collections use these bound sets or the already owned morx/scratch domains.
Joining/positioning/lookup and class-cache algorithms remain unchanged. Original
first-party OOM/CAP propagates before row publication, with no heap substitution
or retry. Other format conformance/VARC/global/string/platform CPU owners remain
separate. This fifteenth note ships with unchanged original copyright.
