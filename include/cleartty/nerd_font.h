#ifndef CLEARTTY_NERD_FONT_H
#define CLEARTTY_NERD_FONT_H

#include <stdbool.h>
#include <stdint.h>

#define CLEARTTY_NF_VERSION "3.4.0"
#define CLEARTTY_NF_ICON_HEIGHT_MIN_SCALE 0.25f
#define CLEARTTY_NF_ICON_HEIGHT_MAX_SCALE 2.0f

typedef enum cleartty_nf_size { CLEARTTY_NF_SIZE_NONE = 0, CLEARTTY_NF_SIZE_FIT, CLEARTTY_NF_SIZE_COVER, CLEARTTY_NF_SIZE_STRETCH, CLEARTTY_NF_SIZE_FIT_COVER1 } cleartty_nf_size;
typedef enum cleartty_nf_align { CLEARTTY_NF_ALIGN_START = 0, CLEARTTY_NF_ALIGN_END, CLEARTTY_NF_ALIGN_CENTER, CLEARTTY_NF_ALIGN_CENTER1, CLEARTTY_NF_ALIGN_NONE } cleartty_nf_align;

typedef struct cleartty_nf_constraint {
    uint8_t size;
    uint8_t align_h;
    uint8_t align_v;
    uint8_t max_width;
    uint8_t height;
    uint8_t reserved[3];
    float pad[4];
    float rel_w, rel_h, rel_x, rel_y;
    float max_xy_ratio;
} cleartty_nf_constraint;

typedef struct cleartty_nf_transform { double scale_x, scale_y, translate_x, translate_y; } cleartty_nf_transform;

const cleartty_nf_constraint *cleartty_nf_lookup(uint32_t codepoint);
bool cleartty_nf_is_symbol(uint32_t codepoint);
bool cleartty_nf_no_min_contrast(uint32_t codepoint);
unsigned cleartty_nf_constraint_width(uint32_t codepoint, uint32_t next_codepoint, bool line_end);
bool cleartty_nf_validate_tables(void);
cleartty_nf_transform cleartty_nf_transform_for(const cleartty_nf_constraint *constraint,
    double glyph_width, double glyph_height, double cell_width, double cell_height,
    unsigned constraint_width);

#endif
