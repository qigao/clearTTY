#include "screen_internal.h"
#include <cleartty/regex_matches.h>
#include <wchar.h>
#include <tre/tre.h>
#include <limits.h>
#include "../common/allocation_internal.h"
#include <stdlib.h>

/* TRE's signed offsets count UTF-16 units, not cells. Even a full retained
 * screen of maximum-size clusters fits; no text-sized storage is needed. */
_Static_assert((uint64_t)(CLEARTTY_HISTORY_MAX_ROWS + CLEARTTY_MAX_SCREEN_ROWS) *
    CLEARTTY_MAX_SCREEN_COLS * CLEARTTY_GRAPHEME_MAX_SCALARS * 2u < INT_MAX, "TRE offset budget");

typedef struct regex_memory {
    stl_allocator allocator;
    size_t bytes;
    cleartty_status status;
} regex_memory;
static void *regex_allocate(void *context,size_t bytes) {
    regex_memory *memory=context;
    if (memory->status!=CLEARTTY_OK) return NULL;
    if (bytes>SIZE_MAX-memory->bytes) { memory->status=CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    void *storage=NULL;
    stl_status status=memory->allocator.allocate(memory->allocator.context,bytes,&storage);
    if (status!=STL_OK) { memory->status=status_from_allocation(status); return NULL; }
    if (storage==NULL) { memory->status=CLEARTTY_INVALID_DATA; return NULL; }
    memory->bytes+=bytes; return storage;
}
static void regex_deallocate(void *context,void *storage,size_t bytes) {
    regex_memory *memory=context;
    if (bytes>memory->bytes) abort();
    memory->allocator.deallocate(memory->allocator.context,storage,bytes);
    memory->bytes-=bytes;
}
static void regex_release(regex_t *compiled,regex_memory *memory) {
    tre_regfree(compiled);
    if (memory->bytes!=0u) abort();
}

typedef struct regex_work { size_t used, limit; } regex_work;
static cleartty_status regex_charge(regex_work *work) {
    /* Existing find is bounded by Screen geometry. Capture enumeration supplies
     * its separate explicit work budget; neither path grows a text buffer. */
    if (work == NULL) return CLEARTTY_OK;
    if (work->used == work->limit) return CLEARTTY_CAPACITY_EXCEEDED;
    ++work->used; return CLEARTTY_OK;
}

typedef struct regex_cursor {
    const cleartty_screen *screen;
    uint32_t row, last_row, col;
    uint32_t owner_row, owner_col, owner_end;
    wchar_t units[CLEARTTY_GRAPHEME_MAX_SCALARS * 2];
    size_t next, count, offset;
    cleartty_status status;
    regex_work *work;
} regex_cursor;

static size_t regex_units(uint32_t scalar, wchar_t *units) {
    if (scalar <= 0xffffu) { units[0] = (wchar_t)scalar; return 1u; }
    scalar -= 0x10000u;
    units[0] = (wchar_t)(0xd800u + (scalar >> 10u));
    units[1] = (wchar_t)(0xdc00u + (scalar & 0x3ffu));
    return 2u;
}

/* The source cannot return an application status through TRE's EOF boolean.
 * Retain it explicitly and check it before interpreting any engine result. */
static int regex_next(tre_char_t *value, unsigned int *advance, void *context) {
    regex_cursor *cursor = context;
    *value = 0; *advance = 1u;
    if (cursor->status != CLEARTTY_OK) return 1;
    cursor->status = regex_charge(cursor->work);
    if (cursor->status != CLEARTTY_OK) return 1;
    while (cursor->next == cursor->count) {
        const cleartty_cell *cells;
        cleartty_row_state state;
        cleartty_grapheme_view text;
        cursor->status = regex_charge(cursor->work);
        if (cursor->status != CLEARTTY_OK) return 1;
        cursor->status = screen_text_row(cursor->screen, cursor->row, &cells, &state);
        if (cursor->status != CLEARTTY_OK) return 1;
        uint32_t end = state.wrap_at != 0u ? state.wrap_at : state.used;
        if (cursor->col >= end) {
            if (cursor->row == cursor->last_row) return 1;
            ++cursor->row; cursor->col = 0u; continue;
        }
        const cleartty_cell *cell = &cells[cursor->col];
        if (cleartty_cell_is_continuation(cell) || (cell->width != 1u && cell->width != 2u) ||
            cell->width > end - cursor->col ||
            (cell->width == 2u && !cleartty_cell_is_continuation(&cells[cursor->col + 1u]))) {
            cursor->status = CLEARTTY_INVALID_DATA; return 1;
        }
        cursor->status = cleartty_grapheme_decode(cursor->screen->graphemes, &cell->codepoint, &text);
        if (cursor->status != CLEARTTY_OK) return 1;
        cursor->owner_row = cursor->row; cursor->owner_col = cursor->col;
        cursor->owner_end = cursor->col + cell->width - 1u;
        cursor->col += cell->width; cursor->next = 0u; cursor->count = 0u;
        for (size_t index = 0u; index < text.length; ++index) {
            uint32_t scalar = text.scalars[index];
            if (scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu)) {
                cursor->status = CLEARTTY_INVALID_DATA; return 1;
            }
            cursor->count += regex_units(scalar == 0u ? ' ' : scalar,
                cursor->units + cursor->count);
        }
    }
    if (cursor->offset == INT_MAX) { cursor->status = CLEARTTY_CAPACITY_EXCEEDED; return 1; }
    *value = cursor->units[cursor->next++]; ++cursor->offset;
    return 0;
}

