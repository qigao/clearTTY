#include "screen_internal.h"
#include <cleartty/regex_matches.h>
#include <wchar.h>
#include <tre/tre.h>
#include <limits.h>
#include "../common/allocation_internal.h"
#include <stdlib.h>

/* TRE's signed offsets count UTF-16 units, not cells. Even a full retained
 * screen of maximum-size clusters fits; no text-sized storage is needed. */
_Static_assert((uint64_t)(GTY_HISTORY_MAX_ROWS + GTY_MAX_SCREEN_ROWS) *
    GTY_MAX_SCREEN_COLS * GTY_GRAPHEME_MAX_SCALARS * 2u < INT_MAX, "TRE offset budget");

typedef struct gty_regex_memory {
    stl_allocator allocator;
    size_t bytes;
    gty_status status;
} gty_regex_memory;
static void *gty_regex_allocate(void *context,size_t bytes) {
    gty_regex_memory *memory=context;
    if (memory->status!=GTY_OK) return NULL;
    if (bytes>SIZE_MAX-memory->bytes) { memory->status=GTY_CAPACITY_EXCEEDED; return NULL; }
    void *storage=NULL;
    stl_status status=memory->allocator.allocate(memory->allocator.context,bytes,&storage);
    if (status!=STL_OK) { memory->status=gty_allocation_status(status); return NULL; }
    if (storage==NULL) { memory->status=GTY_INVALID_DATA; return NULL; }
    memory->bytes+=bytes; return storage;
}
static void gty_regex_deallocate(void *context,void *storage,size_t bytes) {
    gty_regex_memory *memory=context;
    if (bytes>memory->bytes) abort();
    memory->allocator.deallocate(memory->allocator.context,storage,bytes);
    memory->bytes-=bytes;
}
static void gty_regex_release(regex_t *compiled,gty_regex_memory *memory) {
    tre_regfree(compiled);
    if (memory->bytes!=0u) abort();
}

typedef struct gty_regex_work { size_t used, limit; } gty_regex_work;
static gty_status gty_regex_charge(gty_regex_work *work) {
    /* Existing find is bounded by Screen geometry. Capture enumeration supplies
     * its separate explicit work budget; neither path grows a text buffer. */
    if (work == NULL) return GTY_OK;
    if (work->used == work->limit) return GTY_CAPACITY_EXCEEDED;
    ++work->used; return GTY_OK;
}

typedef struct gty_regex_cursor {
    const gty_screen *screen;
    uint32_t row, last_row, col;
    uint32_t owner_row, owner_col, owner_end;
    wchar_t units[GTY_GRAPHEME_MAX_SCALARS * 2];
    size_t next, count, offset;
    gty_status status;
    gty_regex_work *work;
} gty_regex_cursor;

static size_t gty_regex_units(uint32_t scalar, wchar_t *units) {
    if (scalar <= 0xffffu) { units[0] = (wchar_t)scalar; return 1u; }
    scalar -= 0x10000u;
    units[0] = (wchar_t)(0xd800u + (scalar >> 10u));
    units[1] = (wchar_t)(0xdc00u + (scalar & 0x3ffu));
    return 2u;
}

/* The source cannot return an application status through TRE's EOF boolean.
 * Retain it explicitly and check it before interpreting any engine result. */
