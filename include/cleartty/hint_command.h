#ifndef CLEARTTY_HINT_COMMAND_H
#define CLEARTTY_HINT_COMMAND_H
#include <cleartty/hints.h>
/* Native configuration admission, no spawn: explicit absolute Windows .exe,
 * valid UTF8/UTF16 length and an existing non-directory file. Uses one aligned
 * selected temporary array; no PATH/file association/alternate executable.
 * Missing/inaccessible=>IO_ERROR, unsupported path=>INVALID_DATA, allocation
 * errors propagate. File replacement/removal after this call is still checked
 * authoritatively by CreateProcess during execution. */
cleartty_status cleartty_hint_command_admit(stl_allocator allocator,vstr executable);
/* Windows native adapter, synchronous plan borrow. Explicit absolute .exe and
 * absolute cwd; arguments are separately quoted using Windows argv rules, never
 * evaluated by a shell. No handle inheritance or captured output. The explicitly
 * launched external application owns its subsequent lifetime; initial process/
 * thread handles close before return, no worker/managed child retained here.
 * Invalid path/text=>INVALID_DATA, UTF16 command bound=>CAPACITY, allocation=>
 * OUT_OF_MEMORY, native launch=>IO_ERROR, handle release=>DEPENDENCY_ERROR.
 * No retry, alternate path, shell or file-handler action. Example:
 * command_launch(allocator,&plan) after picker/config borrows have ended.
 * The explicit allocator owns temporary aligned UTF16 arrays only through
 * return; its errors propagate and it is never substituted. */
cleartty_status cleartty_hint_command_launch(stl_allocator allocator,const cleartty_hint_plan *plan);
#endif
