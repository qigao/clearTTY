# ClearTTY HarfBuzz shaping and avar working-storage extension

Local port11.3.3#7 preserves the pinned upstream source/hash/patches and original
COPYING/src/ms-use/COPYING. shaping-storage-allocator.patch follows the previous
six ownership patches. All paired consumers rebuild; rollback pin/port/callers
together. No cross-revision ABI promise or first-party config/archive signature.

The OT shaper's GDEF ItemVariationStore scalar cache uses its creation Font's
original allocator. Existing lazy publication retains one candidate; CAS losers,
coordinate/scale invalidation and final destruction release original exact
prefixes. Scalar slots are atomic for immutable concurrent readers. Font mutation
and final destruction remain exclusive. A zero-region cache is logical/no request;
positive refusal sets terminal allocation state and cannot produce successful
base positioning. Late metadata failure is checked before cache creation.

avar v2 normalizations use the normalizing Face for scalar cache, normalized2.14
input and output vectors. Their borrowed descriptor is local and declared
before them, so cleanup outlives every local buffer. Concurrent immutable Face
normalizations hold independent temporaries; parent callbacks must be thread-safe.
Every acquired cache/vector frees on success or failure. Convert16.16 coordinates
to2.14 before evaluating the store; all output axes see that same original input.
Clamp the final result to its defined[-1,+1] range before converting to integer,
including large valid store deltas. No new layout, thread,
lock, allocation framework, retry or allocator substitution.

The owner cache path uses the original selected descriptor, or the ordinary
standard mode when that owner has no explicit descriptor; this is construction
mode, never recovery after refusal. Both modes record failure. No positive-size
cache allocation failure is replaced with a logical empty cache in this path.

Raw void normalization APIs zero the entire output on recorded failure; query
hb_face_allocation_successful for allocation state. Font coordinate setters retain
committed design/normalized coordinates and named-instance identity on failure,
release uncommitted candidates and admit no further requests after the terminal
error. Design-coordinate normalization uses the completed default-filled array,
including omitted axes/zero-length input, instead of the caller's short array.
Coordinate/scale changes invalidate the retained GDEF cache through existing
Font-data cleanup. Shaping entry/exit reports false on recorded Font/Face error.
Raw buffers may be modified before false; the first-party Font consumes the exact
original CAP/OOM and never publishes a successful partial row. No alternate font
or shaper follows selected failure. Immutable atlas/metrics retain their lifetime.

Original copyright and all seven local modification notes ship under
share/cleartty/licenses/harfbuzz. VARC/subset scalar users and remaining accelerator,
plan-builder, Unicode/shaper/global/string/platform owners remain separate. No
complete process CPU quota or new INI key is claimed.
