#include <cleartty/terminal.h>
#include <cleartty/render_state.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <file/fs.h>
#include <string.h>
#include "allocation_fixture.h"

static cleartty_status color_feed(cleartty_terminal *terminal, const char *text) {
    size_t index;
    for (index = 0u; text[index] != '\0'; ++index) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + index, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
static cleartty_status color_refuse_reply(void *context, const uint8_t *bytes, size_t length) {
    (void)context; (void)bytes; (void)length; return CLEARTTY_CAPACITY_EXCEEDED;
}

suite("VT indexed and direct colors") {
    static cleartty_terminal terminal;
    static cleartty_render_state snapshot;
    static cleartty_screen resized;
    static fs_buf_t color_catalog;
    static tstr color_command;
    before_each() { check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 2u, 8u, 4u), CLEARTTY_OK); }
    it("retains explicit equal-valued OSC ownership at every palette index across a theme rebase") {
        for (unsigned i = 0u; i < CLEARTTY_PALETTE_SIZE; ++i) {
            uint32_t c = terminal.screen.dynamic_colors.palette[i];
            color_command = tstr_format("\x1b]4;{};#{:06x}\x07",i,c >> 8u);
            check_not_null(color_command);
            check_equal(color_feed(&terminal,color_command),CLEARTTY_OK);
            tstr_free(color_command); color_command = NULL;
        }
        for (size_t i = 0u; i < 4u; ++i)
            check_equal(terminal.screen.dynamic_colors.palette_overrides[i],UINT64_MAX);
        check_equal(color_feed(&terminal,"\x1b]10;#ffffff;#000000;#ffffff\x07"),CLEARTTY_OK);
        check_true(terminal.screen.dynamic_colors.foreground_override);
        check_true(terminal.screen.dynamic_colors.background_override);
        check_true(terminal.screen.dynamic_colors.cursor_override);
        cleartty_terminal_colors next = terminal.screen.colors;
#define REBASE_DIFFERENT(kind, section, type, member, initial, low, high, update) next.palette.member ^= UINT32_C(0xffffff00);
        Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, REBASE_DIFFERENT)
