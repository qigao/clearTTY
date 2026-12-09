#ifndef CLEARTTY_DROP_H
#define CLEARTTY_DROP_H
#include <cleartty/status.h>
#include <cleartty/owned_bytes.h>

enum { CLEARTTY_DROP_MAX_FILES = 128, CLEARTTY_DROP_MAX_BYTES = 65536 };
typedef enum cleartty_drop_mode {
    CLEARTTY_DROP_NONE, CLEARTTY_DROP_CMD, CLEARTTY_DROP_POWERSHELL, CLEARTTY_DROP_POSIX, CLEARTTY_DROP_RAW
} cleartty_drop_mode;

/* Empty/none disables drops. Other exact, case-insensitive tokens are cmd,
 * powershell, posix and raw. No shell detection. Error preserves out. */
cleartty_status cleartty_drop_mode_parse(vstr value, cleartty_drop_mode *out);
/* Synchronous borrowed absolute Windows paths. Full UTF8 batch and quoted
 * output are each bounded by MAX_BYTES, count by MAX_FILES. Controls, NUL and
 * double quotes reject; CMD additionally rejects %/! (runtime expansion).
 * No newline, execution, path translation or clipboard access. Successful
 * output uses the explicit allocator; zero owner required, unchanged on failure.
 * Example: format(allocator,POWERSHELL,paths,count,&text); cleartty_owned_bytes_destroy(&text). */
cleartty_status cleartty_drop_format(stl_allocator allocator,cleartty_drop_mode mode,const vstr *paths,size_t count,cleartty_owned_bytes *out);
/* Windows CRT argv quoting shared by CMD drops and direct executable launch.
 * Immutable borrowed UTF8/no-NUL arguments (including empty values), count1..128;
 * entire quoted output <=maximum bytes plus one NUL. Requires zero owner and
 * explicit allocator. Success transfers an independent exact owner, errors
 * preserve output. This performs argv quoting without shell expansion policy.
 * Example: arguments_format(allocator,args,count,limit,&text); destroy(&text). */
cleartty_status cleartty_windows_arguments_format(stl_allocator allocator,const vstr *values,
    size_t count,size_t maximum,cleartty_owned_bytes *out);
#endif
