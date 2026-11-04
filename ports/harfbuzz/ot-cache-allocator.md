# ClearTTY HarfBuzz native OT cache ownership extension

Local port11.3.3#5 retains the pinned source/hash, upstream patches and original
COPYING/src/ms-use/COPYING. ot-cache-allocator.patch is an additional local change
after the buffer/blob/face/Font-plan extensions, not an upstream allocator API.

Native OT horizontal/vertical advance caches, vertical-origin caches, HVAR/VVAR/
origin scalar caches and the native gvar draw cache use the explicit Font's copied
allocator. Exact prefixes preserve original callback/context/extent through CAS
checkout/return, concurrent creation losers, serial invalidation and final payload
destruction. No per-cache borrowed pointer to an ephemeral Font context is kept.

Scalar caches distinguish zero logical entries (static Null object, no allocation)
from a refused positive-size request (NULL plus terminal selected state). Checked
arithmetic covers actual flexible-array extents and prefix addition. Standard
independent scalar creation keeps its existing sentinel/stack-cache contract;
all heap scalar caches use matching prefix release. Stack/static caches are not
heap-owned. A selected refusal never tries the standard allocator or computes
successful non-variable metrics instead. Boolean origin/draw calls return false;
void advance callbacks use failure output, and allocation state remains false.
Consumers check the existing Font/Face allocation query and provider/blob state.

gvar metrics/drawing also borrow a glyf scratch object. The cached outer scratch
belongs to the creation Face, not to a querying Font: its accelerator retains the
creation-Face pointer and requests scratch from that Face's domain. This prevents
a longer-lived Face from retaining a short-lived Font allocator. Prefix cleanup
uses the original owner even on concurrent publication loss. Scratch point/vector/
decycler internals remain separate allocation domains. Acquisition is checked
before dereference; every owned lease is released on failure. A refused scratch
must not become a successful empty path or an alternate-format attempt.

One exclusive setup/mutation owner precedes immutable concurrent Font queries.
Cache candidates are private until CAS return; at most one idle cache per slot,
and losers are freed exactly once. Parent callbacks support concurrent calls.
Coordinate/scale mutation and final destruction require quiescence. Scaled origin
caches use Font serial; coordinate-dependent caches use coordinate serial. Old
storage remains charged until released, never guessed as a reservation. Refusal
is terminal until destruction, including after a later scale/coordinate request.

ClearTTY retains the original shared Font-data allocator/error owner through the
HB graph and returns exact parent CAP/OOM before publishing a Font row. A missing
variation table retains its actual base-font semantics; it is not allocation-error
recovery. Standard independent APIs remain library consumers outside the explicit
product path. No global/TLS hooks, new lock/thread, retry, CPU quota or INI key.

Other accelerator/plan-builder containers, scratch internals, Unicode/shaper/
process-global data and remaining product/platform storage still prevent whole
CPU admission. Original copyright and all five local notes ship under
share/cleartty/licenses/harfbuzz. Rebuild extension consumers together; rollback
port/pin and metadata behavior together. No ABI promise across local revisions.