#undef REBASE_DIFFERENT
        next.foreground = UINT32_C(0x123456ff); next.background = UINT32_C(0x223344ff); next.cursor = UINT32_C(0x334455ff);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&next),CLEARTTY_OK);
        cleartty_terminal_colors original = cleartty_terminal_colors_defaults();
        for (unsigned i = 0u; i < CLEARTTY_PALETTE_SIZE; ++i)
            check_equal(terminal.screen.dynamic_colors.palette[i],cleartty_terminal_initial_color(&original,i));
        check_equal(terminal.screen.dynamic_colors.foreground,original.foreground);
        check_equal(terminal.screen.dynamic_colors.background,original.background);
        check_equal(terminal.screen.dynamic_colors.cursor,original.cursor);
        check_equal(color_feed(&terminal,"\x1b]104\x07\x1b]110\x07\x1b]111\x07\x1b]112\x07"),CLEARTTY_OK);
        for (unsigned i = 0u; i < CLEARTTY_PALETTE_SIZE; ++i)
            check_equal(terminal.screen.dynamic_colors.palette[i],cleartty_terminal_initial_color(&next,i));
        for (size_t i = 0u; i < 4u; ++i) check_equal(terminal.screen.dynamic_colors.palette_overrides[i],UINT64_C(0));
        check_equal(terminal.screen.dynamic_colors.foreground,next.foreground);
        check_equal(terminal.screen.dynamic_colors.background,next.background);
        check_equal(terminal.screen.dynamic_colors.cursor,next.cursor);
        check_false(terminal.screen.dynamic_colors.foreground_override);
        check_false(terminal.screen.dynamic_colors.background_override);
        check_false(terminal.screen.dynamic_colors.cursor_override);
    }
    it("releases individual equal-valued palette overrides without acquiring ownership from queries") {
        check_equal(color_feed(&terminal,"\x1b]4;0;#000000;63;#5fffff;64;#870000;127;#af00af;128;#af00d7;191;#d7ff5f;192;#d7ff87;255;#eeeeee\x07"),CLEARTTY_OK);
        check_equal(color_feed(&terminal,"\x1b]104;0;64;128;192\x07\x1b]4;1;?;64;?\x07\x1b]10;?;?;?\x07"),CLEARTTY_OK);
        for (size_t i = 0u; i < 4u; ++i)
            check_equal(terminal.screen.dynamic_colors.palette_overrides[i],UINT64_C(1) << 63u);
        check_false(terminal.screen.dynamic_colors.foreground_override);
        check_false(terminal.screen.dynamic_colors.background_override);
        check_false(terminal.screen.dynamic_colors.cursor_override);
        cleartty_terminal_colors next = terminal.screen.colors;
        next.palette.color0 = UINT32_C(0x112233ff); next.palette.color1 = UINT32_C(0x223344ff);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&next),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[0],next.palette.color0);
        check_equal(terminal.screen.dynamic_colors.palette[1],next.palette.color1);
        check_equal(terminal.screen.dynamic_colors.palette[63],UINT32_C(0x5fffffff));
    }
    it("rebases indexed and default snapshots while retaining direct RGB and indexed underline identity") {
        check_equal(color_feed(&terminal,"\x1b[31;41;4;58;5;1mA\x1b[0;38;2;205;49;49;48;2;205;49;49mB\x1b[0mC"),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,2u,8u),CLEARTTY_OK);
        size_t copied; cleartty_grapheme_metadata metadata;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        cleartty_render_state_mark_clean(&snapshot);
        uint64_t token = cleartty_screen_view_row_token(&terminal.screen,0u);
        cleartty_terminal_colors next = terminal.screen.colors;
        next.palette.color1 = UINT32_C(0x123456ff); next.foreground = UINT32_C(0x234567ff);
        next.background = UINT32_C(0x345678ff); next.cursor = UINT32_C(0x456789ff);
        next.selection_background = UINT32_C(0x56789aff); next.selection_foreground = UINT32_C(0x6789abff);
        next.cursor_text = UINT32_C(0x789abcff);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&next),CLEARTTY_OK);
        check_equal(cleartty_screen_view_row_token(&terminal.screen,0u),token);
        check_equal(snapshot.cells[0].foreground,UINT32_C(0xcd3131ff));
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(copied,(size_t)2u);
        check_equal(snapshot.cells[0].foreground,next.palette.color1);
        check_equal(snapshot.cells[0].background,next.palette.color1);
        check_equal(snapshot.cells[1].foreground,UINT32_C(0xcd3131ff));
        check_equal(snapshot.cells[1].background,UINT32_C(0xcd3131ff));
        check_equal(snapshot.cells[2].foreground,next.foreground);
        check_equal(snapshot.cells[2].background,next.background);
        check_equal(snapshot.cursor_color,next.cursor);
        check_equal(snapshot.background_color,next.background);
        check_equal(terminal.screen.colors.selection_background,next.selection_background);
        check_equal(terminal.screen.colors.selection_foreground,next.selection_foreground);
        check_equal(terminal.screen.colors.cursor_text,next.cursor_text);
        check_equal(cleartty_grapheme_get_metadata(snapshot.graphemes,&snapshot.cells[0].codepoint,&metadata),CLEARTTY_OK);
        check_equal(metadata.underline_color,next.palette.color1); check_equal(metadata.underline_index,1u);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes,&terminal.screen.cells[0].codepoint,&metadata),CLEARTTY_OK);
        check_equal(metadata.underline_index,1u);
        check_equal(sizeof(cleartty_cell),(size_t)16u);
    }
    it("preserves history content versions and saved rendition while recoloring both banks") {
        check_equal(color_feed(&terminal,"\x1b[31mA\r\nB\r\nC\x1b" "7\x1b[?1049h\x1b[0mD"),CLEARTTY_OK);
        uint64_t alternate_token = cleartty_screen_view_row_token(&terminal.screen,0u);
        cleartty_terminal_colors next = terminal.screen.colors;
        next.palette.color1 = UINT32_C(0x123456ff); next.foreground = UINT32_C(0x234567ff);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&next),CLEARTTY_OK);
        check_true(terminal.screen.alternate_active);
        check_equal(cleartty_screen_view_row_token(&terminal.screen,0u),alternate_token);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors,&terminal.screen.current),next.foreground);
        check_equal(color_feed(&terminal,"\x1b[?1049l\x1b" "8"),CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors,&terminal.screen.current),next.palette.color1);
        check_true(cleartty_screen_scroll_view(&terminal.screen,1));
        uint64_t history_token = cleartty_screen_view_row_token(&terminal.screen,0u);
        next.palette.color1 = UINT32_C(0x345678ff);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&next),CLEARTTY_OK);
        check_equal(cleartty_screen_view_row_token(&terminal.screen,0u),history_token);
        check_equal(terminal.screen.view_offset,1u);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,2u,8u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(snapshot.cells[0].codepoint,(uint32_t)'A');
        check_equal(snapshot.cells[0].foreground,next.palette.color1);
    }
    it("preserves OSC ownership through resize and reflow and clears it only on RIS") {
        check_equal(color_feed(&terminal,"\x1b]4;1;#cd3131;255;#eeeeee\x07\x1b]10;#ffffff;#000000;#ffffff\x07\x1b[!p"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(),&resized,3u,6u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        cleartty_terminal_colors next = resized.colors;
        next.foreground = UINT32_C(0x112233ff); next.palette.color1 = UINT32_C(0x223344ff);
        check_equal(cleartty_screen_rebase_colors(&resized,&next),CLEARTTY_OK);
        check_equal(resized.dynamic_colors.foreground,UINT32_C(0xffffffff));
        check_equal(resized.dynamic_colors.palette[1],UINT32_C(0xcd3131ff));
        check_equal(resized.dynamic_colors.palette_overrides[0],UINT64_C(2));
        check_equal(resized.dynamic_colors.palette_overrides[3],UINT64_C(1) << 63u);
        cleartty_screen_reset(&resized);
        check_equal(resized.dynamic_colors.foreground,next.foreground);
        check_equal(resized.dynamic_colors.palette[1],next.palette.color1);
        check_false(resized.dynamic_colors.foreground_override);
        for (size_t i = 0u; i < 4u; ++i) check_equal(resized.dynamic_colors.palette_overrides[i],UINT64_C(0));
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_OK);
        check_true(resized.dynamic_colors.foreground_override);
        check_equal(resized.dynamic_colors.palette_overrides[3],UINT64_C(1) << 63u);
    }
    it("rejects every nonopaque candidate field before changing color state, damage or held output") {
        check_equal(color_feed(&terminal,"\x1b[31mA\x1b]4;1;#112233\x07\x1b[?2026h"),CLEARTTY_OK);
        for (uint32_t row = 0u; row < terminal.screen.rows; ++row) cleartty_screen_clear_row_dirty(&terminal.screen,row);
        uint64_t generation = terminal.screen.generation, deadline = terminal.screen._sync_until_ms;
        cleartty_terminal_colors original = terminal.screen.colors;
        cleartty_terminal_colors invalid;
#define REBASE_REJECT_COLOR(kind, section, type, member, initial, low, high, update) \
        invalid = original; invalid.member &= UINT32_C(0xffffff00); \
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&invalid),CLEARTTY_INVALID_ARGUMENT);
        Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, REBASE_REJECT_COLOR)
#undef REBASE_REJECT_COLOR
#define REBASE_REJECT_PALETTE(kind, section, type, member, initial, low, high, update) \
        invalid = original; invalid.palette.member &= UINT32_C(0xffffff00); \
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&invalid),CLEARTTY_INVALID_ARGUMENT);
        Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, REBASE_REJECT_PALETTE)
