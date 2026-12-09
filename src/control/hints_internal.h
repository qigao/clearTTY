#ifndef CLEARTTY_HINTS_INTERNAL_H
#define CLEARTTY_HINTS_INTERNAL_H
#include <cleartty/hints.h>
/* Config owner calls this BEFORE replacing each decoded field, including values
 * later overridden by includes. Cross-field presence/group policy compiles once
 * after composition. Semantic admission only, no parser or owned output. */
cleartty_status hint_value_admit(stl_allocator allocator,vstr field,vstr value);
#endif
