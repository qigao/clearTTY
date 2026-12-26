#include <cleartty/vt_parser.h>
#include "screen_internal.h"
#include "image_internal.h"
#include "grapheme_internal.h"
#include "osc52_internal.h"
#include "colors_internal.h"
#include "hyperlink_internal.h"
#include "../common/kitty_osc.h"

#include <stdbool.h>
#include <limits.h>
#include <string.h>
#include <core/fmt.h>
#include <core/vstr.h>

static unsigned csi_param(const cleartty_vt_parser *parser, size_t index,
                          unsigned default_value, bool zero_is_default) {
    unsigned value;
    if (index >= parser->param_count) return default_value;
    value = parser->params[index];
    return zero_is_default && value == 0u ? default_value : value;
}

static void csi_finish_param(cleartty_vt_parser *parser) {
    if (parser->param_count < 16u) {
        if (!parser->have_param) parser->missing_mask |= (uint16_t)(1u << parser->param_count);
        parser->params[parser->param_count++] = parser->have_param ? parser->current_param : 0u;
    } else parser->csi_invalid = true;
    parser->current_param = 0u;
    parser->have_param = 0;
}

static uint32_t pack_opaque_rgb(unsigned red, unsigned green, unsigned blue) {
    return ((uint32_t)red << 24u) | ((uint32_t)green << 16u) | ((uint32_t)blue << 8u) | 255u;
}

static uint32_t indexed_color(const cleartty_screen *screen, unsigned index) {
    return screen->dynamic_colors.palette[index];
}
static void sgr_set_color(cleartty_cell *cell, bool background, uint32_t rgba, unsigned origin) {
    unsigned mask = background ? CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT : CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT;
    unsigned indexed = background ? CLEARTTY_CELL_BG_INDEXED : CLEARTTY_CELL_FG_INDEXED;
    unsigned initial = background ? CLEARTTY_CELL_BG_DEFAULT : CLEARTTY_CELL_FG_DEFAULT;
    uint32_t word = origin < CLEARTTY_PALETTE_SIZE ? origin : origin == CLEARTTY_COLOR_DEFAULT ? 0u : rgba;
    cell->flags = (uint8_t)((cell->flags & ~mask) | (origin < CLEARTTY_PALETTE_SIZE ? indexed : origin == CLEARTTY_COLOR_DEFAULT ? initial : 0u));
    if (background) cell->background = word; else cell->foreground = word;
}

static bool csi_has_subparam(const cleartty_vt_parser *parser, size_t index) {
    return index < parser->param_count && (parser->subparam_mask & (1u << index)) != 0u;
}

/* Consume one complete extended color. Nothing is committed on malformed
 * input, so RGB components cannot leak into unrelated SGR attributes. */
static bool sgr_color(const cleartty_vt_parser *parser, size_t first, size_t end,
                           size_t *out_next, uint32_t *out_color) {
    size_t next, rgb;
    unsigned mode;
    bool colon = end != first + 1u;
    if (first + 1u >= parser->param_count ||
        (parser->missing_mask & (1u << (first + 1u))) != 0u) return false;
    mode = parser->params[first + 1u];
    if (mode == 5u) {
        next = first + 3u;
        rgb = first + 2u;
    } else if (mode == 2u) {
        next = first + (colon && end - first == 6u ? 6u : 5u);
        rgb = next - 3u;
    } else return false;
    if (next > parser->param_count || (colon ? next != end : csi_has_subparam(parser, next))) return false;
    if (!colon) {
        size_t index;
        for (index = first + 1u; index < next; ++index)
            if (csi_has_subparam(parser, index)) return false;
    }
    if ((parser->missing_mask & (1u << rgb)) != 0u || parser->params[rgb] > 255u) return false;
    if (mode == 5u) *out_color = indexed_color(parser->screen, parser->params[rgb]);
    else {
        if ((parser->missing_mask & ((1u << (rgb + 1u)) | (1u << (rgb + 2u)))) != 0u ||
            parser->params[rgb + 1u] > 255u || parser->params[rgb + 2u] > 255u) return false;
        *out_color = pack_opaque_rgb(parser->params[rgb], parser->params[rgb + 1u], parser->params[rgb + 2u]);
    }
    *out_next = next;
    return true;
}

static void sgr_reset(const cleartty_screen *screen, cleartty_cell *cell, cleartty_grapheme_metadata *metadata) {
    sgr_set_color(cell, false, 0u, CLEARTTY_COLOR_DEFAULT);
    sgr_set_color(cell, true, 0u, CLEARTTY_COLOR_DEFAULT);
    (void)screen;
    cell->attrs = 0u;
    cell->codepoint = ' ';
    *metadata = (cleartty_grapheme_metadata){CLEARTTY_COLOR_DEFAULT, 0u, CLEARTTY_COLOR_DIRECT, 0u};
}

