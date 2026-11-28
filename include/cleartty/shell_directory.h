#ifndef CLEARTTY_SHELL_DIRECTORY_H
#define CLEARTTY_SHELL_DIRECTORY_H
#include <cleartty/status.h>
#include <core/vstr.h>
#include <stdbool.h>
#include <stdint.h>

enum { GTY_SHELL_HOST_MAX_BYTES = 255, GTY_SHELL_PATH_MAX_BYTES = 4096,
       GTY_SHELL_URI_MAX_BYTES = 7+GTY_SHELL_HOST_MAX_BYTES+3*GTY_SHELL_PATH_MAX_BYTES };
/* Owning value, no pointers. UTF-8 decoded absolute URI path, with its original
 * authority; interpreting a path on this machine belongs to the native adapter.
 * All-zero means no report. Lengths exclude the mandatory trailing NUL. */
typedef struct gty_shell_directory {
    uint16_t host_length, path_length;
    char host[GTY_SHELL_HOST_MAX_BYTES+1];
    char path[GTY_SHELL_PATH_MAX_BYTES+1];
} gty_shell_directory;

/* Pure synchronous file URI decoding; no IO/DNS/allocation or retained views.
 * Empty input clears the report; input is bounded by URI_MAX_BYTES. Invalid URI/UTF-8/control/separator escaping
 * => INVALID_DATA; too long => CAPACITY_EXCEEDED; bad pointers/view =>
 * INVALID_ARGUMENT. Output unchanged on failure; input/output must not overlap.
 * Supports file:/absolute and file://authority/absolute, no userinfo/port/query/
 * fragment. Example: parse(vstr_from_cstr("file:///C:/work%20tree"),&directory). */
gty_status gty_shell_directory_parse(vstr uri, gty_shell_directory *out);
/* Validate a complete value without IO/allocation; accepts the empty report.
 * This grants no filesystem access or permission to interpret remote paths. */
bool gty_shell_directory_valid(const gty_shell_directory *directory);
#endif
