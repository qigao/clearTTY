#ifndef CLEARTTY_CONFIG_SOURCE_H
#define CLEARTTY_CONFIG_SOURCE_H
#include <cleartty/config.h>
#include <cleartty/hints.h>
#include <cleartty/allocation.h>
#include <core/tstr.h>
#include <stdint.h>

enum { CLEARTTY_CONFIG_MAX_SOURCE_BYTES = 1024 * 1024, CLEARTTY_CONFIG_MAX_LINE_BYTES = 16384, CLEARTTY_CONFIG_MAX_FILES = 32,
       CLEARTTY_CONFIG_MAX_INCLUDE_DEPTH = 8, CLEARTTY_CONFIG_MAX_PATH_BYTES = 131072,
       CLEARTTY_CONFIG_MAX_PROFILES = 16, CLEARTTY_PROFILE_MAX_ID_BYTES = 32,
       CLEARTTY_PROFILE_MAX_TITLE_BYTES = 128, CLEARTTY_PROFILE_MAX_TITLE_UNITS = 32 };
/* Catalogue updates apply to future launch snapshots, never running tabs. */
#define CLEARTTY_PROFILE_CONFIG_SCHEMA(M) Schema(M, \
    (TEXT, profile, vstr, command, 0, 1, 4096, NEW_LAUNCH), \
    (TEXT, profile, vstr, directory, 0, 1, 4096, NEW_LAUNCH), \
    (TEXT, profile, vstr, title, 0, 1, CLEARTTY_PROFILE_MAX_TITLE_BYTES, NEW_LAUNCH))
#define CLEARTTY_PROFILE_DECLARE(kind, section, type, member, initial, low, high, update) type member;
typedef struct cleartty_profile_config {
    vstr id;
    Replay(CLEARTTY_PROFILE_CONFIG_SCHEMA, CLEARTTY_PROFILE_DECLARE)
    const char *directory_origin; /* Winning assignment's canonical source path. */
} cleartty_profile_config;
#undef CLEARTTY_PROFILE_DECLARE
typedef struct cleartty_config_source cleartty_config_source;
/* Reader transfers an owned immutable file on success; on error out stays empty.
 * path is canonical absolute UTF-8. IDs identify the opened physical file,
 * including aliases/hard links. text is one immutable <=max_bytes snapshot.
 * Each view owns exactly length+1 selected bytes, including trailing NUL.
 * parent is empty for the root; otherwise it is the including file's path.
 * No reader context or its descriptor address is retained after load; the file's
 * copied allocator context/code must survive source destruction. Inspection and
 * replay records borrow views, not ownership. Move owners by clearing the source. */
typedef struct cleartty_config_file {
    vstr path, text;
    uint64_t device, object, object_high; /* Volume + complete128-bit file ID. */
    stl_allocator allocator;
} cleartty_config_file;
/* Copy path/text and IDs from synchronous borrowed input into explicit selected
 * storage. Each view gets exactly length+1 bytes and NUL beyond length. Bounds
 * are MAX_PATH/SOURCE_BYTES; UTF8/path semantics remain loader admission. out
 * must be zero/empty. Failure preserves it and OOM/CAPACITY. Allocator context/
 * code outlive destroy. Example: copy(a,&borrowed,&owned), then transfer to load. */
cleartty_status cleartty_config_file_copy(stl_allocator allocator,const cleartty_config_file *input,cleartty_config_file *out);
/* Exclusive cleanup of an owned or zero record after all borrows; resets it. */
void cleartty_config_file_destroy(cleartty_config_file *file);
typedef cleartty_status (*cleartty_config_reader)(void *context, vstr parent, vstr name,
    size_t max_bytes, cleartty_config_file *out);
/* Owned immutable error location. Initialize to {0}; diagnostic_destroy retires
 * exact length+1 path/token blocks and zeroes the record. Allocator context/code
 * outlive destroy, independently of the source/file/reader domains. Inspection
 * borrows only; never destroy shallow borrowed copies. Move then clear source. */