static int gty_regex_next(tre_char_t *value, unsigned int *advance, void *context) {
    gty_regex_cursor *cursor = context;
    *value = 0; *advance = 1u;
    if (cursor->status != GTY_OK) return 1;
    cursor->status = gty_regex_charge(cursor->work);
    if (cursor->status != GTY_OK) return 1;
    while (cursor->next == cursor->count) {
        const gty_cell *cells;
        gty_row_state state;
        gty_grapheme_view text;
        cursor->status = gty_regex_charge(cursor->work);
        if (cursor->status != GTY_OK) return 1;
        cursor->status = gty_screen_text_row(cursor->screen, cursor->row, &cells, &state);
        if (cursor->status != GTY_OK) return 1;
        uint32_t end = state.wrap_at != 0u ? state.wrap_at : state.used;
        if (cursor->col >= end) {
            if (cursor->row == cursor->last_row) return 1;
            ++cursor->row; cursor->col = 0u; continue;
        }
        const gty_cell *cell = &cells[cursor->col];
        if (gty_cell_is_continuation(cell) || (cell->width != 1u && cell->width != 2u) ||
            cell->width > end - cursor->col ||
            (cell->width == 2u && !gty_cell_is_continuation(&cells[cursor->col + 1u]))) {
            cursor->status = GTY_INVALID_DATA; return 1;
        }
        cursor->status = gty_grapheme_decode(cursor->screen->graphemes, &cell->codepoint, &text);
        if (cursor->status != GTY_OK) return 1;
        cursor->owner_row = cursor->row; cursor->owner_col = cursor->col;
        cursor->owner_end = cursor->col + cell->width - 1u;
        cursor->col += cell->width; cursor->next = 0u; cursor->count = 0u;
        for (size_t index = 0u; index < text.length; ++index) {
            uint32_t scalar = text.scalars[index];
            if (scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu)) {
                cursor->status = GTY_INVALID_DATA; return 1;
            }
            cursor->count += gty_regex_units(scalar == 0u ? ' ' : scalar,
                cursor->units + cursor->count);
        }
    }
    if (cursor->offset == INT_MAX) { cursor->status = GTY_CAPACITY_EXCEEDED; return 1; }
    *value = cursor->units[cursor->next++]; ++cursor->offset;
    return 0;
}

static gty_status gty_regex_result(const gty_regex_memory *memory,int result) {
    if (memory->status!=GTY_OK) return memory->status;
    if (result == REG_ESPACE) return GTY_OUT_OF_MEMORY;
    return GTY_DEPENDENCY_ERROR;
}

/* Resource admission only; TRE remains the syntax/semantics authority. Charging
 * all intervals multiplicatively bounds nested expansion without another AST.
 * Independent repeats deliberately receive the same conservative charge. */
static gty_status gty_regex_budget(const uint32_t *pattern, size_t length, size_t charge) {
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
                return GTY_INVALID_DATA; /* TRE rejects collating/equivalence forms. */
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
            if (minimum > RE_DUP_MAX) return GTY_INVALID_DATA;
        }
        factor = minimum;
        if (at < length && pattern[at] == ',') {
            ++at; factor = 0u;
            bool bounded = at < length && pattern[at] >= '0' && pattern[at] <= '9';
            while (at < length && pattern[at] >= '0' && pattern[at] <= '9') {
                factor = factor * 10u + (unsigned)(pattern[at++] - '0');
                if (factor > RE_DUP_MAX) return GTY_INVALID_DATA;
            }
            if (!bounded) factor = minimum + 1u;
        }
        if (at == length || pattern[at] != '}') continue;
        if (factor == 0u) factor = 1u;
        if (charge > GTY_SEARCH_MAX_REGEX_EXPANSION / factor) return GTY_CAPACITY_EXCEEDED;
        charge *= factor; i = at;
    }
    return GTY_OK;
}

static gty_status gty_regex_compile(gty_regex_memory *memory,regex_t *compiled, const uint32_t *pattern, size_t length) {
    wchar_t units[GTY_SEARCH_MAX_CODEPOINTS*2]; size_t count = 0u;
    if (!gty_allocator_valid(memory->allocator) || pattern == NULL || length == 0u) return GTY_INVALID_ARGUMENT;
    if (length > GTY_SEARCH_MAX_CODEPOINTS) return GTY_CAPACITY_EXCEEDED;
    bool escaped = false;
    for (size_t index = 0u; index < length; ++index) {
        uint32_t scalar = pattern[index];
        if (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu) || scalar > 0x10ffffu ||
            (scalar >= 0xd800u && scalar <= 0xdfffu)) return GTY_INVALID_DATA;
        /* Suffix enumeration cannot preserve TRE's contextual word extensions. */
        if (escaped && (scalar == 'b' || scalar == 'B' || scalar == '<' || scalar == '>')) return GTY_INVALID_DATA;
        escaped = !escaped && scalar == '\\';
        count += gty_regex_units(scalar,units+count);
    }
    gty_status status = gty_regex_budget(pattern,length,count);
    if (status != GTY_OK) return status;
    const tre_allocator_t allocator={memory,gty_regex_allocate,gty_regex_deallocate};
    int result = tre_regwncomp_with_allocator(compiled,units,count,REG_EXTENDED,&allocator);
    if (result != REG_OK) {
        if (memory->bytes!=0u) abort();
        return memory->status!=GTY_OK?memory->status:result==REG_ESPACE?GTY_OUT_OF_MEMORY:GTY_INVALID_DATA;
    }
    if (tre_have_backrefs(compiled) || tre_have_approx(compiled)) {
        gty_regex_release(compiled,memory); return GTY_INVALID_DATA;
    }
    return GTY_OK;
}

