#include <stdint.h>
#include <stdio.h>

#include "bitmap_font_fixture.h"

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    unsigned kind;
    unsigned weight = 400;
    if (strcmp(argv[1], "sbix") == 0) kind = TEST_BITMAP_SBIX;
    else if (strcmp(argv[1], "cbdt") == 0) kind = TEST_BITMAP_CBDT;
    else if (strcmp(argv[1], "mono") == 0) kind = TEST_BITMAP_MONO;
    else if (strcmp(argv[1], "bold-cbdt") == 0) { kind = TEST_BITMAP_CBDT; weight = 700; }
    else return 2;

    hb_blob_t *font = weight == 400 ? test_bitmap_font(kind, false, false) :
        test_bitmap_font_weight(kind, false, false, weight);
    if (font == NULL) return 1;
    unsigned length;
    const char *bytes = hb_blob_get_data(font, &length);
    FILE *file = fopen(argv[2], "wb");
    bool written = false;
    if (file != NULL) {
        written = fwrite(bytes, 1, length, file) == length;
        if (fclose(file) != 0) written = false;
    }
    hb_blob_destroy(font);
    return written ? 0 : 1;
}
