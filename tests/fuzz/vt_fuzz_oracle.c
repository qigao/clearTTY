#include "vt_fuzz_oracle.h"
#include <cleartty/vt_parser.h>
#include <cleartty/text_navigation.h>
#include <cleartty/regex_matches.h>
#include <cleartty/allocation.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { FUZZ_STORAGE_BYTES = 64*1024*1024 };
typedef struct fuzz_owner {
    cleartty_screen screen;
    cleartty_vt_parser parser;
    size_t bytes;
    uint64_t replies,titles,clipboards;
} fuzz_owner;

static void require(bool condition) { if (!condition) abort(); }
static stl_status allocate(void *context,size_t bytes,void **out) {
    fuzz_owner *owner = context; *out = NULL;
    if (bytes > FUZZ_STORAGE_BYTES-owner->bytes) return STL_CAPACITY_EXCEEDED;
    stl_allocator heap = cleartty_heap_allocator();
    stl_status status = heap.allocate(heap.context,bytes,out);
    if (status == STL_OK) owner->bytes += bytes;
    return status;
}
static void release(void *context,void *storage,size_t bytes) {
    fuzz_owner *owner = context; require(owner->bytes >= bytes);
    stl_allocator heap = cleartty_heap_allocator(); heap.deallocate(heap.context,storage,bytes);
    owner->bytes -= bytes;
}
/* Deliberate modulo2^64 checksum; never used for security or allocation sizes. */
static uint64_t hash(uint64_t value,const uint8_t *bytes,size_t length) {
    value ^= (uint64_t)length;
    for (size_t i = 0u; i < length; ++i) value = (value ^ bytes[i])*UINT64_C(1099511628211);
    return value;
}
typedef struct capture_digest { uint64_t value; size_t count; } capture_digest;
static cleartty_status capture_match(void *context,const cleartty_regex_match *match) {
    capture_digest *digest = context;
    require(match->capture_count <= CLEARTTY_REGEX_MAX_CAPTURES);
    ++digest->count;
    /* Hash semantic fields, never structure padding or ephemeral pointers. */
    digest->value = hash(digest->value,(const uint8_t *)&match->capture_count,sizeof(match->capture_count));
    for (size_t i = 0u; i <= match->capture_count; ++i) {
        const cleartty_regex_capture *capture = &match->captures[i];
        uint32_t fields[] = {capture->matched ? 1u : 0u,capture->first.row,capture->first.col,
            capture->last.row,capture->last.col};
        digest->value = hash(digest->value,(const uint8_t *)fields,sizeof(fields));
    }
    return CLEARTTY_OK;
}
static cleartty_status reply(void *context,const uint8_t *bytes,size_t length) {
    fuzz_owner *owner = context; owner->replies = hash(owner->replies,bytes,length); return CLEARTTY_OK;
}
static cleartty_status title(void *context,const uint8_t *bytes,size_t length) {
    fuzz_owner *owner = context; require(length <= CLEARTTY_VT_MAX_TITLE_BYTES);
    for (size_t i = 0u; i < length; ++i) require(bytes[i] >= 32u && bytes[i] != 127u);
    owner->titles = hash(owner->titles,bytes,length); return CLEARTTY_OK;
}
static cleartty_status clipboard(void *context,const cleartty_osc52_request *request) {
    fuzz_owner *owner = context;
    require(request->text.len <= CLEARTTY_OSC52_MAX_TEXT_BYTES);
    require(request->selection == 'c' || request->selection == 's');
    require(request->text.len == 0u || (vstr_utf8_valid(request->text) && memchr(request->text.data,0,request->text.len) == NULL));
    const uint8_t kind[] = {(uint8_t)request->selection,(uint8_t)(request->query ? 1u : 0u)};
    owner->clipboards = hash(owner->clipboards,kind,sizeof(kind));
    owner->clipboards = hash(owner->clipboards,(const uint8_t *)request->text.data,request->text.len);
    return CLEARTTY_OK;
}
static void initialize(fuzz_owner *owner,uint32_t rows,uint32_t cols,uint32_t history) {
    stl_allocator selected = {owner,allocate,release};
    require(cleartty_screen_init_with_history(selected,&owner->screen,rows,cols,history) == CLEARTTY_OK);
    require(cleartty_vt_parser_init(&owner->parser,&owner->screen) == CLEARTTY_OK);
    require(cleartty_vt_parser_set_reply(&owner->parser,owner,reply) == CLEARTTY_OK);
    require(cleartty_vt_parser_enable_keyboard(&owner->parser) == CLEARTTY_OK);
    require(cleartty_vt_parser_set_title(&owner->parser,owner,title) == CLEARTTY_OK);
    require(cleartty_vt_parser_set_clipboard(&owner->parser,CLEARTTY_OSC52_READ|CLEARTTY_OSC52_WRITE,owner,clipboard) == CLEARTTY_OK);
}
static void invariant(const fuzz_owner *owner) {
    const cleartty_screen *s = &owner->screen; const cleartty_vt_parser *p = &owner->parser;
    require(s->rows != 0u && s->cols != 0u && s->cursor_row < s->rows);
    require(s->cursor_col <= s->cols); /* Deferred wrap permits exactly cols. */
    require(s->scroll_top <= s->scroll_bottom && s->scroll_bottom < s->rows);
    require(s->history_count <= s->history_capacity && s->view_offset <= s->history_count);
    require(s->history_capacity ? s->history_start < s->history_capacity : s->history_start == 0u);
    cleartty_browse_cursor browse;
    require(cleartty_screen_browse_get(s,&browse) == CLEARTTY_OK);
    uint8_t keyboard_flags[2];
    require(cleartty_keyboard_current(&s->_keyboard[0],&keyboard_flags[0]) == CLEARTTY_OK);
    require(cleartty_keyboard_current(&s->_keyboard[1],&keyboard_flags[1]) == CLEARTTY_OK);
    require(s->input_modes.keyboard_flags == keyboard_flags[s->alternate_active ? 1u : 0u]);
    require(cleartty_shell_directory_valid(&s->shell_directory));
    for (size_t bank = 0u; bank < 2u; ++bank) {
        require(s->shell_state[bank].phase <= CLEARTTY_SHELL_OUTPUT);
        require(s->shell_state[bank].exit_known || s->shell_state[bank].exit_status == 0);
    }
    for (size_t i = 0u; i < (size_t)s->rows*(s->cols+1u); ++i)
        require(((s->semantic_marks[i]|s->other_semantic_marks[i]) & ~CLEARTTY_SEMANTIC_MASK) == 0u);
    require(!p->feeding && p->state <= CLEARTTY_VT_KITTY_ESCAPE && p->utf8_remaining <= 3u);
    require(p->param_count <= 16u && p->osc_length <= sizeof(p->osc_bytes) && p->image_length <= sizeof(p->image_command));
}
static void compare(fuzz_owner *a,fuzz_owner *b) {
    const cleartty_screen *x = &a->screen,*y = &b->screen;
    require(x->rows == y->rows && x->cols == y->cols);
    require(x->cursor_row == y->cursor_row && x->cursor_col == y->cursor_col);
    require(x->scroll_top == y->scroll_top && x->scroll_bottom == y->scroll_bottom);
    require(x->alternate_active == y->alternate_active && x->history_count == y->history_count);
    require(x->view_offset == y->view_offset);
    cleartty_browse_cursor browse_a,browse_b;
    require(cleartty_screen_browse_get(x,&browse_a) == CLEARTTY_OK);
    require(cleartty_screen_browse_get(y,&browse_b) == CLEARTTY_OK);
    require(browse_a.active == browse_b.active && browse_a.point.row == browse_b.point.row &&
        browse_a.point.col == browse_b.point.col && browse_a.preferred_col == browse_b.preferred_col);
    require(x->clock_ms == y->clock_ms && x->_sync_until_ms == y->_sync_until_ms);
    for (size_t bank = 0u; bank < 2u; ++bank) {
        require(x->_keyboard[bank].count == y->_keyboard[bank].count);
        require(memcmp(x->_keyboard[bank].entries,y->_keyboard[bank].entries,x->_keyboard[bank].count) == 0);
    }
    require(x->input_modes.keyboard_flags == y->input_modes.keyboard_flags);
    {
        const cleartty_text_point origin = {(x->alternate_active ? 0u : x->history_count)+x->cursor_row,
            x->cursor_col < x->cols ? x->cursor_col : x->cols-1u};
        const size_t bytes_a = a->bytes, bytes_b = b->bytes;
        const uint64_t generation_a = x->generation, generation_b = y->generation;
        for (unsigned motion = 0u; motion < CLEARTTY_TEXT_MOTION_COUNT; ++motion) {
            cleartty_text_point first = {UINT32_MAX,UINT32_MAX},second = first;
            cleartty_status one = cleartty_screen_text_move(x,origin,(cleartty_text_motion)motion,3u,origin.col,&first);
            cleartty_status two = cleartty_screen_text_move(y,origin,(cleartty_text_motion)motion,3u,origin.col,&second);
            require(one == two && first.row == second.row && first.col == second.col);
        }
        for (unsigned unit = CLEARTTY_SELECT_CHARACTER; unit <= CLEARTTY_SELECT_RECTANGLE; ++unit) {
            cleartty_selection first = {0},second = {0};
            cleartty_status one = cleartty_screen_text_select(x,origin,origin,(cleartty_selection_unit)unit,&first);
            cleartty_status two = cleartty_screen_text_select(y,origin,origin,(cleartty_selection_unit)unit,&second);
            require(one == two && first.active == second.active && first.rectangular == second.rectangular &&
                first.first_row == second.first_row && first.first_col == second.first_col &&
                first.last_row == second.last_row && first.last_col == second.last_col);
        }
        const uint32_t expression[] = {'(','[','a','-','z',']','+',')'};
        uint32_t top = x->alternate_active ? 0u : x->history_count-x->view_offset;
        capture_digest first = {0},second = {0};
        cleartty_regex_scan one_scan = {SIZE_MAX,SIZE_MAX},two_scan = one_scan;
        cleartty_status one = cleartty_screen_regex_matches(x,expression,sizeof(expression)/sizeof(*expression),
            top,top+x->rows-1u,16u,32768u,capture_match,&first,&one_scan);
        cleartty_status two = cleartty_screen_regex_matches(y,expression,sizeof(expression)/sizeof(*expression),
            top,top+y->rows-1u,16u,32768u,capture_match,&second,&two_scan);
        require(one == two && first.count == second.count && first.value == second.value &&
            one_scan.matches == two_scan.matches && one_scan.work_used == two_scan.work_used);
        require(a->bytes == bytes_a && b->bytes == bytes_b);
        require(x->generation == generation_a && y->generation == generation_b);
    }
    for (size_t bank = 0u; bank < 2u; ++bank) {
        require(x->shell_state[bank].phase == y->shell_state[bank].phase);
        require(x->shell_state[bank].exit_known == y->shell_state[bank].exit_known);
        require(x->shell_state[bank].exit_status == y->shell_state[bank].exit_status);
    }
    size_t mark_bytes = (size_t)x->rows*(x->cols+1u);
    require(memcmp(x->semantic_marks,y->semantic_marks,mark_bytes) == 0);
    require(memcmp(x->other_semantic_marks,y->other_semantic_marks,mark_bytes) == 0);
    for (uint32_t row = 0u; row < x->history_count; ++row) {
        const uint8_t *first = x->history_semantic_marks+(size_t)((x->history_start+row)%x->history_capacity)*(x->cols+1u);
        const uint8_t *second = y->history_semantic_marks+(size_t)((y->history_start+row)%y->history_capacity)*(y->cols+1u);
        require(memcmp(first,second,x->cols+1u) == 0);
        for (uint32_t col = 0u; col <= x->cols; ++col) require((first[col] & ~CLEARTTY_SEMANTIC_MASK) == 0u);
    }
    require(x->shell_directory.host_length == y->shell_directory.host_length &&
        x->shell_directory.path_length == y->shell_directory.path_length);
    require(memcmp(x->shell_directory.host,y->shell_directory.host,x->shell_directory.host_length+1u) == 0);
    require(memcmp(x->shell_directory.path,y->shell_directory.path,x->shell_directory.path_length+1u) == 0);
    require(memcmp(x->dynamic_colors.palette,y->dynamic_colors.palette,sizeof(x->dynamic_colors.palette)) == 0);
    require(x->dynamic_colors.foreground == y->dynamic_colors.foreground && x->dynamic_colors.background == y->dynamic_colors.background &&
        x->dynamic_colors.cursor == y->dynamic_colors.cursor && x->dynamic_colors.background_override == y->dynamic_colors.background_override &&
        x->dynamic_colors.cursor_override == y->dynamic_colors.cursor_override);
    require(a->replies == b->replies && a->titles == b->titles);
    require(a->clipboards == b->clipboards);
    for (uint32_t row = 0u; row < x->rows; ++row) for (uint32_t col = 0u; col < x->cols; ++col) {
        const cleartty_cell *left = cleartty_screen_cell(x,row,col),*right = cleartty_screen_cell(y,row,col);
        require(left->width == right->width && left->flags == right->flags);
        require(cleartty_cell_valid_color_refs(left) && cleartty_cell_valid_color_refs(right));
        require(left->foreground == right->foreground && left->background == right->background &&
            (left->attrs & CLEARTTY_ATTR_CELL_MASK) == (right->attrs & CLEARTTY_ATTR_CELL_MASK));
        /* Grapheme/link handles are owner-local. Compare their semantic values,
         * allowing future batching to use different valid storage identities. */
        cleartty_grapheme_view first,second; cleartty_grapheme_metadata first_meta,second_meta;
        require(cleartty_grapheme_decode(x->graphemes,&left->codepoint,&first) == CLEARTTY_OK);
        require(cleartty_grapheme_decode(y->graphemes,&right->codepoint,&second) == CLEARTTY_OK);
        require(first.length == second.length && memcmp(first.scalars,second.scalars,first.length*sizeof(*first.scalars)) == 0);
        require(cleartty_grapheme_get_metadata(x->graphemes,&left->codepoint,&first_meta) == CLEARTTY_OK);
        require(cleartty_grapheme_get_metadata(y->graphemes,&right->codepoint,&second_meta) == CLEARTTY_OK);
        require(first_meta.foreground_index == second_meta.foreground_index && first_meta.underline_color == second_meta.underline_color &&
            first_meta.underline_index == second_meta.underline_index && first_meta.attributes == second_meta.attributes);
        if (((left->attrs | right->attrs) >> CLEARTTY_ATTR_LINK_SHIFT) != 0u) {
            char first_uri[CLEARTTY_LINK_MAX_BYTES+1u],second_uri[CLEARTTY_LINK_MAX_BYTES+1u]; size_t first_length,second_length;
            require(cleartty_screen_copy_hyperlink(x,row,col,first_uri,sizeof(first_uri),&first_length) == CLEARTTY_OK);
            require(cleartty_screen_copy_hyperlink(y,row,col,second_uri,sizeof(second_uri),&second_length) == CLEARTTY_OK);
            require(first_length == second_length && memcmp(first_uri,second_uri,first_length) == 0);
        }
    }
    size_t first_length = 0u,second_length = 0u;
    require(cleartty_screen_copy_transcript(x,NULL,0u,&first_length) == CLEARTTY_CAPACITY_EXCEEDED);
    require(cleartty_screen_copy_transcript(y,NULL,0u,&second_length) == CLEARTTY_CAPACITY_EXCEEDED);
    require(first_length == second_length && first_length < FUZZ_STORAGE_BYTES);
    char *first = NULL,*second = NULL; size_t extent = first_length+1u;
    require(allocate(a,extent,(void **)&first) == STL_OK);
    require(allocate(b,extent,(void **)&second) == STL_OK);
    require(cleartty_screen_copy_transcript(x,first,extent,&first_length) == CLEARTTY_OK);
    require(cleartty_screen_copy_transcript(y,second,extent,&second_length) == CLEARTTY_OK);
    require(memcmp(first,second,extent) == 0);
    release(a,first,extent); release(b,second,extent);
}