gty_status gty_regex_pattern_validate(stl_allocator allocator,const uint32_t *pattern, size_t length, size_t *out_captures) {
    if (out_captures == NULL) return GTY_INVALID_ARGUMENT;
    regex_t compiled={0};
    gty_regex_memory memory={0};
    memory.allocator=allocator;
    gty_status status = gty_regex_compile(&memory,&compiled,pattern,length);
    if (status != GTY_OK) return status;
    size_t count = compiled.re_nsub;
    gty_regex_release(&compiled,&memory);
    if (count > GTY_REGEX_MAX_CAPTURES) return GTY_CAPACITY_EXCEEDED;
    *out_captures = count; return GTY_OK;
}

static gty_status gty_regex_line(const gty_regex_memory *memory,const regex_t *pattern, gty_regex_cursor cursor,
    gty_search_origin origin, bool backwards, gty_search_match *preferred,
    gty_search_match *wrapped) {
    for (;;) {
        gty_regex_cursor source_cursor = cursor;
        tre_str_source source = {gty_regex_next, NULL, NULL, &source_cursor};
        regmatch_t range;
        int result = tre_reguexec(pattern, &source, 1u, &range,
            cursor.offset == 0u ? 0 : REG_NOTBOL);
        if (source_cursor.status != GTY_OK) return source_cursor.status;
        if (result == REG_NOMATCH) return GTY_OK;
        if (result != REG_OK) return gty_regex_result(memory,result);
        if (range.rm_so < 0 || range.rm_eo < range.rm_so ||
            (size_t)range.rm_eo > (size_t)INT_MAX - cursor.offset) return GTY_DEPENDENCY_ERROR;
        size_t first = cursor.offset + (size_t)range.rm_so;
        size_t end = cursor.offset + (size_t)range.rm_eo;
        gty_search_match candidate = {0};
        /* Replay only this consumed prefix: source lookahead may have passed
         * the winning endpoint. Owner coordinates always come from the grid. */
        while (cursor.offset < end) {
            size_t position = cursor.offset;
            tre_char_t unit; unsigned int advance;
            if (gty_regex_next(&unit, &advance, &cursor))
                return cursor.status == GTY_OK ? GTY_DEPENDENCY_ERROR : cursor.status;
            if (position == first) {
                candidate.row = cursor.owner_row; candidate.first_col = cursor.owner_col;
            }
            candidate.last_row = cursor.owner_row; candidate.last_col = cursor.owner_end;
        }
        if (first == end) {
            tre_char_t unit; unsigned int advance;
            /* Empty results have no cell selection; every loop must progress. */
            if (gty_regex_next(&unit, &advance, &cursor)) return cursor.status;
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
            if (!backwards) return GTY_OK;
        } else if (backwards || !wrapped->found) {
            *wrapped = candidate; wrapped->wrapped = true;
        }
    }
}

