#ifndef CLEARTTY_HINTS_H
#define CLEARTTY_HINTS_H
#include <cleartty/regex_snapshot.h>
#include <cleartty/owned_bytes.h>
#include <cmeta/pp.h>
#include <cmeta/interface.h>

enum { CLEARTTY_HINT_MAX_RULES=16, CLEARTTY_HINT_MAX_ID=32, CLEARTTY_HINT_MAX_ARGUMENTS=6,
    CLEARTTY_HINT_MAX_LABEL=8, CLEARTTY_HINT_MAX_EXPANSION=65536 };
/* All decoded fields are literal UTF8 views. Required/cross-field semantics
 * belong to rule_compile; configuration owner alone owns their storage. */
#define CLEARTTY_HINT_CONFIG_SCHEMA(M) Schema(M, \
    (source,32), (pattern,4096), (action,32), (target,1), (alphabet,26), \
    (matches,8), (work,8), (text_bytes,8), (storage_bytes,8), (executable,4096), \
    (arg1,4096), (arg2,4096), (arg3,4096), (arg4,4096), (arg5,4096), (arg6,4096))
#define CLEARTTY_HINT_FIELD(member, maximum) vstr member;
typedef struct cleartty_hint_config { vstr id; Replay(CLEARTTY_HINT_CONFIG_SCHEMA,CLEARTTY_HINT_FIELD) } cleartty_hint_config;
#undef CLEARTTY_HINT_FIELD
typedef enum cleartty_hint_source { CLEARTTY_HINT_REGEX, CLEARTTY_HINT_HYPERLINK } cleartty_hint_source;
typedef enum cleartty_hint_action { CLEARTTY_HINT_COPY, CLEARTTY_HINT_OPEN, CLEARTTY_HINT_COMMAND } cleartty_hint_action;
typedef struct cleartty_hint_rule {
    cleartty_hint_config config;
    cleartty_hint_source source;
    cleartty_hint_action action;
    size_t target, captures, argument_count, pattern_length;
    uint32_t pattern[CLEARTTY_SEARCH_MAX_CODEPOINTS];
    cleartty_regex_snapshot_limits limits;
} cleartty_hint_rule;
/* Stable literal views/lock for synchronous call. Requires source/action/target/
 * alphabet/matches; regex additionally requires pattern/work/text_bytes/
 * storage_bytes. Hyperlink forbids those regex-only fields, has group0 only and
 * max64 results/1024 bytes per URI under existing bounded OSC/plain detection.
 * Command requires absolute executable
 * and contiguous arg1..arg6 templates; other actions forbid command fields.
 * Required allocator supplies synchronous TRE work; callback code/context must
 * survive this call. No default allocator.
 * No IO. Returns original
 * regex errors or INVALID_DATA/CAPACITY for invalid/bounded policy; field names
 * are static borrows on semantic error. Rule publishes only on OK and borrows
 * all configuration strings until its source owner dies. Example:
 * compile(allocator,&config,&rule,&field) before publishing an immutable INI source. */
cleartty_status cleartty_hint_rule_compile(stl_allocator allocator,const cleartty_hint_config *config,cleartty_hint_rule *out,vstr *field);
typedef struct cleartty_hint_label_state { bool possible, complete; size_t index; } cleartty_hint_label_state;
/* Unique lowercase ASCII alphabet2..26, count1..256. Labels use the minimum
 * fixed radix width, <=8 characters + NUL; no label prefixes another. Outputs
 * publish on OK only. Bad pointer/index/count=>INVALID_ARGUMENT, alphabet/prefix
 * syntax=>INVALID_DATA. Empty/incomplete prefix is a successful incomplete state;
 * a valid but unassigned prefix has possible=false. No allocation/mutation. */
cleartty_status cleartty_hint_label(vstr alphabet,size_t count,size_t index,char out[CLEARTTY_HINT_MAX_LABEL+1]);
cleartty_status cleartty_hint_label_resolve(vstr alphabet,size_t count,vstr prefix,cleartty_hint_label_state *out);
typedef struct cleartty_hint_plan {
    cleartty_hint_action action;
    cleartty_owned_bytes target, executable, directory;
    cleartty_owned_bytes arguments[CLEARTTY_HINT_MAX_ARGUMENTS];
    size_t argument_count;
} cleartty_hint_plan;
/* Given one admitted rule and independent captured group views, creates an
 * independent action plan. views and cwd borrow synchronously only. Every
 * referenced capture must participate; no empty-value substitution. open admits
 * strict HTTP(S), command needs nonempty admitted cwd. Expansion <=64KiB across
 * arguments, all scalar/control domains validated; no shell quoting here.
 * out initially zero; failure releases candidate and preserves out, returning
 * INVALID_DATA/CAPACITY/OUT_OF_MEMORY. Plan selected owners survive source/Session
 * destruction and must reset after native callback. Example: plan(allocator,rule,groups,
 * cwd,&p); close_picker(); execute(p); reset(&p). */
cleartty_status cleartty_hint_plan_create(stl_allocator allocator,const cleartty_hint_rule *rule,
    const vstr groups[CLEARTTY_REGEX_MAX_CAPTURES+1],vstr directory,cleartty_hint_plan *out);
void cleartty_hint_plan_reset(cleartty_hint_plan *plan);
/* Explicit synchronous action boundary. Requires an unchanged plan created
 * successfully by plan_create. Port/context and independent plan
 * survive return, including message-pumping native callbacks. No text/plan
 * retention, substitute callback or automatic retry. All methods required. */
#define CLEARTTY_HINT_PORT_METHODS(X,I) \
    X(I,R1,cleartty_status,copy,vstr,text) \
    X(I,R1,cleartty_status,open,vstr,uri) \
    X(I,R1,cleartty_status,command,const cleartty_hint_plan *,plan)
CMETA_INTERFACE(cleartty_hint_port,CLEARTTY_HINT_PORT_METHODS);
cleartty_status cleartty_hint_plan_execute(const cleartty_hint_plan *plan,cleartty_hint_port port);
#endif
