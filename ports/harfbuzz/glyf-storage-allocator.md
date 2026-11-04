# ClearTTY HarfBuzz glyf working-storage extension

Local port11.3.3#6 retains the original pinned source/hash, upstream patches and
COPYING/src/ms-use/COPYING. glyf-storage-allocator.patch follows the previous five
local ownership patches; all consumers rebuild together.

Eight glyf scratch point/delta/index vectors bind to their creation Face through
a private borrowed hb_face_allocator_t descriptor. It is declared before the
vectors so it outlives their destructors. Its allocate callback uses the existing
Face storage helper; deallocate releases the copied exact prefix. The Face owner
outlives cached and checked-out scratch. The cycle detector has stack-linked
nodes, not heap storage. No allocation framework, global/TLS hook or lock is added.

hb_vector_t gains one optional descriptor pointer (x64 object layout16->24).
Only empty vectors of trivial elements may bind. Copies keep destination mode;
moves/swaps carry the binding. Existing selected scratch consumers use references/
array views, never detach/move these arrays beyond descriptor lifetime. Reset and
fini preserve binding. Standard independent vectors keep their original mode.
The cost is explicit object space and O(n) copy on selected growth; this is not
a throughput optimization. Growth policy/amortized complexity stay the same.
Old and candidate bytes coexist until successful replacement; grow/shrink refusal
is terminal, not smaller retry, ignored shrink failure or standard substitution.
Encoded error capacity is recovered for exact final release. Arithmetic overflow
requests no backend storage. Views expire at mutation/release.

One query holds a scratch lease. Immutable Font readers may hold independent
candidates concurrently, and losing idle-cache publications release buffers and
outer objects to original owners. Parent callbacks support concurrent admission/
release; Face destruction is quiescent. All scratch vector errors are consumed
before geometry emission, and metric callbacks invalidate the whole failed batch.
Ordinary CAP/OOM remains the original retained error, never unmodified glyph data.

`hb_face_data_successful(face)` reports recorded glyf/gvar decode failure; true
does not eagerly validate all font data. NULL is false; an empty Face has no
recorded decode failure. Invalid requested glyph index does not poison a Face.
Tuple decode results are consumed instead of silently ignored. A failed decode
of valid-glyph data records a separate terminal data state; native dispatch stops
there, and explicit Font admission rejects that failed Face. Allocation state
keeps its own meaning. ClearTTY returns exact parent CAP/OOM first, otherwise
INVALID_DATA for recorded decode error or DEPENDENCY_ERROR for library allocation
failure without a parent cause. No successful partial row or alternate-format
attempt follows recorded failure. Immutable atlas/metric views retain their
original lifetime; other status-bearing queries stop at the error.

First-party API/config/archive signatures are unchanged. Other scalar-cache
users, accelerator/plan-builder/Unicode/process-global data and remaining CPU
owners are still open, so there is no whole CPU quota or new INI key. Original
copyright plus all six local notes ship under share/cleartty/licenses/harfbuzz.
Rollback paired port/pin/callers/notes; no ABI promise across local revisions.
