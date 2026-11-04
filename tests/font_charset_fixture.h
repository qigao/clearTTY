#ifndef CLEARTTY_FONT_CHARSET_FIXTURE_H
#define CLEARTTY_FONT_CHARSET_FIXTURE_H
#include <stdint.h>
#include <stdbool.h>
typedef struct test_charset_case { const char *registry,*encoding; uint32_t raw,scalar; bool ascii; } test_charset_case;
/* Authored protocol examples, checked against the upstream Unicode mapping
 * references shipped with GNU libiconv1.19. No converter creates test oracles. */
static const test_charset_case test_charsets[] = {
    {"ISO10646","1",0x1f600u,0x1f600u,false},
    {"ISO646.1991","IRV",0x24u,0x24u,true},
    {"ISO8859","1",0xa3u,0xa3u,true},{"ISO8859","2",0xa1u,0x104u,true},
    {"ISO8859","3",0xa1u,0x126u,true},{"ISO8859","4",0xa1u,0x104u,true},
    {"ISO8859","5",0xb0u,0x410u,true},{"ISO8859","6",0xc7u,0x627u,true},
    {"ISO8859","7",0xc1u,0x391u,true},{"ISO8859","8",0xe0u,0x5d0u,true},
    {"ISO8859","9",0xd0u,0x11eu,true},{"ISO8859","10",0xa1u,0x104u,true},
    {"ISO8859","11",0xa1u,0xe01u,true},{"ISO8859","13",0xc0u,0x104u,true},
    {"ISO8859","14",0xa1u,0x1e02u,true},{"ISO8859","15",0xa4u,0x20acu,true},
    {"ISO8859","16",0xa4u,0x20acu,true},{"KOI8","R",0xe1u,0x410u,true},
    {"KOI8","U",0xa4u,0x454u,true},{"MICROSOFT","CP1250",0xa5u,0x104u,true},
    {"MICROSOFT","CP1251",0xc0u,0x410u,true},{"MICROSOFT","CP1252",0x80u,0x20acu,true},
    {"MICROSOFT","CP1253",0xc1u,0x391u,true},{"MICROSOFT","CP1254",0xd0u,0x11eu,true},
    {"MICROSOFT","CP1255",0xe0u,0x5d0u,true},{"MICROSOFT","CP1256",0xc7u,0x627u,true},
    {"MICROSOFT","CP1257",0xc0u,0x104u,true},{"MICROSOFT","CP1258",0xccu,0x300u,true},
    {"IBM","CP437",0xb3u,0x2502u,true},{"IBM","CP850",0x82u,0xe9u,true},
    {"IBM","CP866",0x80u,0x410u,true},{"TIS620.2533","1",0xa1u,0xe01u,true},
    {"BIG5","0",0xa440u,0x4e00u,true},{"GBK","0",0xd2bbu,0x4e00u,true},
    {"MICROSOFT","CP932",0x88eau,0x4e00u,true},{"MICROSOFT","CP936",0xd2bbu,0x4e00u,true},
    {"MICROSOFT","CP949",0xc7d1u,0xd55cu,true},{"MICROSOFT","CP950",0xa440u,0x4e00u,true},
    {"JISX0201.1976","0",0xa6u,0xff66u,true},
    {"JISX0208.1983","0",0x306cu,0x4e00u,false},{"JISX0208.1990","0",0x306cu,0x4e00u,false},
    {"JISX0212.1990","0",0x222fu,0x2d8u,false},{"GB2312.1980","0",0x523bu,0x4e00u,false},
    {"KSC5601.1987","0",0x4751u,0xd55cu,false},
    {"BIG5","0",0xe0b0u,0x9230u,true},{"BIG5","0",0xd840u,0x91ebu,true},
    {"iso646.1991","irv",0x24u,0x24u,true},{"koi8","r",0xe1u,0x410u,true}
};
#define TEST_CHARSET_COUNT ((unsigned)(sizeof(test_charsets)/sizeof(test_charsets[0])))
#endif