typedef struct cleartty_config_diagnostic {
    cleartty_status status;
    cleartty_config_error_kind kind;
    size_t line;
    vstr path, token;
    stl_allocator allocator;
} cleartty_config_diagnostic;
/* Copy borrowed views/metadata into an empty output; allocate exact len+1 even
 * for empty values. path<=MAX_PATH_BYTES, token<=MAX_SOURCE_BYTES. Original bytes
 * are preserved, including malformed input. Success returns OK (input.status
 * stays diagnostic metadata); failure preserves out and original OOM/CAPACITY.
 * Example: copy(a,&borrowed,&owned); consume owned then diagnostic_destroy. */
cleartty_status cleartty_config_diagnostic_copy(stl_allocator allocator,
    const cleartty_config_diagnostic *input,cleartty_config_diagnostic *out);

/* INI syntax is supplied by the selected iniparser frontend. Sections/keys
 * (including profile IDs) normalize to lowercase; selectors are case-insensitive.
 * Values are literal UTF-8, unquoted or single/double-quoted. Inside quotes only
 * matching-quote/backslash escapes are accepted. # and ; start unquoted comments;
 * quote RGB values, e.g. background="#101010". No JSON/Unicode escapes.
 * One initial UTF-8 BOM and CRLF are accepted. Physical lines<=16384 bytes.
 * include=path is valid in any section. At most16 [profile.ID] sections require
 * command/directory/title; IDs are1..32 ASCII letters/digits/_/-.
 * Profile command/directory are1..4096 bytes, title1..128 bytes/32 UTF-16 units.
 * Includes execute in order, with file-local sections. Final assignments win.
 * Optional [app] theme selects one exact theme path relative to its defining
 * file. A theme uses this same syntax/schema for COLOR fields only (colors and
 * palette); its includes obey the same restriction. No named-theme/path search,
 * theme chaining, profiles or other settings within a theme. Main/include
 * assignments override theme fields regardless of selection location. All
 * inputs validate, including overridden theme values. Main file reads precede
 * theme reads in the immutable source inventory; applying the main layer again
 * uses those snapshots without IO, allocation of new file texts or budget charge.
 * Alternatively theme_light AND theme_dark select two exact themes, mutually
 * exclusive with theme. Both validate/read in light-then-dark order within the
 * same limits. An empty quoted path clears an earlier theme assignment.
 * Returned config colors/palette describe main overrides over
 * defaults; consumers MUST resolve a variant via source_theme before rendering.
 * Both complete variants apply the same main overrides. Clone/replay reconstruct
 * both without an OS query; no selected OS preference is persisted.
 * Required font/profile validation runs after composition. No optional include,
 * path search, environment substitution or recovery after reader/parser errors.
 * Bounds include root and theme inputs:32 reads,8 active files,1MiB aggregate source bytes;
 * a reader may transiently supply one additional <=1MiB file before rejection.
 * out_source must point to NULL; diagnostic must be empty. Success publishes
 * config+source together. Config views borrow source until source_destroy.
 * Required allocator owns the source header, decoded strings and parse scratch;
 * its copied context/code outlive source destruction. Reader file storage uses
 * the reader's explicitly selected allocator. Required diagnostic_allocator owns
 * independent error path/token storage and its context/code outlive diagnostic
 * destruction. If reporting allocation fails, the diagnostic contains only that
 * failure status and empty location; load returns the failure without retry.
 * Failure preserves both outputs and publishes an owned diagnostic. Example:
 * include="fonts.ini" followed by [renderer] settings in the root file. */
cleartty_status cleartty_config_load(stl_allocator allocator,stl_allocator diagnostic_allocator,
    vstr path, int generation, cleartty_config_reader reader,
    void *context, cleartty_config *out, cleartty_config_source **out_source,
    cleartty_config_diagnostic *diagnostic);
/* Reparse one committed immutable source snapshot without file IO. source must
 * survive this synchronous call; no shared storage is retained. The clone owns
 * independent include texts/decoded values/origins and survives source_destroy.
 * generation is nonnegative, out_source initially NULL. Success publishes both
 * outputs; failure preserves them and returns the original parse/resource error.
 * Required allocator owns destination files/header/decoded strings and scratch,
 * and outlives child_source. Diagnostics remain independent. No source allocator
 * is borrowed. Example: clone(a,source,config.generation,&child,&child_source). */
cleartty_status cleartty_config_source_clone(stl_allocator allocator,const cleartty_config_source *source, int generation,
    cleartty_config *out, cleartty_config_source **out_source);
