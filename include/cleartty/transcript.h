#ifndef CLEARTTY_TRANSCRIPT_H
#define CLEARTTY_TRANSCRIPT_H
#include <cleartty/terminal.h>
#include <core/vstr.h>

enum { CLEARTTY_TRANSCRIPT_MAX_BYTES = 64 * 1024 * 1024 };
/* Plain UTF-8 archival lines, LF-terminated; empty is valid. No other C0/C1
 * controls, NUL or VT replay. Original scalars use Screen's Salts Unicode
 * grapheme/width semantics. Measures completed reflow rows at cols (1..4096),
 * bounded to the existing history row/byte and grapheme capacities. Output
 * changes only on success; allocation/format/capacity failures propagate.
 * Required allocator owns temporary Screens, all released before return.
 * Example: measure(cleartty_heap_allocator(),text,80,&history_rows). */
cleartty_status cleartty_transcript_measure(stl_allocator allocator, vstr text, uint32_t cols, uint32_t *out_rows);
/* Creates a fresh parser/live grid with the complete text in primary history.
 * Minimum history capacity is explicit; actual=max(minimum,measured rows).
 * No archive clipping or VT input; startup screen clearing cannot erase it.
 * Uses existing 10000-row/64MiB history bounds, plus64MiB encoded text bound.
 * out is an uninitialized owner, paired with terminal_destroy on success.
 * Failure leaves an empty owner. Text borrows through this synchronous call.
 * Opaque colors are copied before archive import; transparent values reject.
 * Required allocator owns scratch Screens and the completed terminal's Screen;
 * its context/code survive terminal_destroy. No allocator substitution.
 * Example: init_transcript(cleartty_heap_allocator(),&terminal,24,80,1000,text,colors). */
cleartty_status cleartty_terminal_init_transcript(stl_allocator allocator, cleartty_terminal *out, uint32_t rows,
    uint32_t cols, uint32_t minimum_history_rows, vstr text, cleartty_terminal_colors colors);
#endif
