#ifndef CLEARTTY_DROP_H
#define CLEARTTY_DROP_H
#include <cleartty/status.h>
#include <cleartty/owned_bytes.h>

enum { GTY_DROP_MAX_FILES = 128, GTY_DROP_MAX_BYTES = 65536 };
typedef enum gty_drop_mode {
    GTY_DROP_NONE, GTY_DROP_CMD, GTY_DROP_POWERSHELL, GTY_DROP_POSIX, GTY_DROP_RAW
} gty_drop_mode;

/* Empty/none disables drops. Other exact, case-insensitive tokens are cmd,
 * powershell, posix and raw. No shell detection. Error preserves out. */
gty_status gty_drop_mode_parse(vstr value, gty_drop_mode *out);
/* Synchronous borrowed absolute Windows paths. Full UTF8 batch and quoted
 * output are each bounded by MAX_BYTES, count by MAX_FILES. Controls, NUL and
 * double quotes reject; CMD additionally rejects %/! (runtime expansion).
 * No newline, execution, path translation or clipboard access. Successful
 * output uses the explicit allocator; zero owner required, unchanged on failure.
 * Example: format(allocator,POWERSHELL,paths,count,&text); gty_owned_bytes_destroy(&text). */
gty_status gty_drop_format(stl_allocator allocator,gty_drop_mode mode,const vstr *paths,size_t count,gty_owned_bytes *out);
/* Windows CRT argv quoting shared by CMD drops and direct executable launch.
 * Immutable borrowed UTF8/no-NUL arguments (including empty values), count1..128;
 * entire quoted output <=maximum bytes plus one NUL. Requires zero owner and
 * explicit allocator. Success transfers an independent exact owner, errors
 * preserve output. This performs argv quoting without shell expansion policy.
 * Example: arguments_format(allocator,args,count,limit,&text); destroy(&text). */
gty_status gty_windows_arguments_format(stl_allocator allocator,const vstr *values,
    size_t count,size_t maximum,gty_owned_bytes *out);
#endif
