# ClearTTY instance allocator extension

This local port uses upstream libjpeg-turbo 3.2.0, from the standard vcpkg recipe
and its recorded archive SHA512. It retains the recipe's documentation/options
and processor patches. `instance-allocator.patch` modifies `jpeglib.h`,
`jpegint.h`, `jerror.h`, `jdapimin.c`, `jmemmgr.c` and the three Windows export
lists. No JPEG decoding or pool/virtual-array algorithms are copied or replaced.
The IJG and libjpeg-turbo copyright/licenses remain in their source files and
the installed copyright (including README.ijg). These are local modifications,
not an upstream-supported API.

`jpeg_CreateDecompressWithAllocator(cinfo, version, structsize, allocator)` takes
the usual JPEG_LIB_VERSION and sizeof(struct jpeg_decompress_struct), and a
required `jpeg_instance_allocator` with allocate/deallocate/context fields.
As for the standard constructor, cinfo must be a fresh, inactive object with an
initialized error manager; client_data remains owned by the application. Both
callbacks are required; context may be NULL if the callbacks allow it. Invalid
callbacks invoke error_exit with JERR_BAD_ALLOCATOR before allocating storage.
Version/structure mismatches retain the standard JPEG error semantics.

The callback descriptor is borrowed through construction then copied into the
private manager. Its context/code must survive final jpeg_destroy_decompress.
allocate(context, bytes) returns suitably aligned storage or NULL. Each
deallocate(context, storage, bytes) receives the original requested extent.
Every manager/small/large pool allocation, including the first manager block,
uses these callbacks. Their instance is independent of client_data, other
decoders, threads and nested decoding. Callbacks must not mutate this decoder;
nesting another independently owned decoder is allowed.

An allocation refusal is terminal: the explicit mode invokes the standard
JPEG out-of-memory error and does not shrink pool slop and retry. The caller may
retain its own precise refusal status in its callback context. On any JPEG
error, application error_exit can longjmp to an established recovery point;
then jpeg_destroy_decompress releases all admitted blocks exactly once. No
partial pixels are promised by this constructor. The caller controls their
publication. No backing-store allocator/fallback is introduced: this port uses
the existing no-backing-store implementation.

```c
struct jpeg_instance_allocator memory = {owner, allocate, deallocate};
image.err = jpeg_std_error(&errors);
image.client_data = application;
/* Install error_exit and establish its recovery point before construction. */
jpeg_CreateDecompressWithAllocator(&image, JPEG_LIB_VERSION, sizeof(image), &memory);
/* read header / decode / finish, with max_memory_to_use selected by caller */
jpeg_destroy_decompress(&image);
```

The explicit mode ignores JPEGMEM; application limits remain authoritative.
Existing public JPEG structures and export ordinals are unchanged, with the new
export appended. Standard vendor constructors remain available to other
consumers; ClearTTY's product decoder requires the explicit entry and does not
try a standard constructor when it fails. Rebuild headers, the local library and
ClearTTY together. Restore the standard port and caller together to roll back;
there is no user-data migration.