static void csi_sgr(cleartty_vt_parser *parser) {
    size_t index = 0u;
    cleartty_cell candidate = parser->screen->current;
    cleartty_grapheme_metadata metadata = parser->screen->color_metadata;
    if (parser->param_count == 0u) sgr_reset(parser->screen, &candidate, &metadata);
    while (index < parser->param_count) {
        const unsigned value = parser->params[index];
        size_t end = index + 1u;
        while (csi_has_subparam(parser, end)) ++end;
        if (value == 38u || value == 48u || value == 58u) {
            uint32_t color;
            if (!sgr_color(parser, index, end, &end, &color)) return;
            uint32_t palette = parser->params[index + 1u] == 5u ? parser->params[end - 1u] : CLEARTTY_COLOR_DIRECT;
            if (value == 38u) { sgr_set_color(&candidate, false, color, palette); metadata.foreground_index = palette; }
            else if (value == 58u) { metadata.underline_color = color; metadata.underline_index = palette; }
            else { sgr_set_color(&candidate, true, color, palette); candidate.attrs |= CLEARTTY_ATTR_BACKGROUND_SET; }
        } else if (value == 4u) {
            unsigned style = 1u;
            if (end != index+1u) {
                if (end != index+2u || (parser->missing_mask & (1u << (index+1u))) != 0u) return;
                style = parser->params[index+1u];
            }
            if (style > 5u) return;
            metadata.attributes &= ~(uint32_t)CLEARTTY_TEXT_UNDERLINE_MASK;
            if (style == 0u) candidate.attrs &= (uint16_t)~CLEARTTY_ATTR_UNDERLINE;
            else {
                candidate.attrs |= CLEARTTY_ATTR_UNDERLINE;
                metadata.attributes |= (style-1u) << CLEARTTY_TEXT_UNDERLINE_SHIFT;
            }
        } else if (end == index + 1u) {
            if (value == 0u) sgr_reset(parser->screen, &candidate, &metadata);
            else if (value == 1u) candidate.attrs |= CLEARTTY_ATTR_BOLD;
            else if (value == 2u) metadata.attributes |= CLEARTTY_TEXT_FAINT;
            else if (value == 3u) metadata.attributes |= CLEARTTY_TEXT_ITALIC;
            else if (value == 9u) metadata.attributes |= CLEARTTY_TEXT_STRIKETHROUGH;
            else if (value == 7u) candidate.attrs |= CLEARTTY_ATTR_INVERSE;
            else if (value == 21u) {
                candidate.attrs |= CLEARTTY_ATTR_UNDERLINE;
                metadata.attributes = (metadata.attributes & ~(uint32_t)CLEARTTY_TEXT_UNDERLINE_MASK) | (1u << CLEARTTY_TEXT_UNDERLINE_SHIFT);
            }
            else if (value == 23u) metadata.attributes &= ~(uint32_t)CLEARTTY_TEXT_ITALIC;
            else if (value == 24u) { candidate.attrs &= (uint16_t)~CLEARTTY_ATTR_UNDERLINE; metadata.attributes &= ~(uint32_t)CLEARTTY_TEXT_UNDERLINE_MASK; }
            else if (value == 22u) { candidate.attrs &= (uint16_t)~CLEARTTY_ATTR_BOLD; metadata.attributes &= ~(uint32_t)CLEARTTY_TEXT_FAINT; }
            else if (value == 29u) metadata.attributes &= ~(uint32_t)CLEARTTY_TEXT_STRIKETHROUGH;
            else if (value == 27u) candidate.attrs &= (uint16_t)~CLEARTTY_ATTR_INVERSE;
            else if (value >= 30u && value <= 37u) { sgr_set_color(&candidate, false, 0u, value - 30u); metadata.foreground_index = value - 30u; }
            else if (value == 39u) { sgr_set_color(&candidate, false, 0u, CLEARTTY_COLOR_DEFAULT); metadata.foreground_index = CLEARTTY_COLOR_DEFAULT; }
            else if (value == 59u) { metadata.underline_color = 0u; metadata.underline_index = CLEARTTY_COLOR_DIRECT; }
            else if (value >= 40u && value <= 47u) { sgr_set_color(&candidate, true, 0u, value - 40u); candidate.attrs |= CLEARTTY_ATTR_BACKGROUND_SET; }
            else if (value == 49u) { sgr_set_color(&candidate, true, 0u, CLEARTTY_COLOR_DEFAULT); candidate.attrs &= (uint16_t)~CLEARTTY_ATTR_BACKGROUND_SET; }
            else if (value >= 90u && value <= 97u) { sgr_set_color(&candidate, false, 0u, value - 90u + 8u); metadata.foreground_index = value - 90u + 8u; }
            else if (value >= 100u && value <= 107u) { sgr_set_color(&candidate, true, 0u, value - 100u + 8u); candidate.attrs |= CLEARTTY_ATTR_BACKGROUND_SET; }
        }
        index = end;
    }
    {
        uint32_t blank = ' ';
        cleartty_grapheme_metadata blank_metadata = {CLEARTTY_COLOR_DIRECT, metadata.underline_color, metadata.underline_index, metadata.attributes};
        parser->reply_status = grapheme_intern_metadata(parser->screen, &blank, 1u, &blank_metadata, &candidate.codepoint);
        if (parser->reply_status != CLEARTTY_OK) return;
    }
    parser->screen->current = candidate;
    parser->screen->color_metadata = metadata;
}

static void csi_position(cleartty_screen *screen, unsigned row, unsigned col) {
    if (screen->origin_mode) {
        uint32_t height = screen->scroll_bottom - screen->scroll_top + 1u;
        row = row >= height ? screen->scroll_bottom : screen->scroll_top + row;
    }
    cleartty_screen_set_cursor(screen, row, col);
}

static void csi_modes(cleartty_vt_parser *parser, bool enabled) {
    size_t index;
    cleartty_screen *screen = parser->screen;
    for (index = 0u; index < parser->param_count; ++index) {
        unsigned mode = parser->params[index];
        if (parser->csi_leader == 0u) {
            if (mode == 4u) screen->insert_mode = enabled;
        } else if (mode == 1u) screen->input_modes.application_cursor = enabled;
        else if (mode == 66u) screen->input_modes.application_keypad = enabled;
        else if (mode == 2004u) screen->input_modes.bracketed_paste = enabled;
        else if (mode == 2026u) {
            parser->reply_status = cleartty_screen_set_synchronized_output(screen,enabled);
            if (parser->reply_status != CLEARTTY_OK) return;
        }
        else if (mode == CLEARTTY_MOUSE_X10 || mode == CLEARTTY_MOUSE_NORMAL ||
                 mode == CLEARTTY_MOUSE_BUTTON || mode == CLEARTTY_MOUSE_ANY) {
            if (enabled) screen->input_modes.mouse_tracking = (uint16_t)mode;
            else if (screen->input_modes.mouse_tracking == mode)
                screen->input_modes.mouse_tracking = CLEARTTY_MOUSE_OFF;
        }
        else if (mode == 1005u) screen->input_modes.mouse_utf8 = enabled;
        else if (mode == 1006u) screen->input_modes.mouse_sgr = enabled;
        else if (mode == 1004u) screen->input_modes.focus_events = enabled;
        else if (mode == 6u) cleartty_screen_set_origin(screen, enabled);
        else if (mode == 7u) {
            screen->auto_wrap = enabled;
            if (screen->cursor_col == screen->cols) --screen->cursor_col;
        } else if (mode == 25u) screen->cursor_visible = enabled;
        else if (mode == 12u) {
            unsigned style = (unsigned)screen->cursor_style;
            screen->cursor_style = (cleartty_cursor_style)(enabled ? ((style - 1u) | 1u) : ((style + 1u) & ~1u));
        }
        else cleartty_screen_buffer_mode(screen, mode, enabled);
    }
}

static void send_vt_reply(cleartty_vt_parser *parser, const char *bytes, size_t length) {
    if (parser->reply != NULL && parser->reply_status == CLEARTTY_OK)
        parser->reply_status = parser->reply(parser->reply_context, (const uint8_t *)bytes, length);
}

static void primary_attributes(cleartty_vt_parser *parser) {
    /* VT100 identity with no optional features advertised. */
    static const char reply[] = "\x1b[?1;0c";
    send_vt_reply(parser, reply, sizeof(reply) - 1u);
}