gty_status gty_screen_find_regex(const gty_screen *screen, const uint32_t *pattern, size_t length,
    gty_search_origin origin, bool backwards, gty_search_match *out_match) {
    regex_t compiled={0};
    gty_regex_memory memory={0};
    gty_search_match preferred = {0}, wrapped = {0};
    gty_status status = GTY_OK;
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u || screen->cols == 0u ||
        pattern == NULL || length == 0u || out_match == NULL) return GTY_INVALID_ARGUMENT;
    if (length > GTY_SEARCH_MAX_CODEPOINTS) return GTY_CAPACITY_EXCEEDED;
    if (screen->history_count > screen->history_capacity || screen->history_capacity > GTY_HISTORY_MAX_ROWS ||
        screen->rows > GTY_MAX_SCREEN_ROWS || screen->cols > GTY_MAX_SCREEN_COLS ||
        (screen->history_count != 0u && screen->history_cells == NULL)) return GTY_INVALID_STATE;
    uint32_t total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
    if (origin.row >= total || origin.col >= screen->cols) return GTY_INVALID_ARGUMENT;
    memory.allocator=screen->_allocator;
    status = gty_regex_compile(&memory,&compiled,pattern,length);
    if (status != GTY_OK) return status;
    for (uint32_t row = 0u; status == GTY_OK && row < total;) {
        uint32_t last = row;
        const gty_cell *cells; gty_row_state state;
        for (;;) {
            status = gty_screen_text_row(screen, last, &cells, &state);
            if (status != GTY_OK || state.wrap_at == 0u || last + 1u == total) break;
            ++last;
        }
        if (status != GTY_OK) break;
        gty_regex_cursor cursor = {0};
        cursor.screen = screen; cursor.row = row; cursor.last_row = last;
        status = gty_regex_line(&memory,&compiled, cursor, origin, backwards, &preferred, &wrapped);
        if (!backwards && preferred.found) break;
        row = last + 1u;
    }
    gty_regex_release(&compiled,&memory);
    if (status == GTY_OK) *out_match = preferred.found ? preferred : wrapped;
    return status;
}

static gty_status gty_regex_read_row(const gty_screen *screen, uint32_t row, gty_regex_work *work, gty_row_state *state) {
    gty_status status = gty_regex_charge(work);
    if (status != GTY_OK) return status;
    const gty_cell *cells;
    return gty_screen_text_row(screen,row,&cells,state);
}

static gty_status gty_regex_capture_line(const gty_regex_memory *memory,const regex_t *pattern, gty_regex_cursor cursor,
    uint32_t first_row, uint32_t last_row, size_t maximum, gty_regex_visitor visitor, void *context, size_t *count) {
    for (;;) {
        gty_regex_cursor engine = cursor;
        tre_str_source source = {gty_regex_next,NULL,NULL,&engine};
        regmatch_t ranges[GTY_REGEX_MAX_CAPTURES+1];
        int result = tre_reguexec(pattern,&source,pattern->re_nsub+1u,ranges,cursor.offset == 0u ? 0 : REG_NOTBOL);
        if (engine.status != GTY_OK) return engine.status;
        if (result == REG_NOMATCH) return GTY_OK;
        if (result != REG_OK) return gty_regex_result(memory,result);
        if (ranges[0].rm_so < 0 || ranges[0].rm_eo < ranges[0].rm_so ||
            (size_t)ranges[0].rm_eo > (size_t)INT_MAX-cursor.offset) return GTY_DEPENDENCY_ERROR;
        for (size_t i = 1u; i <= pattern->re_nsub; ++i) {
            if (ranges[i].rm_so == -1 && ranges[i].rm_eo == -1) continue;
            if (ranges[i].rm_so < ranges[0].rm_so || ranges[i].rm_eo < ranges[i].rm_so ||
                ranges[i].rm_eo > ranges[0].rm_eo) return GTY_DEPENDENCY_ERROR;
        }
        size_t base = cursor.offset, end = base+(size_t)ranges[0].rm_eo;
        gty_regex_match match = {.capture_count=pattern->re_nsub};
        while (cursor.offset < end) {
            size_t position = cursor.offset;
            tre_char_t value; unsigned int advance;
            if (gty_regex_next(&value,&advance,&cursor))
                return cursor.status == GTY_OK ? GTY_DEPENDENCY_ERROR : cursor.status;
            for (size_t i = 0u; i <= pattern->re_nsub; ++i) {
                if (ranges[i].rm_so < 0 || ranges[i].rm_so == ranges[i].rm_eo ||
                    position < base+(size_t)ranges[i].rm_so || position >= base+(size_t)ranges[i].rm_eo) continue;
                gty_regex_capture *capture = &match.captures[i];
                if (!capture->matched) capture->first = (gty_text_point){cursor.owner_row,cursor.owner_col};
                capture->matched = true;
                capture->last = (gty_text_point){cursor.owner_row,cursor.owner_end};
            }
        }
        if (ranges[0].rm_so == ranges[0].rm_eo) {
            tre_char_t value; unsigned int advance;
            if (gty_regex_next(&value,&advance,&cursor)) return cursor.status;
        }
        /* TRE offsets may end inside a surrogate pair or a combining/ZWJ
         * cluster. The next match starts after this whole expanded owner. */
        while (cursor.next < cursor.count) {
            tre_char_t value; unsigned int advance;
            if (gty_regex_next(&value,&advance,&cursor))
                return cursor.status == GTY_OK ? GTY_DEPENDENCY_ERROR : cursor.status;
        }
        if (!match.captures[0].matched) continue;
        const gty_regex_capture *whole = &match.captures[0];
        if (whole->last.row < first_row || whole->first.row > last_row) continue;
        if (*count == maximum) return GTY_CAPACITY_EXCEEDED;
        gty_status status = visitor(context,&match);
        if (status != GTY_OK) return status;
        ++*count;
    }
}

