#ifndef CLEARTTY_CLIPBOARD_H
#define CLEARTTY_CLIPBOARD_H
#include <cleartty/osc52.h>
#include <cmeta/interface.h>

#define CLEARTTY_CLIPBOARD_METHODS(X,I) \
    X(I,R3,cleartty_status,read,stl_allocator,allocator,size_t,maximum,cleartty_owned_bytes *,out) \
    X(I,R1,cleartty_status,write,vstr,text)
CMETA_INTERFACE(cleartty_clipboard_port,CLEARTTY_CLIPBOARD_METHODS);
/* Synchronous GUI-thread port, never retained by service. read requires zero out,
 * returns UTF-8/NUL-free bytes of <=maximum bytes in the requested allocator
 * (empty clipboard owns one NUL). Caller destroys partial output through its
 * actual descriptor, including on errors; successful foreign owners are rejected.
 * write borrows UTF-8/NUL-free text only through return; empty clears. Neither
 * method may pump/reenter Session lifecycle, retain its views, or retry native
 * errors. Native side effects can precede a failure (e.g. clipboard close). */
#endif
