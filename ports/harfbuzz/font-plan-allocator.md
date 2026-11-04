# ClearTTY HarfBuzz Font and plan storage extension

Local port11.3.3#4 retains the selected source/hash, original patches, buffer/blob/
face extensions and unchanged COPYING/src/ms-use/COPYING. The additional local
font-plan-allocator.patch extends selected ownership; it is not upstream API.

`hb_font_create_with_allocator(face,allocator)` requires an admitted nonempty Face
and complete allocate/deallocate descriptor. It copies that descriptor, initializes
the native OT callbacks/variation defaults, and returns NULL on invalid admission
or failed construction. Object, native OT callback payload and normalized/design
coordinate arrays use actual checked extents and copied exact prefixes. No empty
successful substitute or standard allocator path is used after selected refusal.
Explicit construction directly requires native OT functions; it never consults
HB_FONT_FUNCS or attempts another backend on refusal. Missing native functions
also fail construction. The redundant product hb_ot_font_set_funcs call is removed:
explicit construction already sets native callbacks. Standard independent vendor
construction and its environment handling are retained.

`hb_font_funcs_create_with_allocator(allocator)` requires/copies the same descriptor
type for the function object and callback user-data/destroy arrays. It returns NULL
on invalid admission/refusal. Incoming callback data-destroy obligations are consumed
once on failed setters. Replacement admits new storage before destroying old data,
so refusal leaves the previously installed callbacks and their data intact. Existing
successfully admitted arrays remain owned until final release.

`hb_font_allocation_successful(font)` and
`hb_font_funcs_allocation_successful(funcs)` expose terminal selected allocation
state. Font state includes its face metadata and installed function-table state;
provider/blob errors still have their own state. Mutable coordinate/callback setup
keeps prior committed content on refusal but does not clear the failure state or
admit later selected storage. A selected sub-font inherits its parent's allocator,
retains the parent and never publishes a partial coordinate copy on refusal.
An existing Font's allocation owner does not change with hb_font_set_face.

Descriptor context and callback code outlive every Font/funcs/child reference,
including the last deallocation after releasing referenced Faces/parent Fonts.
One exclusive setup thread precedes immutable shared reads; concurrent independent
Font/plan construction and final releases require thread-safe parent callbacks.
Final destruction has no active readers. No live atomics are copied when cloning.

Shape-plan objects and copied user-feature keys inherit the creation Face's
descriptor. Borrowed lookup keys do not allocate. Cache candidates and publication
losers release their own exact extents. Failed empty plans are not cached; explicit
cache-node refusal cannot execute a successful uncached plan. Plans intentionally
do not retain Faces (avoids a cache cycle). Destruction uses prefix release data,
not face_unsafe: a retained plan may be destroyed after its Face if descriptor
context/code remain alive. Execution still requires the original live Face/Font
per the vendor contract. Invalid required properties/spans return an error carrier
before allocation. Standard vendor plan storage uses the same prefix with its
standard allocator for unambiguous release, never as a selected failure substitute.

ClearTTY shares the original retained Font-data atomic byte/first-error owner
across blob/face/Font/funcs/plan extents. Exact CAP/OOM propagates before successful
query/row publication. Legacy BDF/PCF/FNT still uses its actual glyph/metric callbacks.
Native OT advance/origin/variation caches, accelerator internals, plan-builder/
shaper/Unicode/scratch and process-global immutable OT function tables remain
separate domains. This is not whole-process CPU admission or an INI quota key.

All extension consumers rebuild together. Rollback reverts patch/pin/callers and
notes together. Original copyright plus buffer/blob/face/Font-plan modification
notes ship in share/cleartty/licenses/harfbuzz. No global/TLS hooks or new runtime
thread, lock, retry, fallback or reset recovery is introduced.
