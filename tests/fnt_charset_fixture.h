#ifndef CLEARTTY_FNT_CHARSET_FIXTURE_H
#define CLEARTTY_FNT_CHARSET_FIXTURE_H
#include <stdint.h>
/* WinFNT ID, authored probe and complete defined-count/hole references from
 * the GNU1.19 CP125x/CP874/MacRoman mapping files.256 is a no-hole marker. */
typedef struct test_fnt_charset_case { unsigned id,probe; uint32_t scalar; unsigned defined,hole; } test_fnt_charset_case;
static const test_fnt_charset_case test_fnt_charsets[] = {
    {238u,0xa5u,0x104u,251u,0x81u},{204u,0xc0u,0x410u,255u,0x98u},
    {0u,0x80u,0x20acu,251u,0x81u},{161u,0xc1u,0x391u,239u,0x81u},
    {162u,0xd0u,0x11eu,249u,0x81u},{177u,0xe0u,0x5d0u,234u,0x81u},
    {178u,0xc7u,0x627u,256u,256u},{186u,0xc0u,0x104u,244u,0x81u},
    {163u,0xccu,0x300u,247u,0x81u},{222u,0xa1u,0xe01u,225u,0x81u},
    {77u,0x80u,0xc4u,255u,0xf0u}
};
#define TEST_FNT_CHARSET_COUNT ((unsigned)(sizeof(test_fnt_charsets)/sizeof(test_fnt_charsets[0])))
#endif