static cleartty_status regex_result(const regex_memory *memory,int result) {
    if (memory->status!=CLEARTTY_OK) return memory->status;
    if (result == REG_ESPACE) return CLEARTTY_OUT_OF_MEMORY;
    return CLEARTTY_DEPENDENCY_ERROR;
}

/* Resource admission only; TRE remains the syntax/semantics authority. Charging
 * all intervals multiplicatively bounds nested expansion without another AST.
 * Independent repeats deliberately receive the same conservative charge. */
static cleartty_status regex_budget(const uint32_t *pattern, size_t length, size_t charge) {
    bool bracket = false, first = false;
    for (size_t i = 0u; i < length; ++i) {
        uint32_t c = pattern[i];
        if (bracket) {
            if (first && c == '^' && pattern[i - 1u] == '[') continue;
            if (first && c == ']') { first = false; continue; }
            first = false;
            /* TRE treats backslash literally inside brackets. Its named-class
             * reader consumes the first following ':' plus one character,
             * rather than searching for ':]'; match that boundary for admission. */
            if (c == '[' && i + 1u < length && pattern[i + 1u] == ':') {
                i += 2u;
                while (i < length && pattern[i] != ':') ++i;
                if (i < length) ++i;
            } else if (c == '[' && i + 1u < length &&
                (pattern[i + 1u] == '.' || pattern[i + 1u] == '=')) {
                return CLEARTTY_INVALID_DATA; /* TRE rejects collating/equivalence forms. */
            } else if (c == ']') bracket = false;
            continue;
        }
        if (c == '\\') { ++i; continue; }
        if (c == '[') { bracket = true; first = true; continue; }
        if (c != '{' || i + 1u == length || pattern[i + 1u] < '0' || pattern[i + 1u] > '9') continue;
        size_t at = i + 1u;
        unsigned minimum = 0u, factor;
        while (at < length && pattern[at] >= '0' && pattern[at] <= '9') {
            minimum = minimum * 10u + (unsigned)(pattern[at++] - '0');
            if (minimum > RE_DUP_MAX) return CLEARTTY_INVALID_DATA;
        }
        factor = minimum;
        if (at < length && pattern[at] == ',') {
            ++at; factor = 0u;
            bool bounded = at < length && pattern[at] >= '0' && pattern[at] <= '9';
            while (at < length && pattern[at] >= '0' && pattern[at] <= '9') {
                factor = factor * 10u + (unsigned)(pattern[at++] - '0');
                if (factor > RE_DUP_MAX) return CLEARTTY_INVALID_DATA;
            }
            if (!bounded) factor = minimum + 1u;
        }
        if (at == length || pattern[at] != '}') continue;
        if (factor == 0u) factor = 1u;
        if (charge > CLEARTTY_SEARCH_MAX_REGEX_EXPANSION / factor) return CLEARTTY_CAPACITY_EXCEEDED;
        charge *= factor; i = at;
    }
    return CLEARTTY_OK;
}