static void reply_to_csi_query(cleartty_vt_parser *parser, uint8_t final_byte) {
    unsigned request = csi_param(parser, 0u, 0u, false);
    if (parser->param_count > 1u) return;
    if (final_byte == 'c') {
        if (parser->csi_leader == 0u && request == 0u) primary_attributes(parser);
    } else if (parser->csi_leader == 0u && request == 5u) {
        static const char reply[] = "\x1b[0n";
        send_vt_reply(parser, reply, sizeof(reply) - 1u);
    } else if (request == 6u) {
        char reply[32];
        cleartty_screen *screen = parser->screen;
        uint32_t row = screen->cursor_row + 1u;
        uint32_t col = screen->cursor_col < screen->cols ? screen->cursor_col + 1u : screen->cols;
        int length;
        if (screen->origin_mode)
            row = screen->cursor_row >= screen->scroll_top ? screen->cursor_row - screen->scroll_top + 1u : 1u;
        length = fmt(reply, sizeof(reply), "\x1b[{}{};{}R", (parser->csi_leader == '?') ? "?" : "", row, col);
        if (length <= 0 || (size_t)length >= sizeof(reply)) parser->reply_status = CLEARTTY_CAPACITY_EXCEEDED;
        else send_vt_reply(parser, reply, (size_t)length);
    }
}

static unsigned mode_state(const cleartty_screen *screen, unsigned mode, bool private_mode) {
    bool enabled;
    if (!private_mode) {
        if (mode != 4u) return 0u;
        enabled = screen->insert_mode;
    } else {
        switch (mode) {
        case 1u: enabled = screen->input_modes.application_cursor; break;
        case 6u: enabled = screen->origin_mode; break;
        case 7u: enabled = screen->auto_wrap; break;
        case 12u: enabled = ((unsigned)screen->cursor_style & 1u) != 0u; break;
        case 25u: enabled = screen->cursor_visible; break;
        case 47u:
        case 1047u:
        case 1049u: enabled = screen->alternate_active; break;
        case 66u: enabled = screen->input_modes.application_keypad; break;
        case 2004u: enabled = screen->input_modes.bracketed_paste; break;
        case 2026u: enabled = cleartty_screen_synchronized_output(screen); break;
        case CLEARTTY_MOUSE_X10:
        case CLEARTTY_MOUSE_NORMAL:
        case CLEARTTY_MOUSE_BUTTON:
        case CLEARTTY_MOUSE_ANY: enabled = screen->input_modes.mouse_tracking == mode; break;
        case 1005u: enabled = screen->input_modes.mouse_utf8; break;
        case 1006u: enabled = screen->input_modes.mouse_sgr; break;
        case 1004u: enabled = screen->input_modes.focus_events; break;
        /* 1048 is a save/restore action; no persistent mode is tracked. */
        default: return 0u;
        }
    }
    return enabled ? 1u : 2u;
}

static void query_mode(cleartty_vt_parser *parser) {
    char reply[32];
    unsigned mode, state;
    int length;
    /* DECRQM requests one explicit mode, never a list or colon group. */
    if (parser->param_count != 1u || parser->missing_mask != 0u || parser->subparam_mask != 0u)
        return;
    mode = parser->params[0];
    state = mode_state(parser->screen, mode, (parser->csi_leader == '?'));
    length = fmt(reply, sizeof(reply), "\x1b[{}{};{}$y", (parser->csi_leader == '?') ? "?" : "", mode, state);
    if (length <= 0 || (size_t)length >= sizeof(reply)) parser->reply_status = CLEARTTY_CAPACITY_EXCEEDED;
    else send_vt_reply(parser, reply, (size_t)length);
}

static void csi_keyboard(cleartty_vt_parser *parser) {
    if (!parser->keyboard_available || parser->csi_intermediate != 0u || parser->subparam_mask != 0u) return;
    cleartty_screen *screen = parser->screen;
    cleartty_vt_input_modes snapshot;
    parser->reply_status = cleartty_screen_input_modes(screen,&snapshot);
    if (parser->reply_status != CLEARTTY_OK) return;
    cleartty_keyboard_stack *stack = &screen->_keyboard[screen->alternate_active ? 1u : 0u];
    if (parser->csi_leader == '?') {
        if (parser->param_count != 0u) return;
        char bytes[16];
        int length = fmt(bytes,sizeof(bytes),"\x1b[?{}u",(unsigned)snapshot.keyboard_flags);
        if (length <= 0 || (size_t)length >= sizeof(bytes)) { parser->reply_status = CLEARTTY_DEPENDENCY_ERROR; return; }
        parser->reply_status = parser->reply(parser->reply_context,(const uint8_t *)bytes,(size_t)length);
        return;
    }
    uint32_t value = csi_param(parser,0u,parser->csi_leader == '<' ? 1u : 0u,false);
    if (parser->param_count != 0u && (parser->missing_mask & 1u) != 0u)
        value = parser->csi_leader == '<' ? 1u : 0u;
    if (parser->csi_leader == '<') {
        if (parser->param_count > 1u) return;
        parser->reply_status = cleartty_keyboard_pop(stack,value);
    } else {
        if ((value & ~(uint32_t)CLEARTTY_KBD_FLAGS) != 0u) return;
        if (parser->csi_leader == '>') {
            if (parser->param_count > 1u) return;
            parser->reply_status = cleartty_keyboard_push(stack,value);
        } else if (parser->csi_leader == '=') {
            if (parser->param_count > 2u) return;
            unsigned mode = parser->param_count < 2u || (parser->missing_mask & 2u) != 0u ? 1u : parser->params[1];
            if (mode < 1u || mode > 3u) return;
            parser->reply_status = cleartty_keyboard_set(stack,value,mode);
        }
    }
    if (parser->reply_status == CLEARTTY_OK)
        parser->reply_status = cleartty_keyboard_current(stack,&screen->input_modes.keyboard_flags);
}