/* Immutable ordered file-read snapshot, including repeated reads. at() borrows
 * the complete path/text/identity record through source_destroy; never mutate
 * or free it. Invalid index/arguments preserve out. NULL source has count0.
 * Together with replay(), this preserves include order, physical cycle checks,
 * independently owned decoded values and defining paths without filesystem IO. */
size_t cleartty_config_source_file_count(const cleartty_config_source *source);
cleartty_status cleartty_config_source_file_at(const cleartty_config_source *source, size_t index,
    const cleartty_config_file **out);
/* Copy the complete composed system-theme alternative (dark=false selects light).
 * No IO/allocation or retained views. Source must be a successfully loaded pair;
 * fixed-theme sources return INVALID_STATE. NULL arguments -> INVALID_ARGUMENT.
 * Failure preserves both outputs. Example: source_theme(source,dark,
 * &candidate.colors,&candidate.palette) before resource creation/publication. */
cleartty_status cleartty_config_source_theme(const cleartty_config_source *source, bool dark,
    cleartty_colors_config *colors, cleartty_palette_config *palette);
/* Replay the ordered read results, rather than resolving includes against the
 * current filesystem. File0 is root; every recursive read consumes one record.
 * Borrows1..32 records synchronously. Existing source byte/path/depth/UTF8,
 * schema, cycle and required-setting checks all apply. Extra/missing records
 * are INVALID_DATA. No parser callback or external IO is invoked.
 * generation>=0, out_source initially NULL. Success publishes config and an
 * independent source; any failure preserves both outputs. Example: replay
 * saved source_file_at records after verifying the enclosing workspace CRC, with
 * an explicit destination allocator as the first argument. */
cleartty_status cleartty_config_source_replay(stl_allocator allocator,const cleartty_config_file *files, size_t count,
    int generation, cleartty_config *out, cleartty_config_source **out_source);
void cleartty_config_source_destroy(cleartty_config_source *source);
void cleartty_config_diagnostic_destroy(cleartty_config_diagnostic *diagnostic);
/* Borrowed defining path for the winning font.file assignment; NULL for family.
 * Use this origin when resolving relative font paths, not the root file. */
const char *cleartty_config_font_origin(const cleartty_config_source *source);
/* Source of the optional file placed before the installed fallback families. */
const char *cleartty_config_font_fallback_origin(const cleartty_config_source *source);
/* Winning source of bold_file/italic_file/bold_italic_file, style1/2/3.
 * Borrow through source_destroy; NULL for absent/invalid style or source. */
const char *cleartty_config_font_style_origin(const cleartty_config_source *source, unsigned style);
/* Borrowed defining file for the winning app.keybinds assignment. Resolve
 * relative paths there. NULL means absent value/source, never another file. */
const char *cleartty_config_keybinds_origin(const cleartty_config_source *source);
/* Borrowed immutable launch profiles from [profile.ID] sections in owning loads.
 * command/directory/title are required; duplicate sections merge in include order.
 * All profiles validate before publication. These views/origins expire at source
 * destruction; callers retaining a launch across reload must copy its strings.
 * at(): invalid index/arguments leave out unchanged. No catalogue for NULL source.
 * Example: count(source), then at(source,0,&view), copy view before source_destroy. */
size_t cleartty_config_profile_count(const cleartty_config_source *source);
cleartty_status cleartty_config_profile_at(const cleartty_config_source *source, size_t index,
    const cleartty_profile_config **out);
/* Immutable named [hint.ID] rules, <=16 IDs1..32 ASCII letters/digits/_/-.
 * File-local sections and ordered include merging follow profile semantics.
 * All rule policy/regex/templates validate before source publication. Values,
 * compiled scalar pattern and metadata borrow source until destroy. Retained
 * native actions copy a plan before ending UI/config borrows. NULL count0;
 * invalid index/argument preserves out. Clone/replay own independent rules.
 * Example: hint_at(source,0,&rule); capture(session,rule->pattern,...). */
size_t cleartty_config_hint_count(const cleartty_config_source *source);
cleartty_status cleartty_config_hint_at(const cleartty_config_source *source,size_t index,const cleartty_hint_rule **out);
#endif