#undef REBASE_REJECT_PALETTE
        cleartty_screen empty = {0};
        check_equal(cleartty_screen_rebase_colors(NULL,&original),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_rebase_colors(&empty,&original),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(terminal.screen.generation,generation);
        check_equal(terminal.screen._sync_until_ms,deadline);
        check_equal(terminal.screen.dirty_words[0],UINT64_C(0));
        check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0x112233ff));
        check_equal(terminal.screen.dynamic_colors.palette_overrides[0],UINT64_C(2));
        check_equal(terminal.screen.colors.foreground,original.foreground);
        check_equal(terminal.screen.colors.palette.color1,original.palette.color1);
        cleartty_terminal_colors next = original; next.background = UINT32_C(0x223344ff);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&next),CLEARTTY_OK);
        check_false(cleartty_screen_synchronized_output(&terminal.screen));
        check_not_equal(terminal.screen.dirty_words[0],UINT64_C(0));
        check_equal(terminal.screen.dynamic_colors.background,next.background);
        check_equal(cleartty_screen_rebase_colors(&terminal.screen,&terminal.screen.colors),CLEARTTY_OK);
    }
    it("does not publish override ownership for malformed OSC batches or refused replies") {
        check_equal(color_feed(&terminal,"\x1b]4;0;#000000;1;invalid\x07\x1b]10;#ffffff;invalid\x07"),CLEARTTY_OK);
        for (size_t i = 0u; i < 4u; ++i) check_equal(terminal.screen.dynamic_colors.palette_overrides[i],UINT64_C(0));
        check_false(terminal.screen.dynamic_colors.foreground_override);
        check_equal(color_feed(&terminal,"\x1b]4;0;#000000\x07\x1b]10;#ffffff\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette_overrides[0],UINT64_C(1));
        check_true(terminal.screen.dynamic_colors.foreground_override);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,NULL,color_refuse_reply),CLEARTTY_OK);
        check_equal(color_feed(&terminal,"\x1b]4;1;#cd3131;2;?\x07"),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(terminal.screen.dynamic_colors.palette_overrides[0],UINT64_C(1));
    }
    it("resolves every unchanged X.Org catalog entry through OSC with independent RGB expectations") {
        check_equal(fs_read_file(CLEARTTY_X11_COLORS_PATH,&color_catalog),0);
        vstr source = vstr_from_buf(color_catalog.base,color_catalog.len);
        size_t rows = 0u;
        while (source.len != 0u) {
            size_t end = 0u;
            while (end < source.len && source.data[end] != '\n') ++end;
            vstr line = vstr_from_buf(source.data,end);
            source = end == source.len ? (vstr){0} : vstr_from_buf(source.data+end+1u,source.len-end-1u);
            unsigned channels[3] = {0}; size_t pos = 0u;
            for (unsigned c = 0u; c < 3u; ++c) {
                while (pos < line.len && (line.data[pos] == ' ' || line.data[pos] == '\t')) ++pos;
                size_t first = pos;
                while (pos < line.len && line.data[pos] >= '0' && line.data[pos] <= '9') {
                    channels[c] = channels[c]*10u+(unsigned)(line.data[pos]-'0'); ++pos;
                }
                check_true(pos > first && pos-first <= 3u && channels[c] <= 255u);
            }
            while (pos < line.len && (line.data[pos] == ' ' || line.data[pos] == '\t')) ++pos;
            check_true(pos < line.len);
            vstr name = vstr_from_buf(line.data+pos,line.len-pos);
            uint32_t expected = channels[0] << 24u | channels[1] << 16u | channels[2] << 8u | 255u;
            unsigned slot = (unsigned)(rows%256u);
            terminal.screen.dynamic_colors.palette[slot] = expected ^ UINT32_C(0xffffff00);
            color_command = tstr_format("\x1b]4;{};{}\x07",slot,name);
            check_not_null(color_command);
            check_equal(color_feed(&terminal,color_command),CLEARTTY_OK);
            capture(rows,"%zu");
            check_equal(terminal.screen.dynamic_colors.palette[slot],expected);
            tstr_free(color_command); color_command = NULL; ++rows;
        }
        check_equal(rows,(size_t)782u);
    }
    it("uses X11 values rather than CSS values and accepts catalog aliases and ASCII case") {
        check_equal(color_feed(&terminal,"\x1b]10; GrEeN ;gRaY;MaRoOn\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.foreground,UINT32_C(0x00ff00ff));
        check_equal(terminal.screen.dynamic_colors.background,UINT32_C(0xbebebeff));
        check_equal(terminal.screen.dynamic_colors.cursor,UINT32_C(0xb03060ff));
        check_equal(color_feed(&terminal,"\x1b]4;1;purple;2;web green;3;web gray;4;light goldenrod yellow;5;LightGoldenrodYellow;6;gray50;7;grey100\x07"),CLEARTTY_OK);
        static const uint32_t expected[] = {0xa020f0ffu,0x008000ffu,0x808080ffu,0xfafad2ffu,0xfafad2ffu,0x7f7f7fffu,0xffffffffu};
        for (size_t i = 0u; i < sizeof(expected)/sizeof(*expected); ++i)
            check_equal(terminal.screen.dynamic_colors.palette[i+1u],expected[i]);
    }
    it("converts linear intensity fractions to sRGB and preserves decimal exponent semantics") {
        check_equal(color_feed(&terminal,"\x1b]4;1;rgbi:.5/.25/.75;2;RGBI:+.18/3.1308e-3/1e-3;3;rgbi:100e-2/001e0/-0E+300;4;RgB:80/80/80\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0xbc89e1ff));
        check_equal(terminal.screen.dynamic_colors.palette[2],UINT32_C(0x760a03ff));
        check_equal(terminal.screen.dynamic_colors.palette[3],UINT32_C(0xffff00ff));
        check_equal(terminal.screen.dynamic_colors.palette[4],UINT32_C(0x808080ff));
    }
    it("recolors indexed and default references while equal truecolor remains unchanged") {
        check_equal(color_feed(&terminal,"\x1b[31;41mA\x1b[38;2;205;49;49;48;2;205;49;49mB\x1b[0mC"),CLEARTTY_OK);
        check_equal(terminal.screen.cells[0].foreground,1u);
        check_true((terminal.screen.cells[0].flags & CLEARTTY_CELL_FG_INDEXED) != 0u);
        check_equal(color_feed(&terminal,"\x1b]4;1;#123456\x07\x1b]10;#abcdef;#010203;#2468ac\x1b\\"),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,2u,8u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(snapshot.cells[0].foreground,UINT32_C(0x123456ff));
        check_equal(snapshot.cells[0].background,UINT32_C(0x123456ff));
        check_equal(snapshot.cells[1].foreground,UINT32_C(0xcd3131ff));
        check_equal(snapshot.cells[1].background,UINT32_C(0xcd3131ff));
        check_equal(snapshot.cells[2].foreground,UINT32_C(0xabcdefff));
        check_equal(snapshot.cells[2].background,UINT32_C(0x010203ff));
        check_equal(snapshot.cursor_color,UINT32_C(0x2468acff));
        check_true(snapshot.background_override); check_true(snapshot.cursor_override);
        check_equal(snapshot.cells[0].flags,0u);
        cleartty_render_state_mark_clean(&snapshot);
        check_equal(color_feed(&terminal,"\x1b]4;1;#654321\x07"),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(copied,(size_t)2u);
        check_equal(snapshot.cells[0].foreground,UINT32_C(0x654321ff));
        check_equal(snapshot.cells[1].foreground,UINT32_C(0xcd3131ff));
    }
    it("resolves indexed underline in its owned snapshot without mutating source identity") {
        check_equal(color_feed(&terminal,"\x1b[4;58;5;1mA\x1b]4;1;#010203\x07"),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,2u,8u),CLEARTTY_OK);
        size_t copied; cleartty_grapheme_metadata metadata;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(cleartty_grapheme_get_metadata(snapshot.graphemes,&snapshot.cells[0].codepoint,&metadata),CLEARTTY_OK);
        check_equal(metadata.underline_color,UINT32_C(0x010203ff));
        check_equal(metadata.underline_index,1u); /* Provenance also carries Kitty placement IDs. */
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes,&terminal.screen.cells[0].codepoint,&metadata),CLEARTTY_OK);
        check_equal(metadata.underline_index,1u);
    }
    it("shares active palette across banks and preserves references through saved cursor and resize") {
        check_equal(color_feed(&terminal,"\x1b[31mA\x1b" "7\x1b[?1049h\x1b]4;1;#223344\x07\x1b[0mB\x1b[?1049l\x1b" "8C"),CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors,&terminal.screen.cells[0]),UINT32_C(0x223344ff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors,&terminal.screen.cells[1]),UINT32_C(0x223344ff));
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(),&resized,3u,6u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(resized.dynamic_colors.palette[1],UINT32_C(0x223344ff));
        check_equal(resized.current.foreground,1u);
        check_true((resized.current.flags & CLEARTTY_CELL_FG_INDEXED) != 0u);
    }
    it("applies palette updates to retained history when scrolled back") {
        check_equal(color_feed(&terminal,"\x1b[31mA\r\nB\r\nC\x1b]4;1;#778899\x07"),CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen,1));
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,2u,8u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_OK);
        check_equal(snapshot.cells[0].codepoint,(uint32_t)'A');
        check_equal(snapshot.cells[0].foreground,UINT32_C(0x778899ff));
    }
    it("resets selected palette entries and all dynamic defaults to configuration") {
        terminal.screen.colors.palette.color1 = UINT32_C(0x112233ff);
        terminal.screen.colors.foreground = UINT32_C(0x445566ff);
        cleartty_screen_reset(&terminal.screen);
        check_equal(color_feed(&terminal,"\x1b]4;1;#000001;255;#000002\x07\x1b]10;#000003;#000004;#000005\x07\x1b]104;1\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0x112233ff));
        check_equal(terminal.screen.dynamic_colors.palette[255],UINT32_C(0x000002ff));
        check_equal(color_feed(&terminal,"\x1b]104\x1b\\\x1b]110\x07\x1b]111;\x07\x1b]112\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[255],UINT32_C(0xeeeeeeff));
        check_equal(terminal.screen.dynamic_colors.foreground,UINT32_C(0x445566ff));
        check_equal(terminal.screen.dynamic_colors.background,terminal.screen.colors.background);
        check_equal(terminal.screen.dynamic_colors.cursor,terminal.screen.colors.cursor);
        check_false(terminal.screen.dynamic_colors.background_override); check_false(terminal.screen.dynamic_colors.cursor_override);
    }
    it("DECSTR keeps active colors while RIS restores baseline") {
        check_equal(color_feed(&terminal,"\x1b]4;200;#123456\x07\x1b]10;#abcdef;#010203;#112233\x07\x1b[!p"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[200],UINT32_C(0x123456ff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors,&terminal.screen.current),UINT32_C(0xabcdefff));
        check_equal(color_feed(&terminal,"\x1b" "c"),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[200],cleartty_terminal_initial_color(&terminal.screen.colors,200u));
        check_equal(terminal.screen.dynamic_colors.foreground,terminal.screen.colors.foreground);
        check_false(terminal.screen.dynamic_colors.background_override);
    }
    it("keeps ordinary indexed CJK text out of the bounded grapheme dictionary") {
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(),&terminal,100u,120u,0u),CLEARTTY_OK);
        check_equal(color_feed(&terminal,"\x1b[31;44m"),CLEARTTY_OK);
        for (uint32_t i = 0u; i < 6000u; ++i) {
            check_equal(cleartty_screen_put(&terminal.screen,0x4e00u+i),CLEARTTY_OK);
            check_equal(terminal.screen.cells[2u*i].codepoint,0x4e00u+i);
        }
        check_equal(sizeof(cleartty_cell),(size_t)16u);
    }
    it("rejects malformed color references before consuming snapshot damage") {
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&snapshot,2u,8u),CLEARTTY_OK);
        terminal.screen.cells[0].flags = CLEARTTY_CELL_FG_INDEXED;
        terminal.screen.cells[0].foreground = 256u;
        size_t copied = 99u;
        check_equal(cleartty_render_state_sync(&snapshot,&terminal.screen,&copied),CLEARTTY_INVALID_DATA);
        check_equal(copied,(size_t)99u); check_false(snapshot.has_snapshot);
        check_true(cleartty_screen_row_dirty(&terminal.screen,0u));
    }
    for (unsigned variant = 0u; variant <= 5u; ++variant) {
    it("retains each extended underline variant without consuming hyperlink bits variant=%u", variant) {
        char input[96];
        int length = fmt(input, sizeof(input), "\x1b]8;;https://style.test/\x1b\\\x1b[2;3;9;4:{}mA", variant);
        check_greater(length, 0);
        check_equal(color_feed(&terminal, input), CLEARTTY_OK);
        const cleartty_cell *cell = &terminal.screen.cells[0];
        check_true((cell->attrs >> CLEARTTY_ATTR_LINK_SHIFT) != 0u);
        check_equal((cell->attrs & CLEARTTY_ATTR_UNDERLINE) != 0u, variant != 0u);
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &cell->codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.attributes, (uint32_t)(CLEARTTY_TEXT_FAINT | CLEARTTY_TEXT_ITALIC | CLEARTTY_TEXT_STRIKETHROUGH |
            (variant == 0u ? 0u : (variant-1u) << CLEARTTY_TEXT_UNDERLINE_SHIFT)));
        check_equal(color_feed(&terminal, "\x1b[22;23;24;29mB"), CLEARTTY_OK);
        cell = &terminal.screen.cells[1];
        check_true((cell->attrs >> CLEARTTY_ATTR_LINK_SHIFT) != 0u);
        check_false((cell->attrs & CLEARTTY_ATTR_UNDERLINE) != 0u);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &cell->codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.attributes, (uint32_t)0u);
    }
    }
    it("commits extended SGR atomically and preserves it through saved cursors and reset") {
        check_equal(color_feed(&terminal, "\x1b[1;2;3;9;21m\x1b" "7\x1b[m\x1b" "8A"), CLEARTTY_OK);
        const uint32_t expected = CLEARTTY_TEXT_FAINT | CLEARTTY_TEXT_ITALIC | CLEARTTY_TEXT_STRIKETHROUGH | (1u << CLEARTTY_TEXT_UNDERLINE_SHIFT);
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.attributes, expected);
        check_true((terminal.screen.cells[0].attrs & CLEARTTY_ATTR_BOLD) != 0u);
        check_equal(color_feed(&terminal, "\x1b[0;4:6mB"), CLEARTTY_OK);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[1].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.attributes, expected);
        check_equal(color_feed(&terminal, "\x1b[0mC"), CLEARTTY_OK);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[2].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.attributes, (uint32_t)0u);
    }
    it("copies extended grapheme attributes into independent snapshots and resized history") {
        check_equal(color_feed(&terminal, "\x1b[2;3;9;4:3mA\xcc\x81\xe4\xb8\xad\r\nB\r\nC"), CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(cleartty_heap_allocator(), &resized, 2u, 6u, 4u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen, &resized), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&resized, 1));
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 2u, 6u), CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&snapshot, &resized, &copied), CLEARTTY_OK);
        cleartty_screen_destroy(&resized);
        cleartty_terminal_destroy(&terminal);
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(snapshot.graphemes, &snapshot.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.attributes, (uint32_t)(CLEARTTY_TEXT_FAINT | CLEARTTY_TEXT_ITALIC | CLEARTTY_TEXT_STRIKETHROUGH | (2u << CLEARTTY_TEXT_UNDERLINE_SHIFT)));
        cleartty_grapheme_view text;
        check_equal(cleartty_grapheme_decode(snapshot.graphemes, &snapshot.cells[0].codepoint, &text), CLEARTTY_OK);
        check_equal(text.length, (size_t)2u); check_equal(text.scalars[1], (uint32_t)0x301u);
    }
    after_each() {
        tstr_free(color_command); color_command = NULL;
        fs_buf_free(&color_catalog);
        cleartty_screen_destroy(&resized);
        cleartty_render_state_destroy(&snapshot);
        cleartty_terminal_destroy(&terminal);
    }

    it("retains underline colors in text metadata and keeps ordinary palette text as scalars") {
        cleartty_grapheme_metadata metadata;
        check_equal(color_feed(&terminal, "\x1b[38;5;42;58;5;7;4mA"), CLEARTTY_OK);
        check_equal(terminal.screen.color_metadata.foreground_index, 42u);
        check_equal(terminal.screen.color_metadata.underline_index, 7u);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.underline_color, terminal.screen.color_metadata.underline_color);
        check_true((terminal.screen.cells[0].attrs & CLEARTTY_ATTR_UNDERLINE) != 0u);
        check_equal(color_feed(&terminal, "\x1b[59;24mB"), CLEARTTY_OK);
        check_equal(terminal.screen.cells[1].codepoint, (uint32_t)'B');
        check_equal(terminal.screen.color_metadata.foreground_index, 42u);
        check_equal(terminal.screen.color_metadata.underline_color, 0u);
    }
    it("restores indexed image metadata with DECSC and rejects invalid SGR58 atomically") {
        cleartty_grapheme_metadata metadata;
        check_equal(color_feed(&terminal, "\x1b[38;5;42;58:5:7m\x1b" "7\x1b[m\x1b" "8"
            "\x1b[0;58;2;256;0;0m\xf4\x8e\xbb\xae"), CLEARTTY_OK);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.foreground_index, 42u); check_equal(metadata.underline_index, 7u);
        check_equal(metadata.underline_color, terminal.screen.color_metadata.underline_color);
        check_equal(color_feed(&terminal, "\x1b[38;2;0;0;42;58:2::0:0:7m\xf4\x8e\xbb\xae"), CLEARTTY_OK);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[1].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.foreground_index, (uint32_t)CLEARTTY_COLOR_DIRECT);
        check_equal(metadata.underline_color, UINT32_C(0x000007ff));
    }
    it("trims metadata-bearing erase blanks without adding text to clipboard output") {
        char text[256]; size_t length;
        check_equal(color_feed(&terminal, "A\x1b[4;58;2;0;255;0m\x1b[K"), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_text(&terminal.screen, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "A");
        cleartty_grapheme_metadata metadata;
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[1].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.underline_color, UINT32_C(0x00ff00ff));
    }
    it("collects obsolete color values while keeping saved rendition metadata alive") {
        char command[96]; cleartty_grapheme_metadata metadata;
        check_equal(color_feed(&terminal, "\x1b[58;2;1;2;3m\x1b" "7"), CLEARTTY_OK);
        for (unsigned i = 0u; i < 4100u; ++i) {
            int length = fmt(command, sizeof(command), "\x1b[H\x1b[58;2;{};{};0mA", i >> 8u, i & 255u);
            check_true(length > 0); check_equal(color_feed(&terminal, command), CLEARTTY_OK);
        }
        check_equal(color_feed(&terminal, "\x1b" "8\x1b[K"), CLEARTTY_OK);
        check_equal(cleartty_grapheme_get_metadata(terminal.screen.graphemes, &terminal.screen.cells[0].codepoint, &metadata), CLEARTTY_OK);
        check_equal(metadata.underline_color, UINT32_C(0x010203ff));
    }
    it("maps the first 16 indexed colors to the normal and bright ANSI palette") {
        static const uint32_t palette[] = {
            0x000000ffu, 0xcd3131ffu, 0x0dbc79ffu, 0xe5e510ffu,
            0x2472c8ffu, 0xbc3fbcffu, 0x11a8cdffu, 0xe5e5e5ffu,
            0x666666ffu, 0xf14c4cffu, 0x23d18bffu, 0xf5f543ffu,
            0x3b8eeaffu, 0xd670d6ffu, 0x29b8dbffu, 0xffffffffu
        };
        unsigned index;
        for (index = 0u; index < 16u; ++index) {
            char sequence[64];
            int length = fmt(sequence, sizeof(sequence), "\x1b[38;5;{};48:5:{}m", index, index);
            capture(index, "%u");
            check_true(length > 0 && (size_t)length < sizeof(sequence));
            check_equal(color_feed(&terminal, sequence), CLEARTTY_OK);
            check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), palette[index]);
            check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), palette[index]);
            length = fmt(sequence, sizeof(sequence), "\x1b[{};{}m",
                (index < 8u ? 30u : 90u) + index % 8u,
                (index < 8u ? 40u : 100u) + index % 8u);
            check_true(length > 0 && (size_t)length < sizeof(sequence));
            check_equal(color_feed(&terminal, sequence), CLEARTTY_OK);
            check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), palette[index]);
            check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), palette[index]);
        }
    }

    it("maps the entire 216-color cube in red, green, blue order") {
        static const uint32_t levels[] = {0u, 95u, 135u, 175u, 215u, 255u};
        unsigned red, green, blue, index = 16u;
        for (red = 0u; red < 6u; ++red) {
            for (green = 0u; green < 6u; ++green) {
                for (blue = 0u; blue < 6u; ++blue, ++index) {
                    char sequence[64];
                    uint32_t expected = (levels[red] << 24u) | (levels[green] << 16u) |
                        (levels[blue] << 8u) | 255u;
                    int length = fmt(sequence, sizeof(sequence), "\x1b[38:5:{};48;5;{}m", index, index);
                    capture(index, "%u");
                    check_true(length > 0 && (size_t)length < sizeof(sequence));
                    check_equal(color_feed(&terminal, sequence), CLEARTTY_OK);
                    check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), expected);
                    check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), expected);
                }
            }
        }
    }

    it("maps all 24 grayscale entries including their endpoints") {
        static const uint32_t levels[] = {
            8u, 18u, 28u, 38u, 48u, 58u, 68u, 78u, 88u, 98u, 108u, 118u,
            128u, 138u, 148u, 158u, 168u, 178u, 188u, 198u, 208u, 218u, 228u, 238u
        };
        unsigned index;
        for (index = 0u; index < 24u; ++index) {
            char sequence[32];
            uint32_t expected = levels[index] * UINT32_C(0x01010100) | 255u;
            int length = fmt(sequence, sizeof(sequence), "\x1b[38;5;{}m", 232u + index);
            capture(index, "%u");
            check_true(length > 0 && (size_t)length < sizeof(sequence));
            check_equal(color_feed(&terminal, sequence), CLEARTTY_OK);
            check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), expected);
        }
    }

    it("accepts semicolon RGB, colon RGB and optional colon color-space identifiers") {
        static const char *const forms[] = {
            "\x1b[38;2;0;127;255;48;2;255;0;8m",
            "\x1b[38:2:0:127:255;48:2:255:0:8m",
            "\x1b[38:2::0:127:255;48:2::255:0:8m",
            "\x1b[38:2:0:0:127:255;48:2:0:255:0:8m",
            "\x1b[38:2:123:0:127:255;48:2:123:255:0:8m"
        };
        size_t index;
        for (index = 0u; index < sizeof(forms) / sizeof(forms[0]); ++index) {
            check_equal(color_feed(&terminal, forms[index]), CLEARTTY_OK);
            check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x007fffff));
            check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xff0008ff));
        }
    }

    it("preserves independent colors and styles through resets") {
        check_equal(color_feed(&terminal, "\x1b[1;7;38;2;1;7;22;48;5;200m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x010716ff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xff00d7ff));
        check_equal(terminal.screen.current.attrs, (uint16_t)(CLEARTTY_ATTR_BOLD | CLEARTTY_ATTR_INVERSE | CLEARTTY_ATTR_BACKGROUND_SET));
        check_equal(color_feed(&terminal, "\x1b[39m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xffffffff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xff00d7ff));
        check_equal(color_feed(&terminal, "\x1b[49;22;27m"), CLEARTTY_OK);
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x000000ff));
        check_equal(terminal.screen.current.attrs, (uint16_t)0u);
        check_equal(color_feed(&terminal, "\x1b[91;102;1;7m\x1b[m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xffffffff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x000000ff));
        check_equal(terminal.screen.current.attrs, (uint16_t)0u);
    }

    it("rejects malformed colors without partial style changes or channel interpretation") {
        static const char *const malformed[] = {
            "\x1b[0;38m", "\x1b[0;38;5m", "\x1b[0;38;5;256m", "\x1b[0;38;2;1;7m",
            "\x1b[0;38;2;256;0;0m", "\x1b[0;38;2;0;256;0m", "\x1b[0;48;2;0;0;256m",
            "\x1b[0;48;5;4294967295m", "\x1b[0;38;1;7;22m", "\x1b[0;38;2;;7;22m",
            "\x1b[0;38;5;m", "\x1b[0;38:5:m", "\x1b[0;38:5:1:7m", "\x1b[0;38:2:1:7m",
            "\x1b[0;38:2:::7:22m", "\x1b[0;38:2::1:7:256m", "\x1b[0;38;2:1:7:22m",
            "\x1b[0;38;2;1;7;22:0m", "\x1b[0;38:2:0:1:7:22:0m",
            "\x1b[0;38;2;42949672960;0;0m", "\x1b[0;38;2;1;2;3;48;5;256m"
        };
        size_t index;
        for (index = 0u; index < sizeof(malformed) / sizeof(malformed[0]); ++index) {
            capture(index, "%zu");
            check_equal(color_feed(&terminal, "\x1b[1;7;31;42m"), CLEARTTY_OK);
            check_equal(color_feed(&terminal, malformed[index]), CLEARTTY_OK);
            check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xcd3131ff));
            check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x0dbc79ff));
            check_equal(terminal.screen.current.attrs, (uint16_t)(CLEARTTY_ATTR_BOLD | CLEARTTY_ATTR_INVERSE | CLEARTTY_ATTR_BACKGROUND_SET));
        }
    }

    it("keeps colon groups distinct from neighboring SGR values and non-SGR CSI") {
        check_equal(color_feed(&terminal, "\x1b[4:3;38:5:21;1m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x0000ffff));
        check_equal(terminal.screen.current.attrs, (uint16_t)(CLEARTTY_ATTR_BOLD|CLEARTTY_ATTR_UNDERLINE));
        check_equal(terminal.screen.color_metadata.attributes,(uint32_t)(2u<<CLEARTTY_TEXT_UNDERLINE_SHIFT));
        check_equal(color_feed(&terminal, "\x1b[2;3H\x1b[1:1H\x1b[?7:25l"), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_true(terminal.screen.cursor_visible);
        check_true(terminal.screen.auto_wrap);
        check_equal(color_feed(&terminal, "\x1b[;m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0xffffffff));
        check_equal(terminal.screen.current.attrs, (uint16_t)0u);
    }

    it("counts colon subparameters against the fixed 16-value budget") {
        check_equal(color_feed(&terminal, "\x1b[1;7;38:2::1:2:3;48:2::4:5:6;22;27m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x010203ff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x040506ff));
        check_equal(terminal.screen.current.attrs, (uint16_t)CLEARTTY_ATTR_BACKGROUND_SET);
        check_equal(color_feed(&terminal, "\x1b[0;1;7;38:2::9:8:7;48:2::6:5:4;22;27m"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x010203ff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x040506ff));
    }

    it("applies new colors only to future cells and current-color erase blanks") {
        uint64_t generation;
        check_equal(color_feed(&terminal, "A"), CLEARTTY_OK);
        generation = terminal.screen.generation;
        check_equal(color_feed(&terminal, "\x1b[38:2::12:34:56;48;5;214m"), CLEARTTY_OK);
        check_equal(terminal.screen.generation, generation);
        check_equal(color_feed(&terminal, "B\x1b[K"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 0u, 0u)), UINT32_C(0xffffffff));
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 0u, 1u)), UINT32_C(0x0c2238ff));
        check_equal(cleartty_cell_background(&terminal.screen.dynamic_colors, cleartty_screen_cell(&terminal.screen, 0u, 7u)), UINT32_C(0xffaf00ff));
    }

    it("retains direct colors in saved cursors, history and render snapshots") {
        size_t copied;
        check_equal(color_feed(&terminal, "\x1b[38;2;12;34;56;48:5:214mA\x1b[?1049h\x1b[0m\x1b[?1049l"
            "\r\nB\r\nC"), CLEARTTY_OK);
        check_equal(cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current), UINT32_C(0x0c2238ff));
        check_true(cleartty_screen_scroll_view(&terminal.screen, 1));
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 2u, 8u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&snapshot, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(snapshot.cells[0].codepoint, (uint32_t)'A');
        check_equal(snapshot.cells[0].foreground, UINT32_C(0x0c2238ff));
        check_equal(snapshot.cells[0].background, UINT32_C(0xffaf00ff));
        check_false(snapshot.cursor_visible);
    }
}


typedef struct color_storage_probe {
    allocation_probe *memory;
    cleartty_terminal *terminal;
    cleartty_dynamic_colors before;
    uint64_t generation;
    size_t baseline,baseline_live,calls,length,charge;
    cleartty_status status;
    bool uncommitted,selected;
    char bytes[7169];
} color_storage_probe;
static cleartty_status color_storage_reply(void *context,const uint8_t *bytes,size_t length) {
    color_storage_probe *probe=context; ++probe->calls;
    probe->charge=probe->memory->used-probe->baseline;
    probe->uncommitted=memcmp(&probe->terminal->screen.dynamic_colors,&probe->before,sizeof(probe->before))==0 &&
        probe->terminal->screen.generation==probe->generation && probe->terminal->screen.dirty_words[0]==0u;
    probe->selected=false;
    for (size_t i=0u;i<ALLOCATION_TEST_BLOCKS;++i) {
        if (probe->memory->blocks[i].data==bytes && probe->memory->blocks[i].bytes==length+1u) {
            probe->selected=bytes[length]==0u && probe->memory->live==probe->baseline_live+1u;
            break;
        }
    }
    if (length>=sizeof(probe->bytes)) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes,bytes,length); probe->bytes[length]='\0'; probe->length=length;
    return probe->status;
}
static void color_storage_before(color_storage_probe *probe) {
    probe->baseline=probe->memory->used; probe->baseline_live=probe->memory->live;
    memcpy(&probe->before,&probe->terminal->screen.dynamic_colors,sizeof(probe->before));
    probe->generation=probe->terminal->screen.generation;
    for (size_t i=0u;i<probe->terminal->screen.dirty_word_count;++i) probe->terminal->screen.dirty_words[i]=0u;
}
suite("color reply selected storage and atomic commit") {
    static cleartty_terminal terminal;
    static allocation_probe memory;
    static color_storage_probe output;
    static tstr command;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(cleartty_terminal_init_with_history(allocator,&terminal,2u,2u,0u),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        output=(color_storage_probe){.memory=&memory,.terminal=&terminal,.status=CLEARTTY_OK}; color_storage_before(&output);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,&output,color_storage_reply),CLEARTTY_OK);
    }
    after_each() {
        tstr_free(command); command=NULL;
        cleartty_terminal_destroy(&terminal); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned bel=0u;bel<2u;++bel) {
    it("uses one exact selected reply and preserves ordered intermediate colors until the sink accepts bel=%u",bel) {
        const char *end=bel?"\x07":"\x1b\\";
        command=tstr_format("\x1b]4;1;#123456;1;?;1;#abcdef;1;?{}",end); check_not_null(command);
        check_equal(color_feed(&terminal,command),CLEARTTY_OK);
        const char *expected=bel?"\x1b]4;1;rgb:1212/3434/5656\x07\x1b]4;1;rgb:abab/cdcd/efef\x07":
            "\x1b]4;1;rgb:1212/3434/5656\x1b\\\x1b]4;1;rgb:abab/cdcd/efef\x1b\\";
        check_equal(output.bytes,expected); check_equal(output.calls,(size_t)1u); check_equal(output.charge,strlen(expected)+1u);
        check_true(output.selected); check_true(output.uncommitted); check_equal(memory.used,output.baseline);
        check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0xabcdefff));
        check_equal(terminal.screen.dynamic_colors.palette_overrides[0],UINT64_C(2));
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates selected color-reply refusal before callback or candidate commit capacity=%u",capacity) {
        size_t calls=memory.calls; memory.fail_at=calls+1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(color_feed(&terminal,"\x1b]4;1;#123456;1;?;1;#abcdef;1;?\x1b\\"),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,calls+1u); check_equal(memory.used,output.baseline); check_equal(memory.live,output.baseline_live);
        check_equal(output.calls,(size_t)0u); check_equal(memcmp(&terminal.screen.dynamic_colors,&output.before,sizeof(output.before)),0);
        check_equal(terminal.screen.generation,output.generation); check_equal(terminal.screen.dirty_words[0],UINT64_C(0));
    }
    }
    for (unsigned failure=0u;failure<3u;++failure) {
    it("retires a refused reply while preserving old colors and damage failure=%u",failure) {
        const cleartty_status errors[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_IO_ERROR}; output.status=errors[failure];
        check_equal(color_feed(&terminal,"\x1b]4;1;#123456;1;?\x1b\\"),output.status);
        check_equal(output.calls,(size_t)1u); check_true(output.selected); check_true(output.uncommitted);
        check_equal(memory.used,output.baseline); check_equal(memory.live,output.baseline_live);
        check_equal(memcmp(&terminal.screen.dynamic_colors,&output.before,sizeof(output.before)),0);
        check_equal(terminal.screen.generation,output.generation); check_equal(terminal.screen.dirty_words[0],UINT64_C(0));
    }
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("admits precisely the live reply and terminator extent fits=%u",fits) {
        const char expected[]="\x1b]4;1;rgb:1212/3434/5656\x1b\\";
        memory.peak=memory.used; memory.limit=output.baseline+sizeof(expected)-(fits?0u:1u);
        check_equal(color_feed(&terminal,"\x1b]4;1;#123456;1;?\x1b\\"),fits?CLEARTTY_OK:CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(output.calls,fits?(size_t)1u:(size_t)0u); check_equal(memory.used,output.baseline);
        if (fits) { check_equal(memory.peak,output.baseline+sizeof(expected)); check_true(output.selected); check_equal(output.bytes,expected); }
        else check_equal(memcmp(&terminal.screen.dynamic_colors,&output.before,sizeof(output.before)),0);
    }
    }
    it("does not allocate a reply without a sink while committing valid assignments") {
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,NULL,NULL),CLEARTTY_OK);
        size_t calls=memory.calls; memory.fail_at=calls+1u;
        check_equal(color_feed(&terminal,"\x1b]4;1;#123456;1;?\x07"),CLEARTTY_OK);
        check_equal(memory.calls,calls); check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0x123456ff));
    }
    for (unsigned bel=0u;bel<2u;++bel) {
    it("admits all256 maximum-length query frames as one ordered packet bel=%u",bel) {
        check_equal(color_feed(&terminal,"\x1b]4;255;#ffffff\x07"),CLEARTTY_OK); color_storage_before(&output);
        command=tstr_dup("\x1b]4"); check_not_null(command);
        for (size_t i=0u;i<256u;++i) { tstr next=tstr_cat(command,";255;?"); check_not_null(next); command=next; }
        tstr next=tstr_cat(command,bel?"\x07":"\x1b\\"); check_not_null(next); command=next;
        check_equal(color_feed(&terminal,command),CLEARTTY_OK);
        const char *frame=bel?"\x1b]4;255;rgb:ffff/ffff/ffff\x07":"\x1b]4;255;rgb:ffff/ffff/ffff\x1b\\";
        size_t length=strlen(frame); check_equal(output.length,length*256u); check_equal(output.calls,(size_t)1u);
        for (size_t i=0u;i<256u;++i) check_equal(output.bytes+i*length,frame,length);
        check_equal(output.charge,output.length+1u); check_true(output.selected); check_true(output.uncommitted);
        check_equal(memory.used,output.baseline);
    }
    }
    it("refuses a257-operation color batch before reply allocation or mutation") {
        command=tstr_dup("\x1b]4"); check_not_null(command);
        for (size_t i=0u;i<257u;++i) { tstr next=tstr_cat(command,";255;?"); check_not_null(next); command=next; }
        tstr next=tstr_cat(command,"\x07"); check_not_null(next); command=next;
        size_t calls=memory.calls;
        check_equal(color_feed(&terminal,command),CLEARTTY_CAPACITY_EXCEEDED); check_equal(memory.calls,calls); check_equal(output.calls,(size_t)0u);
        check_equal(memcmp(&terminal.screen.dynamic_colors,&output.before,sizeof(output.before)),0);
    }
}
