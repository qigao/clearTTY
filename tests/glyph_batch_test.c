#include <cleartty/glyph_batch.h>
#include <tinytest.h>

static cleartty_glyph_layout layout(void) {
    return (cleartty_glyph_layout){
        .cols = 8u, .rows = 4u, .cell_width = 9u, .cell_height = 18u,
        .atlas_width = 128u, .atlas_height = 128u, .atlas_count = 2u,
        .rgba_mask = UINT32_C(2)
    };
}

static cleartty_cell_text glyph(void) {
    return (cleartty_cell_text){
        .glyph_x = 5u, .glyph_y = 7u, .glyph_w = 8u, .glyph_h = 12u,
        .grid_x = 2u, .grid_y = 1u, .bearing_x = -3, .bearing_y = -2,
        .color = {200u, 100u, 50u, 128u}, .atlas = 0u
    };
}

suite("shared shaped glyph batch admission and geometry") {
    it("preserves the signed bearing and scaled extent with an unchanged atlas region") {
        cleartty_glyph_layout l = layout();
        cleartty_cell_text cell = glyph();
        uint64_t work = 99u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_OK);
        check_equal(work, UINT64_C(0));
        cleartty_glyph_rect dst = cleartty_glyph_destination(&l, &cell);
        check_equal(dst.x, (int32_t)15); check_equal(dst.y, (int32_t)16);
        check_equal(dst.width, 8u); check_equal(dst.height, 12u);
        cell.grid_x = 0u; cell.grid_y = 0u;
        cell.flags = CLEARTTY_CELL_SCALED;
        cell.padding[0] = 18u; cell.padding[1] = 24u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_OK);
        dst = cleartty_glyph_destination(&l, &cell);
        check_equal(dst.x, (int32_t)-3); check_equal(dst.y, (int32_t)-2);
        check_equal(dst.width, 18u); check_equal(dst.height, 24u);
        check_equal(cell.glyph_x, 5u); check_equal(cell.glyph_y, 7u);
        check_equal(cell.glyph_w, 8u); check_equal(cell.glyph_h, 12u);
    }

    it("rejects out-of-atlas rectangles and invalid slots without publishing work") {
        cleartty_glyph_layout l = layout();
        cleartty_cell_text cell = glyph();
        uint64_t work = 99u;
        cell.glyph_x = UINT32_MAX;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        cell = glyph(); cell.glyph_y = 125u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        cell = glyph(); cell.atlas = 2u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        cell = glyph(); cell.grid_x = 8u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        check_equal(work, UINT64_C(99));
    }

    it("checks the atlas format before accepting intrinsic and layered color") {
        cleartty_glyph_layout l = layout();
        cleartty_cell_text cell = glyph();
        uint64_t work = 99u;
        cell.flags = CLEARTTY_CELL_COLOR_GLYPH;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        cell.atlas = 1u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_OK);
        cell.flags = CLEARTTY_CELL_LAYERED_COLOR | CLEARTTY_CELL_COLOR_GLYPH | 1u;
        cell.padding[0] = 2u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_OK);
        cell.padding[0] = 4u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        cell.padding[0] = 2u; cell.glyph_y = 108u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
        cell.glyph_y = 7u;
        cell.flags = CLEARTTY_CELL_LINEAR_COLOR | 1u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_OK);
        cleartty_glyph_rect dst = cleartty_glyph_destination(&l, &cell);
        check_equal(dst.width, 8u); check_equal(dst.height, 12u);
        cell.padding[0] = 1u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_DATA);
    }

    it("charges the complete paint batch exactly once and enforces the frame bound") {
        cleartty_glyph_layout l = layout();
        cleartty_paint_instruction tape[] = {{CLEARTTY_PAINT_HEADER, 1u, 1u, 1u << 20u},
                                        {CLEARTTY_PAINT_SAMPLE, 0u, UINT32_MAX, 0u}};
        l.paints = tape; l.paint_count = 2u;
        cleartty_cell_text cell = glyph();
        cell.atlas = 1u; cell.flags = CLEARTTY_CELL_PAINT_GRAPH;
        cell.glyph_w = 16u; cell.glyph_h = 16u;
        cleartty_cell_text batch[] = {cell, cell};
        uint64_t work = 0u;
        check_equal(cleartty_glyph_batch_validate(&l, batch, 1u, &work), CLEARTTY_OK);
        check_equal(work, CLEARTTY_GLYPH_PAINT_WORK_LIMIT);
        check_equal(cleartty_glyph_batch_validate(&l, batch, 2u, &work), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(work, CLEARTTY_GLYPH_PAINT_WORK_LIMIT);
        tape[0].c = 3u;
        check_equal(cleartty_glyph_batch_validate(&l, batch, 2u, &work), CLEARTTY_OK);
        check_equal(work, UINT64_C(1536));
        tape[0].b = 9u;
        check_equal(cleartty_glyph_batch_validate(&l, batch, 1u, &work), CLEARTTY_INVALID_DATA);
        tape[0].b = 1u; tape[0].a = 2u;
        check_equal(cleartty_glyph_batch_validate(&l, batch, 1u, &work), CLEARTTY_INVALID_DATA);
        check_equal(work, UINT64_C(1536));
    }

    it("preserves output on rejected layout and capacity errors and admits an empty batch") {
        cleartty_glyph_layout l = layout();
        cleartty_cell_text cell = glyph();
        uint64_t work = 99u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 33u, &work), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_glyph_batch_validate(&l, NULL, 1u, &work), CLEARTTY_INVALID_ARGUMENT);
        l.rgba_mask = 4u;
        check_equal(cleartty_glyph_batch_validate(&l, &cell, 1u, &work), CLEARTTY_INVALID_ARGUMENT);
        check_equal(work, UINT64_C(99));
        l = layout();
        check_equal(cleartty_glyph_batch_validate(&l, NULL, 0u, &work), CLEARTTY_OK);
        check_equal(work, UINT64_C(0));
    }
}