static void csi_dispatch(cleartty_vt_parser *parser, uint8_t final_byte) {
    unsigned amount;
    int delta;
    if (parser->have_param || parser->param_count != 0u) csi_finish_param(parser);
    if (parser->csi_invalid) return;
    if (parser->csi_leader != 0u && final_byte == 'u') { csi_keyboard(parser); return; }
    if (parser->csi_leader != 0u && parser->csi_leader != '?') return;
    if (parser->csi_intermediate != 0u) {
        if (parser->csi_intermediate == '!' && final_byte == 'p' &&
            parser->param_count == 0u && parser->csi_leader == 0u)
            cleartty_screen_soft_reset(parser->screen);
        else if (parser->csi_intermediate == '$' && final_byte == 'p') query_mode(parser);
        else if (parser->csi_intermediate == ' ' && final_byte == 'q' &&
            parser->csi_leader == 0u && parser->param_count <= 1u && parser->subparam_mask == 0u) {
            unsigned style = csi_param(parser, 0u, 0u, false);
            if (style <= 6u) parser->screen->cursor_style =
                (cleartty_cursor_style)(style == 0u ? 1u : style);
            else if (style == 7u) parser->screen->cursor_style = CLEARTTY_CURSOR_STEADY_UNDERLINE;
        }
        return;
    }
    if (parser->subparam_mask != 0u && (final_byte != 'm' || (parser->csi_leader == '?'))) return;
    if (final_byte == 'n' || final_byte == 'c') { reply_to_csi_query(parser, final_byte); return; }
    amount = csi_param(parser, 0u, 1u, true);
    delta = amount > INT_MAX ? INT_MAX : (int)amount;
    if (final_byte == 'h' || final_byte == 'l') {
        csi_modes(parser, final_byte == 'h');
        return;
    }
    if (parser->csi_leader == '?') {
        return;
    }
    switch (final_byte) {
    case 'I':
    case 'Z':
        if (parser->param_count <= 1u)
            cleartty_screen_tabs(parser->screen, amount, final_byte == 'Z');
        break;
    case 'g':
        if (parser->param_count <= 1u)
            cleartty_screen_clear_tabs(parser->screen, csi_param(parser, 0u, 0u, false));
        break;
    case 'A': cleartty_screen_move_cursor(parser->screen, -delta, 0); break;
    case 'e':
    case 'B': cleartty_screen_move_cursor(parser->screen, delta, 0); break;
    case 'a':
    case 'C': cleartty_screen_move_cursor(parser->screen, 0, delta); break;
    case 'D': cleartty_screen_move_cursor(parser->screen, 0, -delta); break;
    case 'E':
    case 'F':
        cleartty_screen_move_cursor(parser->screen, final_byte == 'E' ? delta : -delta, 0);
        cleartty_screen_carriage_return(parser->screen);
        break;
    case 'G':
    case '`': cleartty_screen_set_cursor(parser->screen, parser->screen->cursor_row, amount - 1u); break;
    case 'd': csi_position(parser->screen, amount - 1u, parser->screen->cursor_col); break;
    case 'H':
    case 'f':
        csi_position(parser->screen,
            csi_param(parser, 0u, 1u, true) - 1u,
            csi_param(parser, 1u, 1u, true) - 1u);
        break;
    case 'J': cleartty_screen_erase_display(parser->screen, csi_param(parser, 0u, 0u, false)); break;
    case 'K': cleartty_screen_erase_line(parser->screen, csi_param(parser, 0u, 0u, false)); break;
    case 'm': csi_sgr(parser); break;
    case 't':
        if (parser->param_count <= 1u && parser->csi_leader == 0u &&
            parser->screen->cell_width != 0u && parser->screen->cell_height != 0u) {
            char response[48];
            uint32_t request = csi_param(parser, 0u, 0u, false);
            uint32_t height = parser->screen->cell_height, width = parser->screen->cell_width;
            if (request == 14u || request == 16u) {
                if (request == 14u) { height *= parser->screen->rows; width *= parser->screen->cols; }
                int length = fmt(response, sizeof(response), "\x1b[{};{};{}t", request == 14u ? 4u : 6u, height, width);
                if (length <= 0 || (size_t)length >= sizeof(response)) parser->reply_status = CLEARTTY_CAPACITY_EXCEEDED;
                else send_vt_reply(parser, response, (size_t)length);
            }
        }
        break;
    case 'S': cleartty_screen_scroll_up(parser->screen, amount); break;
    case 'T': cleartty_screen_scroll_down(parser->screen, amount); break;
    case 'L': cleartty_screen_insert_lines(parser->screen, amount); break;
    case 'M': cleartty_screen_delete_lines(parser->screen, amount); break;
    case '@': cleartty_screen_insert_chars(parser->screen, amount); break;
    case 'P': cleartty_screen_delete_chars(parser->screen, amount); break;
    case 'X': cleartty_screen_erase_chars(parser->screen, amount); break;
    case 'r':
        if (parser->param_count <= 2u)
            cleartty_screen_set_margins(parser->screen, amount - 1u,
                csi_param(parser, 1u, parser->screen->rows, true) - 1u);
        break;
    case 's': if (parser->param_count == 0u) cleartty_screen_save_cursor(parser->screen); break;
    case 'u': if (parser->param_count == 0u) cleartty_screen_restore_cursor(parser->screen); break;
    default: break;
    }
}

cleartty_status cleartty_vt_parser_init(cleartty_vt_parser *parser, cleartty_screen *screen) {
    if (parser == NULL || screen == NULL || screen->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *parser = (cleartty_vt_parser){0};
    parser->screen = screen;
    return CLEARTTY_OK;
}

void cleartty_vt_parser_reset(cleartty_vt_parser *parser) {
    cleartty_screen *screen;
    void *context;
    cleartty_vt_reply_fn reply;
    void *title_context;
    cleartty_vt_title_fn title;
    void *source_context;
    cleartty_image_read_fn reader;
    if (parser == NULL || parser->feeding) return;
    if (parser->screen != NULL) images_cancel(parser->screen->images);
    screen = parser->screen;
    context = parser->reply_context;
    reply = parser->reply;
    title_context = parser->title_context;
    title = parser->title;
    source_context = parser->image_source_context; reader = parser->image_source;
    void *clipboard_context = parser->clipboard_context;
    cleartty_vt_clipboard_fn clipboard = parser->clipboard;
    unsigned permissions = parser->clipboard_permissions;
    bool keyboard_available = parser->keyboard_available;
    void *notification_context=parser->notification_context;
    cleartty_vt_notification_fn notification=parser->notification;
    cleartty_notification_policy notification_policy=parser->notification_policy;
    *parser = (cleartty_vt_parser){0};
    parser->screen = screen;
    parser->reply_context = context;
    parser->reply = reply;
    parser->title_context = title_context;
    parser->title = title;
    parser->image_source_context = source_context; parser->image_source = reader;
    parser->clipboard_context = clipboard_context; parser->clipboard = clipboard;
    parser->clipboard_permissions = permissions;
    parser->keyboard_available = keyboard_available;
    parser->notification_context=notification_context; parser->notification=notification;
    parser->notification_policy=notification_policy;
}

cleartty_status cleartty_vt_parser_set_notification(cleartty_vt_parser *parser,cleartty_notification_policy policy,
    void *context,cleartty_vt_notification_fn sink) {
    if (parser==NULL || parser->screen==NULL || !cleartty_notification_policy_valid(&policy) ||
        (sink==NULL && (context!=NULL || policy.desktop || policy.command_finished!=CLEARTTY_NOTIFICATION_NEVER))) return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding) return CLEARTTY_INVALID_STATE;
    parser->notification_policy=policy; parser->notification_context=context; parser->notification=sink;
    parser->command_running[0]=parser->command_running[1]=false;
    return CLEARTTY_OK;
}

