#ifndef CLEARTTY_NERD_FONT_H
#define CLEARTTY_NERD_FONT_H

#include <stdbool.h>
#include <stdint.h>

#define GTY_NF_VERSION "3.4.0"
#define GTY_NF_ICON_HEIGHT_MIN_SCALE 0.25f
#define GTY_NF_ICON_HEIGHT_MAX_SCALE 2.0f

typedef enum gty_nf_size { GTY_NF_SIZE_NONE = 0, GTY_NF_SIZE_FIT, GTY_NF_SIZE_COVER, GTY_NF_SIZE_STRETCH, GTY_NF_SIZE_FIT_COVER1 } gty_nf_size;
typedef enum gty_nf_align { GTY_NF_ALIGN_START = 0, GTY_NF_ALIGN_END, GTY_NF_ALIGN_CENTER, GTY_NF_ALIGN_CENTER1, GTY_NF_ALIGN_NONE } gty_nf_align;

typedef struct gty_nf_constraint {
    uint8_t size;
    uint8_t align_h;
    uint8_t align_v;
    uint8_t max_width;
    uint8_t height;
    uint8_t reserved[3];
    float pad[4];
    float rel_w, rel_h, rel_x, rel_y;
    float max_xy_ratio;
} gty_nf_constraint;

typedef struct gty_nf_transform { double scale_x, scale_y, translate_x, translate_y; } gty_nf_transform;

const gty_nf_constraint *gty_nf_lookup(uint32_t codepoint);
bool gty_nf_is_symbol(uint32_t codepoint);
bool gty_nf_no_min_contrast(uint32_t codepoint);
unsigned gty_nf_constraint_width(uint32_t codepoint, uint32_t next_codepoint, bool line_end);
bool gty_nf_validate_tables(void);
gty_nf_transform gty_nf_transform_for(const gty_nf_constraint *constraint,
    double glyph_width, double glyph_height, double cell_width, double cell_height,
    unsigned constraint_width);

#endif
