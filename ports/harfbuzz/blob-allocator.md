# ClearTTY HarfBuzz retained blob storage extension

Local port11.3.3#2 retains the selected baseline source/hash/original notices and
buffer extension from revision1. blob-allocator.patch is a ClearTTY modification,
not an upstream API. Original COPYING and src/ms-use/COPYING remain unchanged.

`hb_blob_create_with_allocator(data,length,mode,user_data,destroy,allocator)`
requires allocate/deallocate and copies their descriptor. Context and callback
code survive every reference, derived sub-blob and writable copy. Callbacks must
support concurrent children when shared immutable blobs are used concurrently.
Allocate returns aligned storage or NULL; deallocate receives the original pointer
and exact requested size. One writer per mutable blob; immutable reads/child
creation may share a retained source. Never copy live blob objects by value.

READONLY/WRITABLE borrow the input data with its explicit destroy obligation;
DUPLICATE copies data. Empty spans are valid and still return an owned object.
Invalid descriptor, NULL/nonempty data, length>=2GiB, invalid mode or
READONLY_MAY_MAKE_WRITABLE returns NULL before allocating. This explicit profile
does not change native memory permissions. The supplied data destroy obligation
is consumed exactly once even on failure; a successful duplicate releases its
input obligation after copying. Destroy every returned reference with
hb_blob_destroy. Context lifetime must not depend on the input-data callback.

Aligned private prefixes retain actual object/duplicate-buffer extents and
callbacks. Sub-blobs retain their parent and inherit its allocator; a writable
copy uses that descriptor for object and payload without retaining source bytes.
Copy failure leaves original bytes/owner intact. First refusal is terminal for
the failing object, including later subrange/copy/writable attempts; its atomic
failure flag supports concurrent derived creation. In-flight admitted calls may
finish; no alternate allocator or retry. Library subrange APIs retain their
existing empty error carrier so internal users can safely release/check it.
ClearTTY's retained atomic domain latches the precise parent status across the
whole derived graph and never treats that carrier as successful missing coverage.

Scope is blob objects and their duplicate/writable backing storage. Existing
borrowed font bytes are independently owned by Font data. Optional user-data,
face/font/shape-plan/Unicode objects and other shaper scratch are separate owners.
This is not a whole-HarfBuzz allocator API or a complete CPU quota. Standard
vendor constructors retain standard behavior; ClearTTY uses the explicit root.
No global/TLS hook, replacement shaper, compatibility signature or INI migration.

Example: construct with READONLY and a stable descriptor, check non-NULL; create
retained subranges/copies; check the owner's callback status before interpreting
library results; destroy font/face/table objects and root before source bytes and
allocator context. ClearTTY stores this owner in retained Font data and uses
Salts atomics for known-byte admission, rollback on refusal and first-error state.
Cloned handles keep that source owner alive and select their own shaping buffers.

Rollback reverts local revision/patch and project callers together. All consumers
must rebuild; no public preexisting blob layout is exposed or changed.