cleartty_status cleartty_vt_parser_set_clipboard(cleartty_vt_parser *parser, unsigned permissions,
    void *context, cleartty_vt_clipboard_fn sink) {
    if (parser == NULL || parser->screen == NULL || (permissions & ~(unsigned)(CLEARTTY_OSC52_READ|CLEARTTY_OSC52_WRITE)) != 0u ||
        (sink == NULL && context != NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding) return CLEARTTY_INVALID_STATE;
    parser->clipboard_context = context; parser->clipboard = sink; parser->clipboard_permissions = permissions;
    return CLEARTTY_OK;
}

cleartty_status cleartty_vt_parser_set_reply(cleartty_vt_parser *parser, void *context, cleartty_vt_reply_fn reply) {
    if (parser == NULL || parser->screen == NULL || (reply == NULL && context != NULL))
        return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding) return CLEARTTY_INVALID_STATE;
    if (parser->keyboard_available && reply == NULL) return CLEARTTY_INVALID_STATE;
    parser->reply_context = context;
    parser->reply = reply;
    return CLEARTTY_OK;
}

cleartty_status cleartty_vt_parser_enable_keyboard(cleartty_vt_parser *parser) {
    if (parser == NULL || parser->screen == NULL || parser->screen->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding || parser->reply == NULL) return CLEARTTY_INVALID_STATE;
    parser->keyboard_available = true;
    return CLEARTTY_OK;
}

cleartty_status cleartty_vt_parser_set_title(cleartty_vt_parser *parser, void *context, cleartty_vt_title_fn title) {
    if (parser == NULL || parser->screen == NULL || (title == NULL && context != NULL))
        return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding) return CLEARTTY_INVALID_STATE;
    parser->title_context = context;
    parser->title = title;
    return CLEARTTY_OK;
}

