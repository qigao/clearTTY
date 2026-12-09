#include <cleartty/nerd_font.h>
#include <tinytest.h>
#include "../src/font/constraint_internal.h"

suite("Nerd Font constraints") {
    it("sizes icons independently while aligning in the original cell") {
        cleartty_nf_constraint constraint = {0};
        cleartty_nf_transform half, full, large, cell;
        constraint.size = CLEARTTY_NF_SIZE_STRETCH;
        constraint.align_v = CLEARTTY_NF_ALIGN_CENTER;
        constraint.max_width = 2u;
        constraint.height = 1u;
        constraint.rel_w = constraint.rel_h = 1.0f;
        half = nf_transform_for_height(&constraint, 10, 10, 20, 40, 1u, 0.5);
        full = cleartty_nf_transform_for(&constraint, 10, 10, 20, 40, 1u);
        large = nf_transform_for_height(&constraint, 10, 10, 20, 40, 1u, 2.0);
        check_equal(half.scale_x, 2.0);
        check_equal(half.scale_y, 2.0);
        check_equal(half.translate_y, 10.0);
        check_equal(full.scale_y, 4.0);
        check_equal(full.translate_y, 0.0);
        check_equal(large.scale_y, 8.0);
        check_equal(large.translate_y, -20.0);
        constraint.height = 0u;
        cell = nf_transform_for_height(&constraint, 10, 10, 20, 40, 1u, 0.5);
        check_equal(cell.scale_y, full.scale_y);
        check_equal(cell.translate_y, full.translate_y);
    }

    it("applies icon height to fit-cover sizing while retaining width admission") {
        cleartty_nf_constraint constraint = {0};
        cleartty_nf_transform small, wide;
        constraint.size = CLEARTTY_NF_SIZE_FIT_COVER1;
        constraint.align_v = CLEARTTY_NF_ALIGN_CENTER;
        constraint.max_width = 2u;
        constraint.height = 1u;
        constraint.rel_w = constraint.rel_h = 1.0f;
        small = nf_transform_for_height(&constraint, 10, 10, 20, 40, 2u, 0.25);
        wide = nf_transform_for_height(&constraint, 10, 10, 20, 40, 2u, 2.0);
        check_equal(small.scale_x, 1.0);
        check_equal(small.scale_y, 1.0);
        check_equal(small.translate_y, 15.0);
        check_equal(wide.scale_x, 2.0);
        check_equal(wide.scale_y, 2.0);
        check_equal(wide.translate_y, 10.0);
    }

    it("clamps negative stretch padding before scaling and alignment") {
        const cleartty_nf_constraint *constraint = cleartty_nf_lookup(0xe0b0u);
        cleartty_nf_constraint zero;
        cleartty_nf_transform actual, expected;
        unsigned index;
        check_not_null(constraint);
        zero = *constraint;
        for (index = 0u; index < 4u; ++index)
            if (zero.pad[index] < 0.0f) zero.pad[index] = 0.0f;
        actual = cleartty_nf_transform_for(constraint, 9.0, 18.0, 11.0, 24.0, 1u);
        expected = cleartty_nf_transform_for(&zero, 9.0, 18.0, 11.0, 24.0, 1u);
        check_equal(actual.scale_x, expected.scale_x);
        check_equal(actual.scale_y, expected.scale_y);
        check_equal(actual.translate_x, expected.translate_x);
        check_equal(actual.translate_y, expected.translate_y);
        check_greater_equal(actual.translate_x, 0.0);
        check_greater_equal(actual.translate_y, 0.0);
    }
    it("validates sorted non-overlapping static tables") { check_true(cleartty_nf_validate_tables()); }

    it("selects two cells only when a symbol can consume a following blank") {
        check_equal(cleartty_nf_constraint_width(UINT32_C(0xf0001), (uint32_t)' ', false), 2u);
        check_equal(cleartty_nf_constraint_width(UINT32_C(0xe0b0), (uint32_t)' ', false), 1u);
        check_equal(cleartty_nf_constraint_width(UINT32_C(0xe0b0), (uint32_t)' ', true), 1u);
        check_equal(cleartty_nf_constraint_width(UINT32_C(0xe0b0), UINT32_C(0xe0b1), false), 1u);
    }

    it("keeps powerline geometry out of minimum-contrast correction") {
        check_not_null(cleartty_nf_lookup(UINT32_C(0xe0b0)));
        check_true(cleartty_nf_no_min_contrast(UINT32_C(0xe0b0)));
        check_false(cleartty_nf_no_min_contrast((uint32_t)'A'));
    }

    it("computes a bounded affine fit") {
        const cleartty_nf_constraint *constraint = cleartty_nf_lookup(UINT32_C(0xe5fa));
        const cleartty_nf_transform transform = cleartty_nf_transform_for(constraint, 20.0, 10.0, 10.0, 20.0, 2u);
        check_greater(transform.scale_x, 0.0);
        check_greater_equal(transform.translate_x, 0.0);
    }

    it("preserves precise per-codepoint constraints and excludes unassigned PUA") {
        const cleartty_nf_constraint *powerline = cleartty_nf_lookup(UINT32_C(0xe0b0));
        const cleartty_nf_constraint *material = cleartty_nf_lookup(UINT32_C(0xf0001));
        check_not_null(powerline);
        check_not_null(material);
        check_equal(powerline->size, (uint8_t)CLEARTTY_NF_SIZE_STRETCH);
        check_equal(powerline->max_width, (uint8_t)1u);
        check_equal(material->size, (uint8_t)CLEARTTY_NF_SIZE_FIT_COVER1);
        check_null(cleartty_nf_lookup(UINT32_C(0x100000)));
        check_null(cleartty_nf_lookup(UINT32_C(0xe100)));
    }
}
