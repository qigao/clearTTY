# ClearTTY HarfBuzz face metadata extension

Local port11.3.3#3 retains the selected baseline source/hash, original notices and
buffer/blob extensions. face-allocator.patch is a local ClearTTY modification.
COPYING and src/ms-use/COPYING remain installed unchanged.

`hb_face_create_with_allocator(blob,index,allocator)` borrows a required OT blob
and accepts an exact collection index0..65535 without named-instance bits.
It copies a required allocate/deallocate descriptor and owns its sanitized blob
reference until final release. Invalid descriptor/blob/index, unusable data or
refusal returns NULL. It never substitutes an empty face. Input blob ownership
stays with its caller. Font variable coordinates remain a separate API.

`hb_face_create_for_tables_with_allocator(provider,data,destroy,allocator)` creates
a face over a required table provider. Its supplied data-destroy obligation is
consumed once, including failed admission. Provider results keep the upstream
owned-reference/empty-table contract. Provider allocations are their own domain.
Explicit Legacy Font faces use an actual empty provider because BDF/PCF/FNT have
no OT tables; their validated nominal/metrics callbacks supply glyph behavior.
No mutable builder/table map is constructed for that empty data model.

Allocator callbacks/context survive all face references and cached metadata.
They support concurrent calls when immutable faces are shared. Allocate returns
aligned storage or NULL; deallocate receives the original pointer/exact requested
extent. Parent context lifetime must not depend on provider-data destruction.
Mutable setup is exclusive before publication; final destruction is quiescent.

Scope: face objects, file-data closures, outer OT table accelerators and
face-owned shape-plan cache nodes. Aligned private prefixes carry copied release
data through CAS publication losers and final destruction. Per-face atomic
failure prevents further selected metadata admission after refusal; internal
null/error carriers remain required by the existing library APIs. Query
`hb_face_allocation_successful(face)` after operations to observe this metadata
state. It does not replace a provider/blob owner's independent error report.
ClearTTY uses one retained atomic first-error owner for both face and blob domains
and propagates exact CAP/OOM before successful Font query/row publication.

An explicit cache-node refusal destroys the candidate plan and returns an error
carrier, never successful uncached execution. CAS contention can release a losing
candidate and observe another publisher; that is not allocation retry. Candidate
storage remains charged until actually freed. In-flight operations admitted
before another error is published may finish and still retain cleanup ownership.
Refusal is terminal until destruction; no default allocator or reset recovery.

Lazy loaders keep their single-pointer layout/CAS semantics. A private template
defers face-member access until the complete face type is available; no external
helper symbol or new per-loader field. Standard vendor accelerator/cache-node
allocations use the same private prefix with the standard allocator for matching
release. Standard face constructors remain vendor APIs for independent callers;
the product exclusively uses the explicit constructors. No global/TLS hook.

Accelerator internal containers, font/shape-plan objects, Unicode/shaper data,
optional object user-data and other scratch remain separate owners. This is not
a complete process CPU quota or a new INI setting. Example: create/check face;
query or shape/check face allocation state plus provider state; destroy font/plan
references before face, then input blob and context. ClearTTY retains its owner
in shared Font data and never copies live atomics during handle cloning.

All consumers rebuild against this local revision. Rollback reverts patch/pin
and product callers together; no compatibility alias or configuration migration.