cleartty_status cleartty_vt_parser_set_image_source(cleartty_vt_parser *parser, void *context, cleartty_image_read_fn reader) {
    if (parser == NULL || parser->screen == NULL || (reader == NULL && context != NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding) return CLEARTTY_INVALID_STATE;
    parser->image_source_context = context; parser->image_source = reader; return CLEARTTY_OK;
}

static bool is_kitty_osc(const cleartty_vt_parser *parser) {
    return parser->string_is_osc && parser->osc_length >= sizeof(KITTY_OSC_PREFIX)-1u &&
        memcmp(parser->osc_bytes,KITTY_OSC_PREFIX,sizeof(KITTY_OSC_PREFIX)-1u) == 0;
}

// OSC 9;9 carries a native Windows path, not a percent-encoded URI. Keep
// the same decoded form as OSC 7 so the most recent report wins.
static void osc_windows_directory(cleartty_screen *screen, const uint8_t *bytes, size_t length) {
    if (length >= 2 && bytes[0] == '"' && bytes[length - 1] == '"') {
        ++bytes;
        length -= 2;
    }
    if (length < 3 || length >= CLEARTTY_SHELL_PATH_MAX_BYTES || bytes[1] != ':' ||
        (bytes[2] != '\\' && bytes[2] != '/') ||
        !((bytes[0] >= 'A' && bytes[0] <= 'Z') || (bytes[0] >= 'a' && bytes[0] <= 'z'))) return;
    cleartty_shell_directory next = {.path_length = (uint16_t)(length + 1), .path = "/"};
    for (size_t i = 0; i < length; ++i)
        next.path[i + 1] = bytes[i] == '\\' ? '/' : (char)bytes[i];
    if (cleartty_shell_directory_valid(&next)) screen->shell_directory = next;
}

static void osc_finish(cleartty_vt_parser *parser, bool bel) {
    size_t index;
    const uint8_t *bytes = parser->osc_bytes;
    if (is_kitty_osc(parser)) {
        const size_t prefix = sizeof(KITTY_OSC_PREFIX)-1u;
        size_t length = parser->osc_length-prefix;
        if (parser->osc_invalid || length > sizeof(parser->image_command)) {
            images_cancel(parser->screen->images);
            parser->reply_status = length > sizeof(parser->image_command) ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA;
        } else {
            parser->reply_status = images_command(parser->screen,
                vstr_from_buf((const char *)bytes+prefix,length),NULL,NULL,
                parser->image_source_context,parser->image_source);
            if (parser->reply_status != CLEARTTY_OK) images_cancel(parser->screen->images);
        }
        return;
    }
    if (parser->string_is_osc && parser->osc_length >= 4u && memcmp(bytes,"9;9;",4u) == 0) {
        if (!parser->osc_invalid && parser->reply_status == CLEARTTY_OK)
            osc_windows_directory(parser->screen, bytes + 4, parser->osc_length - 4);
        return;
    }
    if (parser->string_is_osc && parser->osc_length >= 4u && memcmp(bytes,"9;4;",4u) == 0) {
        if (!parser->osc_invalid && parser->reply_status == CLEARTTY_OK) {
            cleartty_status status = cleartty_progress_parse(vstr_from_buf((const char *)bytes+4u,parser->osc_length-4u),
                &parser->screen->progress);
            if (status != CLEARTTY_INVALID_DATA) parser->reply_status = status;
        }
        return;
    }
    if (parser->string_is_osc && parser->osc_length >= 4u && memcmp(bytes,"133;",4u) == 0) {
        if (!parser->osc_invalid && parser->reply_status == CLEARTTY_OK) {
            unsigned bank=parser->screen->alternate_active?1u:0u;
            cleartty_shell_phase before=parser->screen->shell_state[bank].phase;
            cleartty_status status = screen_semantic_osc(parser->screen,
                vstr_from_buf((const char *)bytes+4u,parser->osc_length-4u));
            if (status==CLEARTTY_INVALID_DATA) return; /* Rejected protocol, not a sink failure. */
            if (status==CLEARTTY_OK && parser->osc_length>=5u) {
                char mark=(char)bytes[4];
                if (mark=='A') parser->command_running[bank]=false;
                else if (mark=='C') {
                    if (!parser->command_running[bank] || before!=CLEARTTY_SHELL_OUTPUT) parser->command_started_ms[bank]=parser->screen->clock_ms;
                    parser->command_running[bank]=true;
                } else if (mark=='D') {
                    bool running=parser->command_running[bank] && before==CLEARTTY_SHELL_OUTPUT;
                    parser->command_running[bank]=false;
                    if (running && parser->notification_policy.command_finished!=CLEARTTY_NOTIFICATION_NEVER) {
                        if (parser->screen->clock_ms<parser->command_started_ms[bank]) status=CLEARTTY_INVALID_STATE;
                        else {
                            uint64_t duration=parser->screen->clock_ms-parser->command_started_ms[bank];
                            if (duration>=parser->notification_policy.command_min_duration_ms) {
                                const cleartty_shell_state *state=&parser->screen->shell_state[bank]; cleartty_notification value;
                                status=cleartty_notification_command(&parser->notification_policy,duration,state->exit_known,state->exit_status,&value);
                                if (status==CLEARTTY_OK) status=parser->notification(parser->notification_context,&value);
                            }
                        }
                    }
                }
            }
            parser->reply_status = status;
        }
        return;
    }
    if (parser->string_is_osc && ((parser->osc_length>=2u && memcmp(bytes,"9;",2u)==0) ||
        (parser->osc_length>=4u && memcmp(bytes,"777;",4u)==0))) {
        if (!parser->osc_invalid && parser->reply_status==CLEARTTY_OK && parser->notification_policy.desktop) {
            cleartty_notification value;
            cleartty_status status=cleartty_notification_decode(vstr_from_buf((const char *)bytes,parser->osc_length),&value);
            if (status==CLEARTTY_OK) parser->reply_status=parser->notification(parser->notification_context,&value);
            else if (status!=CLEARTTY_INVALID_DATA) parser->reply_status=status;
        }
        return;
    }
    if (parser->string_is_osc && parser->osc_length >= 2u && bytes[0] == '7' && bytes[1] == ';') {
        if (!parser->osc_invalid && parser->reply_status == CLEARTTY_OK) {
            cleartty_status status = cleartty_shell_directory_parse(vstr_from_buf((const char *)bytes+2u,parser->osc_length-2u),
                &parser->screen->shell_directory);
            if (status != CLEARTTY_INVALID_DATA && status != CLEARTTY_CAPACITY_EXCEEDED) parser->reply_status = status;
        }
        return;
    }
    if (parser->string_is_osc && !parser->osc_invalid && parser->reply_status == CLEARTTY_OK) {
        parser->reply_status = osc_colors(parser,vstr_from_buf((const char *)bytes,parser->osc_length),bel);
        if (parser->reply_status != CLEARTTY_OK) return;
    }
    if (parser->string_is_osc && parser->osc_length >= 3u && memcmp(bytes,"52;",3u) == 0) {
        if (!parser->osc_invalid && parser->reply_status == CLEARTTY_OK)
            parser->reply_status = osc52_dispatch(parser->screen->_allocator,vstr_from_buf((const char *)bytes+3u,parser->osc_length-3u),
                parser->clipboard_permissions,parser->clipboard,parser->clipboard_context);
        return;
    }
    if (parser->string_is_osc && parser->osc_length >= 2u && bytes[0] == '8' && bytes[1] == ';') {
        size_t split = 2u;
        cleartty_status status = CLEARTTY_INVALID_DATA;
        bool rejected=true;
        while (split < parser->osc_length && bytes[split] != ';') ++split;
        if (!parser->osc_invalid && split < parser->osc_length && split - 2u <= CLEARTTY_LINK_MAX_PARAMS) {
            bool valid = vstr_utf8_valid(vstr_from_buf((const char *)bytes + 2u, split - 2u)) != 0;
            for (index = 2u; index < split; ++index)
                if (bytes[index] < 0x20u || bytes[index] == 0x7fu ||
                    (bytes[index] == 0xc2u && index + 1u < split &&
                     bytes[index + 1u] >= 0x80u && bytes[index + 1u] <= 0x9fu)) valid = false;
            if (valid) status = screen_admit_hyperlink(parser->screen,
                vstr_from_buf((const char *)bytes + split + 1u, parser->osc_length - split - 1u),&rejected);
        }
        if (rejected) {
            parser->screen->active_hyperlink = 0u;
            if (parser->screen->hyperlink_rejections != UINT64_MAX) ++parser->screen->hyperlink_rejections;
        } else if (status != CLEARTTY_OK) parser->reply_status = status;
        return;
    }
    if (!parser->string_is_osc || parser->osc_invalid || parser->osc_length < 2u ||
        (bytes[0] != '0' && bytes[0] != '2') || bytes[1] != ';' ||
        parser->osc_length - 2u > CLEARTTY_VT_MAX_TITLE_BYTES) return;
    if (!vstr_utf8_valid(vstr_from_buf((const char *)bytes + 2u, parser->osc_length - 2u))) return;
    /* C1 encoded as UTF-8 is valid text encoding, but not a display title. */
    for (index = 2u; index < parser->osc_length; ++index)
        if (bytes[index] < 0x20u || bytes[index] == 0x7fu ||
            (bytes[index] == 0xc2u && index + 1u < parser->osc_length &&
             bytes[index + 1u] >= 0x80u && bytes[index + 1u] <= 0x9fu)) return;
    if (parser->title != NULL && parser->reply_status == CLEARTTY_OK)
        parser->reply_status = parser->title(parser->title_context, bytes + 2u, parser->osc_length - 2u);
}

static void print_codepoint(cleartty_vt_parser *parser, uint32_t codepoint, bool legacy) {
    static const uint32_t dec_special[] = {
        0x0020u, 0x25c6u, 0x2592u, 0x2409u, 0x240cu, 0x240du, 0x240au, 0x00b0u,
        0x00b1u, 0x2424u, 0x240bu, 0x2518u, 0x2510u, 0x250cu, 0x2514u, 0x253cu,
        0x23bau, 0x23bbu, 0x2500u, 0x23bcu, 0x23bdu, 0x251cu, 0x2524u, 0x2534u,
        0x252cu, 0x2502u, 0x2264u, 0x2265u, 0x03c0u, 0x2260u, 0x00a3u, 0x00b7u
    };
    cleartty_charset_state *state = &parser->screen->charsets;
    uint8_t slot = state->single_shift < CLEARTTY_CHARSET_SLOTS ? state->single_shift : state->gl;
    uint8_t charset;
    if (parser->reply_status != CLEARTTY_OK) return;
    if (slot >= CLEARTTY_CHARSET_SLOTS || state->sets[slot] > CLEARTTY_CHARSET_UK) {
        parser->reply_status = CLEARTTY_INVALID_STATE;
        return;
    }
    charset = state->sets[slot];
    state->single_shift = CLEARTTY_CHARSET_NO_SINGLE_SHIFT;
    if (legacy) {
        if (charset == CLEARTTY_CHARSET_DEC_SPECIAL && codepoint >= 0x5fu && codepoint <= 0x7eu)
            codepoint = dec_special[codepoint - 0x5fu];
        else if (charset == CLEARTTY_CHARSET_UK && codepoint == '#') codepoint = 0x00a3u;
    }
    parser->reply_status = cleartty_screen_put(parser->screen, codepoint);
}

static void utf8_start(cleartty_vt_parser *parser, uint8_t byte) {
    if (byte >= 0xc2u && byte <= 0xdfu) {
        parser->utf8_codepoint = byte & 0x1fu; parser->utf8_remaining = 1u; parser->utf8_min = 0x80u;
    } else if ((byte & 0xf0u) == 0xe0u) {
        parser->utf8_codepoint = byte & 0x0fu; parser->utf8_remaining = 2u; parser->utf8_min = 0x800u;
    } else if (byte >= 0xf0u && byte <= 0xf4u) {
        parser->utf8_codepoint = byte & 0x07u; parser->utf8_remaining = 3u; parser->utf8_min = 0x10000u;
    } else parser->reply_status = CLEARTTY_INVALID_DATA;
}

static void ground_byte(cleartty_vt_parser *parser, uint8_t byte) {
    if (parser->utf8_remaining != 0u) {
        if ((byte & 0xc0u) != 0x80u) {
            parser->utf8_remaining = 0u;
            parser->reply_status = CLEARTTY_INVALID_DATA;
            return;
        }
        /* Reject an impossible prefix at the first known-invalid byte, even
         * when the rest of the stream has not arrived. */
        if ((parser->utf8_remaining == 2u && parser->utf8_min == 0x800u &&
             ((parser->utf8_codepoint == 0u && byte < 0xa0u) ||
              (parser->utf8_codepoint == 0xdu && byte >= 0xa0u))) ||
            (parser->utf8_remaining == 3u &&
             ((parser->utf8_codepoint == 0u && byte < 0x90u) ||
              (parser->utf8_codepoint == 4u && byte >= 0x90u)))) {
            parser->reply_status = CLEARTTY_INVALID_DATA;
            return;
        }
        parser->utf8_codepoint = (parser->utf8_codepoint << 6u) | (byte & 0x3fu);
        if (--parser->utf8_remaining == 0u) {
            const uint32_t cp = parser->utf8_codepoint;
            /* C1 controls have no supported UTF-8 dispatch and cannot be
             * stored as printable cells used by transcript and navigation. */
            if (cp < parser->utf8_min || cp > UINT32_C(0x10ffff) ||
                (cp >= UINT32_C(0xd800) && cp <= UINT32_C(0xdfff)) ||
                (cp >= UINT32_C(0x80) && cp <= UINT32_C(0x9f)))
                parser->reply_status = CLEARTTY_INVALID_DATA;
            else print_codepoint(parser, cp, false);
        }
        return;
    }
    if (byte == 0x1bu) parser->state = CLEARTTY_VT_ESCAPE;
    else if (byte == '\r') cleartty_screen_carriage_return(parser->screen);
    else if (byte == '\n' || byte == '\v' || byte == '\f') cleartty_screen_line_feed(parser->screen);
    else if (byte == '\b') cleartty_screen_backspace(parser->screen);
    else if (byte == '\t') cleartty_screen_tab(parser->screen);
    else if (byte == 0x0eu) parser->screen->charsets.gl = 1u;
    else if (byte == 0x0fu) parser->screen->charsets.gl = 0u;
    else if (byte >= 0x20u && byte <= 0x7eu) print_codepoint(parser, byte, true);
    else if (byte >= 0x80u) utf8_start(parser, byte);
}

cleartty_status cleartty_vt_parser_feed(cleartty_vt_parser *parser, const uint8_t *bytes, size_t length) {
    size_t index;
    if (parser == NULL || parser->screen == NULL || (length != 0u && bytes == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (parser->feeding) return CLEARTTY_INVALID_STATE;
    if (parser->state == CLEARTTY_VT_CHARSET && parser->charset_target >= CLEARTTY_CHARSET_SLOTS)
        return CLEARTTY_INVALID_STATE;
    if (parser->screen->charsets.gl >= CLEARTTY_CHARSET_SLOTS ||
        parser->screen->charsets.single_shift > CLEARTTY_CHARSET_NO_SINGLE_SHIFT) return CLEARTTY_INVALID_STATE;
    for (index = 0u; index < CLEARTTY_CHARSET_SLOTS; ++index)
        if (parser->screen->charsets.sets[index] > CLEARTTY_CHARSET_UK) return CLEARTTY_INVALID_STATE;
    parser->feeding = true;
    parser->reply_status = CLEARTTY_OK;
    for (index = 0u; index < length; ++index) {
        const uint8_t byte = bytes[index];
        if (parser->state == CLEARTTY_VT_GROUND) ground_byte(parser, byte);
        else if (parser->state == CLEARTTY_VT_APC_START) {
            parser->image_length = 0u;
            parser->state = byte == 'G' ? CLEARTTY_VT_KITTY : byte == 0x1bu ? CLEARTTY_VT_STRING_ESCAPE : CLEARTTY_VT_STRING;
        } else if (parser->state == CLEARTTY_VT_KITTY) {
            if (byte == 0x1bu) parser->state = CLEARTTY_VT_KITTY_ESCAPE;
            else if (byte == 0x18u || byte == 0x1au) {
                images_cancel(parser->screen->images); parser->state = CLEARTTY_VT_GROUND;
            } else if (parser->image_length == sizeof(parser->image_command)) parser->reply_status = CLEARTTY_CAPACITY_EXCEEDED;
            else parser->image_command[parser->image_length++] = byte;
        } else if (parser->state == CLEARTTY_VT_KITTY_ESCAPE) {
            parser->state = CLEARTTY_VT_GROUND;
            if (byte != '\\') parser->reply_status = CLEARTTY_INVALID_DATA;
            else parser->reply_status = images_command(parser->screen,
                vstr_from_buf((const char *)parser->image_command, parser->image_length),
                parser->reply_context, parser->reply, parser->image_source_context, parser->image_source);
        }
        else if (parser->state == CLEARTTY_VT_STRING) {
            if (byte == 0x1bu) parser->state = CLEARTTY_VT_STRING_ESCAPE;
            else if (byte == 0x07u && parser->string_is_osc) {
                parser->state = CLEARTTY_VT_GROUND;
                osc_finish(parser, true);
            } else if (byte == 0x18u || byte == 0x1au) {
                if (is_kitty_osc(parser)) images_cancel(parser->screen->images);
                parser->state = CLEARTTY_VT_GROUND;
            }
            else if (parser->string_is_osc && !parser->osc_invalid) {
                if (parser->osc_length == sizeof(parser->osc_bytes)) parser->osc_invalid = true;
                else parser->osc_bytes[parser->osc_length++] = byte;
            }
        } else if (parser->state == CLEARTTY_VT_STRING_ESCAPE) {
            if (byte == '\\') {
                parser->state = CLEARTTY_VT_GROUND;
                osc_finish(parser, false);
            } else if (byte == 0x18u || byte == 0x1au || (byte == 0x07u && parser->string_is_osc)) {
                if (is_kitty_osc(parser)) images_cancel(parser->screen->images);
                parser->state = CLEARTTY_VT_GROUND;
            } else {
                parser->osc_invalid = true;
                parser->state = byte == 0x1bu ? CLEARTTY_VT_STRING_ESCAPE : CLEARTTY_VT_STRING;
            }
        }
        else if (parser->state == CLEARTTY_VT_ESCAPE) {
            if (byte == '[') parser->state = CLEARTTY_VT_CSI;
            else if (byte == '_') { parser->state = CLEARTTY_VT_APC_START; parser->string_is_osc = false; }
            else if (byte == ']' || byte == 'P' || byte == '^') {
                parser->state = CLEARTTY_VT_STRING;
                parser->string_is_osc = byte == ']';
                parser->osc_length = 0u;
                parser->osc_invalid = false;
            } else if (byte >= '(' && byte <= '+') {
                parser->charset_target = (uint8_t)(byte - '(');
                parser->state = CLEARTTY_VT_CHARSET;
            } else if (byte >= 0x20u && byte <= 0x2fu) parser->state = CLEARTTY_VT_ESCAPE_IGNORE;
            else if (byte == 0x1bu) parser->state = CLEARTTY_VT_ESCAPE;
            else if (byte < 0x20u && byte != 0x18u && byte != 0x1au) ground_byte(parser, byte);
            else {
                parser->state = CLEARTTY_VT_GROUND;
                switch (byte) {
                case '7': cleartty_screen_save_cursor(parser->screen); break;
                case '8': cleartty_screen_restore_cursor(parser->screen); break;
                case '=': parser->screen->input_modes.application_keypad = true; break;
                case '>': parser->screen->input_modes.application_keypad = false; break;
                case 'Z': primary_attributes(parser); break;
                case 'N': parser->screen->charsets.single_shift = 2u; break;
                case 'O': parser->screen->charsets.single_shift = 3u; break;
                case 'n': parser->screen->charsets.gl = 2u; break;
                case 'o': parser->screen->charsets.gl = 3u; break;
                case 'D': cleartty_screen_line_feed(parser->screen); break;
                case 'H': cleartty_screen_set_tab(parser->screen); break;
                case 'E':
                    cleartty_screen_carriage_return(parser->screen);
                    cleartty_screen_line_feed(parser->screen);
                    break;
                case 'M': cleartty_screen_reverse_index(parser->screen); break;
                case 'c':
                    cleartty_screen_reset(parser->screen);
                    parser->command_running[0]=parser->command_running[1]=false;
                    break;
                default: break;
                }
            }
            parser->param_count = 0u; parser->current_param = 0u; parser->have_param = 0;
            parser->csi_leader = 0u;
            parser->csi_invalid = false;
            parser->csi_intermediate = 0u;
            parser->subparam_mask = parser->missing_mask = 0u;
        } else if (parser->state == CLEARTTY_VT_CHARSET) {
            if (byte == 0x1bu) parser->state = CLEARTTY_VT_ESCAPE;
            else if (byte == 0x18u || byte == 0x1au) parser->state = CLEARTTY_VT_GROUND;
            else if (byte < 0x20u) ground_byte(parser, byte);
            else if (byte >= 0x30u && byte <= 0x7eu) {
                uint8_t *charset = &parser->screen->charsets.sets[parser->charset_target];
                if (byte == '0') *charset = CLEARTTY_CHARSET_DEC_SPECIAL;
                else if (byte == 'B') *charset = CLEARTTY_CHARSET_ASCII;
                else if (byte == 'A') *charset = CLEARTTY_CHARSET_UK;
                parser->state = CLEARTTY_VT_GROUND;
            } else if (byte != 0x7fu) parser->state = CLEARTTY_VT_ESCAPE_IGNORE;
        } else if (parser->state == CLEARTTY_VT_ESCAPE_IGNORE) {
            if (byte == 0x1bu) parser->state = CLEARTTY_VT_ESCAPE;
            else if (byte == 0x18u || byte == 0x1au || (byte >= 0x30u && byte <= 0x7eu))
                parser->state = CLEARTTY_VT_GROUND;
            else if (byte < 0x20u) ground_byte(parser, byte);
        } else if (byte == 0x18u || byte == 0x1au) parser->state = CLEARTTY_VT_GROUND;
        else if (byte == 0x1bu) parser->state = CLEARTTY_VT_ESCAPE;
        else if (byte < 0x20u) ground_byte(parser, byte);
        else if (parser->csi_invalid && !(byte >= 0x40u && byte <= 0x7eu)) {
            /* Discard the entire unsupported/overflowed sequence until final. */
        } else if (parser->csi_intermediate != 0u && !(byte >= 0x40u && byte <= 0x7eu)) {
            /* Parameters or a second intermediate cannot follow an intermediate. */
            if (byte != 0x7fu) parser->csi_invalid = true;
        } else if (byte == '$' || byte == ' ') {
            parser->csi_intermediate = byte;
        } else if (byte == '!' && parser->param_count == 0u && !parser->have_param &&
                   parser->csi_leader == 0u) {
            parser->csi_intermediate = byte;
        } else if (byte >= '0' && byte <= '9') {
            const unsigned digit = (unsigned)(byte - '0');
            if (parser->current_param <= (UINT32_MAX - digit) / 10u) {
                parser->current_param = parser->current_param * 10u + digit;
                parser->have_param = 1;
            } else parser->csi_invalid = true;
        } else if ((byte == '?' || byte == '<' || byte == '=' || byte == '>') &&
            parser->param_count == 0u && !parser->have_param && parser->csi_leader == 0u)
            parser->csi_leader = byte;
        else if (byte == ';' || byte == ':') {
            csi_finish_param(parser);
            if (byte == ':' && parser->param_count < 16u)
                parser->subparam_mask |= (uint16_t)(1u << parser->param_count);
        }
        else if (byte >= 0x40u && byte <= 0x7eu) {
            csi_dispatch(parser, byte);
            parser->state = CLEARTTY_VT_GROUND;
            parser->param_count = 0u; parser->current_param = 0u; parser->have_param = 0;
        } else parser->csi_invalid = true;
        if (parser->reply_status != CLEARTTY_OK) {
            parser->feeding = false;
            return parser->reply_status;
        }
    }
    parser->feeding = false;
    return CLEARTTY_OK;
}
