# ClearTTY HarfBuzz buffer storage extension

Buffer extension introduced in revision1; local port11.3.3#2 retains the manifest-selected vcpkg recipe at
b1b19307e2d2ec1eefbdb7ea069de7d4bcd31f01, original source hash and patches.
buffer-allocator.patch is a ClearTTY modification, not an upstream API.
Original COPYING and src/ms-use/COPYING are installed unchanged.

`hb_buffer_create_with_allocator(allocator)` requires allocate/deallocate.
It copies their descriptor and returns NULL on invalid descriptor or refusal;
it never returns an empty buffer as an error carrier. Context and callback code
must survive all references and buffers created with create_similar. Allocate
returns suitably aligned storage or NULL; deallocate gets the original pointer
and exact requested size. One active user per buffer; independent instances may
nest or run concurrently. No global/TLS allocator state is introduced.

Scope is the opaque buffer object and its info/position backing arrays, including
out_info aliases, pointer swaps and reallocation. Aligned private prefixes carry
the copied descriptor and exact extent. Growth charges old and candidate storage
simultaneously; failure retains old storage. Partial two-array growth is still
owned and released exactly. First refusal is terminal until destroy, including
reset/clear; no later allocation callback or alternate allocator is attempted.
Reference counting preserves the owner to final destroy. Standard constructors
keep standard ownership. create_similar(custom) copies its allocator and returns
NULL on refusal; it does not silently choose the standard constructor.

This is NOT a whole-HarfBuzz allocator API. Unicode functions, optional user-data,
font/face/blob objects, shape-plan caches and other shaper temporary containers
are separate domains. This extension does not make those selected or bounded.
Product buffers do not install optional user-data. An empty static vendor buffer
remains the standard API's sentinel, never the explicit constructor's result.

Example: construct with a complete stable descriptor; check non-NULL;
hb_buffer_pre_allocate; check hb_buffer_allocation_successful after add/shape;
destroy every reference before releasing context. ClearTTY records exact parent
CAP/OOM separately from HarfBuzz's boolean failure and does not publish Font or
successful render output after refusal. Clone handles own independent buffers.

Existing public buffer layout stays opaque. All consumers must rebuild against
the local port. Revert pin/patch and project constructor callers together; there
is no runtime compatibility path or configuration/data migration.

Revision2 also provides a separate retained blob domain; see blob-allocator.md.
The buffer allocator does not own that separate domain.