static cleartty_status regex_compile(regex_memory *memory,regex_t *compiled, const uint32_t *pattern, size_t length) {
    wchar_t units[CLEARTTY_SEARCH_MAX_CODEPOINTS*2]; size_t count = 0u;
    if (!allocator_valid(memory->allocator) || pattern == NULL || length == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (length > CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
    bool escaped = false;
    for (size_t index = 0u; index < length; ++index) {
        uint32_t scalar = pattern[index];
        if (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu) || scalar > 0x10ffffu ||
            (scalar >= 0xd800u && scalar <= 0xdfffu)) return CLEARTTY_INVALID_DATA;
        /* Suffix enumeration cannot preserve TRE's contextual word extensions. */
        if (escaped && (scalar == 'b' || scalar == 'B' || scalar == '<' || scalar == '>')) return CLEARTTY_INVALID_DATA;
        escaped = !escaped && scalar == '\\';
        count += regex_units(scalar,units+count);
    }
    cleartty_status status = regex_budget(pattern,length,count);
    if (status != CLEARTTY_OK) return status;
    const tre_allocator_t allocator={memory,regex_allocate,regex_deallocate};
    int result = tre_regwncomp_with_allocator(compiled,units,count,REG_EXTENDED,&allocator);
    if (result != REG_OK) {
        if (memory->bytes!=0u) abort();
        return memory->status!=CLEARTTY_OK?memory->status:result==REG_ESPACE?CLEARTTY_OUT_OF_MEMORY:CLEARTTY_INVALID_DATA;
    }
    if (tre_have_backrefs(compiled) || tre_have_approx(compiled)) {
        regex_release(compiled,memory); return CLEARTTY_INVALID_DATA;
    }
    return CLEARTTY_OK;
}

cleartty_status cleartty_regex_pattern_validate(stl_allocator allocator,const uint32_t *pattern, size_t length, size_t *out_captures) {
    if (out_captures == NULL) return CLEARTTY_INVALID_ARGUMENT;
    regex_t compiled={0};
    regex_memory memory={0};
    memory.allocator=allocator;
    cleartty_status status = regex_compile(&memory,&compiled,pattern,length);
    if (status != CLEARTTY_OK) return status;
    size_t count = compiled.re_nsub;
    regex_release(&compiled,&memory);
    if (count > CLEARTTY_REGEX_MAX_CAPTURES) return CLEARTTY_CAPACITY_EXCEEDED;
    *out_captures = count; return CLEARTTY_OK;
}

static cleartty_status regex_line(const regex_memory *memory,const regex_t *pattern, regex_cursor cursor,
    cleartty_search_origin origin, bool backwards, cleartty_search_match *preferred,
    cleartty_search_match *wrapped) {
    for (;;) {
        regex_cursor source_cursor = cursor;
        tre_str_source source = {regex_next, NULL, NULL, &source_cursor};
        regmatch_t range;
        int result = tre_reguexec(pattern, &source, 1u, &range,
            cursor.offset == 0u ? 0 : REG_NOTBOL);
        if (source_cursor.status != CLEARTTY_OK) return source_cursor.status;
        if (result == REG_NOMATCH) return CLEARTTY_OK;
        if (result != REG_OK) return regex_result(memory,result);
        if (range.rm_so < 0 || range.rm_eo < range.rm_so ||
            (size_t)range.rm_eo > (size_t)INT_MAX - cursor.offset) return CLEARTTY_DEPENDENCY_ERROR;
        size_t first = cursor.offset + (size_t)range.rm_so;
        size_t end = cursor.offset + (size_t)range.rm_eo;
        cleartty_search_match candidate = {0};
        /* Replay only this consumed prefix: source lookahead may have passed
         * the winning endpoint. Owner coordinates always come from the grid. */
        while (cursor.offset < end) {
            size_t position = cursor.offset;
            tre_char_t unit; unsigned int advance;
            if (regex_next(&unit, &advance, &cursor))
                return cursor.status == CLEARTTY_OK ? CLEARTTY_DEPENDENCY_ERROR : cursor.status;
            if (position == first) {
                candidate.row = cursor.owner_row; candidate.first_col = cursor.owner_col;
            }
            candidate.last_row = cursor.owner_row; candidate.last_col = cursor.owner_end;
        }
        if (first == end) {
            tre_char_t unit; unsigned int advance;
            /* Empty results have no cell selection; every loop must progress. */
            if (regex_next(&unit, &advance, &cursor)) return cursor.status;
            continue;
        }
        candidate.found = true;
        bool after = candidate.row > origin.row ||
            (candidate.row == origin.row && candidate.first_col > origin.col);
        bool same = candidate.row == origin.row && candidate.first_col == origin.col;
        bool primary = backwards ? (!after && (!same || !origin.exclusive)) :
            (after || (same && !origin.exclusive));
        if (primary) {
            *preferred = candidate;
            if (!backwards) return CLEARTTY_OK;
        } else if (backwards || !wrapped->found) {
            *wrapped = candidate; wrapped->wrapped = true;
        }
    }
}

cleartty_status cleartty_screen_find_regex(const cleartty_screen *screen, const uint32_t *pattern, size_t length,
    cleartty_search_origin origin, bool backwards, cleartty_search_match *out_match) {
    regex_t compiled={0};
    regex_memory memory={0};
    cleartty_search_match preferred = {0}, wrapped = {0};
    cleartty_status status = CLEARTTY_OK;
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u || screen->cols == 0u ||
        pattern == NULL || length == 0u || out_match == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (length > CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        (screen->history_count != 0u && screen->history_cells == NULL)) return CLEARTTY_INVALID_STATE;
    uint32_t total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
    if (origin.row >= total || origin.col >= screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    memory.allocator=screen->_allocator;
    status = regex_compile(&memory,&compiled,pattern,length);
    if (status != CLEARTTY_OK) return status;
    for (uint32_t row = 0u; status == CLEARTTY_OK && row < total;) {
        uint32_t last = row;
        const cleartty_cell *cells; cleartty_row_state state;
        for (;;) {
            status = screen_text_row(screen, last, &cells, &state);
            if (status != CLEARTTY_OK || state.wrap_at == 0u || last + 1u == total) break;
            ++last;
        }
        if (status != CLEARTTY_OK) break;
        regex_cursor cursor = {0};
        cursor.screen = screen; cursor.row = row; cursor.last_row = last;
        status = regex_line(&memory,&compiled, cursor, origin, backwards, &preferred, &wrapped);
        if (!backwards && preferred.found) break;
        row = last + 1u;
    }
    regex_release(&compiled,&memory);
    if (status == CLEARTTY_OK) *out_match = preferred.found ? preferred : wrapped;
    return status;
}

static cleartty_status regex_read_row(const cleartty_screen *screen, uint32_t row, regex_work *work, cleartty_row_state *state) {
    cleartty_status status = regex_charge(work);
    if (status != CLEARTTY_OK) return status;
    const cleartty_cell *cells;
    return screen_text_row(screen,row,&cells,state);
}

static cleartty_status regex_capture_line(const regex_memory *memory,const regex_t *pattern, regex_cursor cursor,
    uint32_t first_row, uint32_t last_row, size_t maximum, cleartty_regex_visitor visitor, void *context, size_t *count) {
    for (;;) {
        regex_cursor engine = cursor;
        tre_str_source source = {regex_next,NULL,NULL,&engine};
        regmatch_t ranges[CLEARTTY_REGEX_MAX_CAPTURES+1];
        int result = tre_reguexec(pattern,&source,pattern->re_nsub+1u,ranges,cursor.offset == 0u ? 0 : REG_NOTBOL);
        if (engine.status != CLEARTTY_OK) return engine.status;
        if (result == REG_NOMATCH) return CLEARTTY_OK;
        if (result != REG_OK) return regex_result(memory,result);
        if (ranges[0].rm_so < 0 || ranges[0].rm_eo < ranges[0].rm_so ||
            (size_t)ranges[0].rm_eo > (size_t)INT_MAX-cursor.offset) return CLEARTTY_DEPENDENCY_ERROR;
        for (size_t i = 1u; i <= pattern->re_nsub; ++i) {
            if (ranges[i].rm_so == -1 && ranges[i].rm_eo == -1) continue;
            if (ranges[i].rm_so < ranges[0].rm_so || ranges[i].rm_eo < ranges[i].rm_so ||
                ranges[i].rm_eo > ranges[0].rm_eo) return CLEARTTY_DEPENDENCY_ERROR;
        }
        size_t base = cursor.offset, end = base+(size_t)ranges[0].rm_eo;
        cleartty_regex_match match = {.capture_count=pattern->re_nsub};
        while (cursor.offset < end) {
            size_t position = cursor.offset;
            tre_char_t value; unsigned int advance;
            if (regex_next(&value,&advance,&cursor))
                return cursor.status == CLEARTTY_OK ? CLEARTTY_DEPENDENCY_ERROR : cursor.status;
            for (size_t i = 0u; i <= pattern->re_nsub; ++i) {
                if (ranges[i].rm_so < 0 || ranges[i].rm_so == ranges[i].rm_eo ||
                    position < base+(size_t)ranges[i].rm_so || position >= base+(size_t)ranges[i].rm_eo) continue;
                cleartty_regex_capture *capture = &match.captures[i];
                if (!capture->matched) capture->first = (cleartty_text_point){cursor.owner_row,cursor.owner_col};
                capture->matched = true;
                capture->last = (cleartty_text_point){cursor.owner_row,cursor.owner_end};
            }
        }
        if (ranges[0].rm_so == ranges[0].rm_eo) {
            tre_char_t value; unsigned int advance;
            if (regex_next(&value,&advance,&cursor)) return cursor.status;
        }
        /* TRE offsets may end inside a surrogate pair or a combining/ZWJ
         * cluster. The next match starts after this whole expanded owner. */
        while (cursor.next < cursor.count) {
            tre_char_t value; unsigned int advance;
            if (regex_next(&value,&advance,&cursor))
                return cursor.status == CLEARTTY_OK ? CLEARTTY_DEPENDENCY_ERROR : cursor.status;
        }
        if (!match.captures[0].matched) continue;
        const cleartty_regex_capture *whole = &match.captures[0];
        if (whole->last.row < first_row || whole->first.row > last_row) continue;
        if (*count == maximum) return CLEARTTY_CAPACITY_EXCEEDED;
        cleartty_status status = visitor(context,&match);
        if (status != CLEARTTY_OK) return status;
        ++*count;
    }
}

cleartty_status cleartty_screen_regex_matches(const cleartty_screen *screen, const uint32_t *pattern, size_t length,
    uint32_t first_row, uint32_t last_row, size_t max_matches, size_t max_work,
    cleartty_regex_visitor visitor, void *context, cleartty_regex_scan *out) {
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u || screen->cols == 0u ||
        visitor == NULL || out == NULL || max_matches > CLEARTTY_REGEX_MAX_MATCHES || max_work == 0u ||
        max_work > CLEARTTY_REGEX_MAX_WORK) return CLEARTTY_INVALID_ARGUMENT;
    if (screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->row_states == NULL || screen->graphemes == NULL ||
        (screen->history_capacity != 0u && screen->history_start >= screen->history_capacity) ||
        (screen->history_count != 0u && (screen->history_cells == NULL || screen->history_row_states == NULL)))
        return CLEARTTY_INVALID_STATE;
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    if (first_row > last_row || last_row >= total) return CLEARTTY_INVALID_ARGUMENT;
    regex_t compiled={0};
    regex_memory memory={0};
    memory.allocator=screen->_allocator;
    cleartty_status status = regex_compile(&memory,&compiled,pattern,length);
    if (status != CLEARTTY_OK) return status;
    if (compiled.re_nsub > CLEARTTY_REGEX_MAX_CAPTURES) { regex_release(&compiled,&memory); return CLEARTTY_CAPACITY_EXCEEDED; }
    regex_work work = {0u,max_work};
    uint32_t first = first_row, last = last_row;
    cleartty_row_state state;
    while (first != 0u) {
        status = regex_read_row(screen,first-1u,&work,&state);
        if (status != CLEARTTY_OK || state.wrap_at == 0u) break;
        --first;
    }
    while (status == CLEARTTY_OK && last+1u < total) {
        status = regex_read_row(screen,last,&work,&state);
        if (status != CLEARTTY_OK || state.wrap_at == 0u) break;
        ++last;
    }
    size_t count = 0u;
    for (uint32_t row = first; status == CLEARTTY_OK && row <= last;) {
        uint32_t line_end = row;
        for (;;) {
            status = regex_read_row(screen,line_end,&work,&state);
            if (status != CLEARTTY_OK || state.wrap_at == 0u || line_end == last) break;
            ++line_end;
        }
        if (status != CLEARTTY_OK) break;
        regex_cursor cursor = {0};
        cursor.screen = screen; cursor.row = row; cursor.last_row = line_end; cursor.work = &work;
        status = regex_capture_line(&memory,&compiled,cursor,first_row,last_row,max_matches,visitor,context,&count);
        row = line_end+1u;
    }
    regex_release(&compiled,&memory);
    if (status == CLEARTTY_OK) *out = (cleartty_regex_scan){count,work.used};
    return status;
}