int test_vt_fuzz_case(const uint8_t *data,size_t length) {
    if (length < 3u || length > TEST_VT_FUZZ_INPUT_BYTES) return 0;
    fuzz_owner whole = {0},stream = {0};
    const uint32_t rows = 1u+data[0]%8u,cols = 1u+data[1]%32u,history = data[2]%9u;
    initialize(&whole,rows,cols,history); initialize(&stream,rows,cols,history);
    if ((data[2] & 1u) != 0u) {
        require(cleartty_screen_browse_set(&whole.screen,true) == CLEARTTY_OK);
        require(cleartty_screen_browse_set(&stream.screen,true) == CLEARTTY_OK);
        cleartty_text_point origin = {data[0]%rows,data[1]%cols};
        require(cleartty_screen_browse_seek(&whole.screen,origin) == CLEARTTY_OK);
        require(cleartty_screen_browse_seek(&stream.screen,origin) == CLEARTTY_OK);
    }
    cleartty_status first = cleartty_vt_parser_feed(&whole.parser,data+3u,length-3u),second = CLEARTTY_OK;
    invariant(&whole);
    for (size_t offset = 3u; offset < length && second == CLEARTTY_OK;) {
        size_t count = 1u+(data[offset] ^ data[0])%31u;
        if (count > length-offset) count = length-offset;
        second = cleartty_vt_parser_feed(&stream.parser,data+offset,count);
        invariant(&stream); offset += count;
    }
    require(first == second); compare(&whole,&stream);
    cleartty_screen_destroy(&whole.screen); cleartty_screen_destroy(&stream.screen);
    require(whole.bytes == 0u && stream.bytes == 0u);
    return 0;
}