gty_status gty_screen_regex_matches(const gty_screen *screen, const uint32_t *pattern, size_t length,
    uint32_t first_row, uint32_t last_row, size_t max_matches, size_t max_work,
    gty_regex_visitor visitor, void *context, gty_regex_scan *out) {
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u || screen->cols == 0u ||
        visitor == NULL || out == NULL || max_matches > GTY_REGEX_MAX_MATCHES || max_work == 0u ||
        max_work > GTY_REGEX_MAX_WORK) return GTY_INVALID_ARGUMENT;
    if (screen->rows > GTY_MAX_SCREEN_ROWS || screen->cols > GTY_MAX_SCREEN_COLS ||
        screen->history_count > screen->history_capacity || screen->history_capacity > GTY_HISTORY_MAX_ROWS ||
        screen->row_states == NULL || screen->graphemes == NULL ||
        (screen->history_capacity != 0u && screen->history_start >= screen->history_capacity) ||
        (screen->history_count != 0u && (screen->history_cells == NULL || screen->history_row_states == NULL)))
        return GTY_INVALID_STATE;
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    if (first_row > last_row || last_row >= total) return GTY_INVALID_ARGUMENT;
    regex_t compiled={0};
    gty_regex_memory memory={0};
    memory.allocator=screen->_allocator;
    gty_status status = gty_regex_compile(&memory,&compiled,pattern,length);
    if (status != GTY_OK) return status;
    if (compiled.re_nsub > GTY_REGEX_MAX_CAPTURES) { gty_regex_release(&compiled,&memory); return GTY_CAPACITY_EXCEEDED; }
    gty_regex_work work = {0u,max_work};
    uint32_t first = first_row, last = last_row;
    gty_row_state state;
    while (first != 0u) {
        status = gty_regex_read_row(screen,first-1u,&work,&state);
        if (status != GTY_OK || state.wrap_at == 0u) break;
        --first;
    }
    while (status == GTY_OK && last+1u < total) {
        status = gty_regex_read_row(screen,last,&work,&state);
        if (status != GTY_OK || state.wrap_at == 0u) break;
        ++last;
    }
    size_t count = 0u;
    for (uint32_t row = first; status == GTY_OK && row <= last;) {
        uint32_t line_end = row;
        for (;;) {
            status = gty_regex_read_row(screen,line_end,&work,&state);
            if (status != GTY_OK || state.wrap_at == 0u || line_end == last) break;
            ++line_end;
        }
        if (status != GTY_OK) break;
        gty_regex_cursor cursor = {0};
        cursor.screen = screen; cursor.row = row; cursor.last_row = line_end; cursor.work = &work;
        status = gty_regex_capture_line(&memory,&compiled,cursor,first_row,last_row,max_matches,visitor,context,&count);
        row = line_end+1u;
    }
    gty_regex_release(&compiled,&memory);
    if (status == GTY_OK) *out = (gty_regex_scan){count,work.used};
    return status;
}
