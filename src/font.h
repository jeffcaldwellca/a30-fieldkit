#ifndef FK_FONT_H
#define FK_FONT_H
#include <stdint.h>

typedef struct { uint32_t cp; uint8_t rows[16]; } font_entry;
extern const font_entry font_table[];
extern const int font_table_len;

/* 16 bytes, MSB = leftmost pixel. Unknown codepoints return the glyph for '?'. */
const uint8_t *font_glyph(uint32_t cp);
#endif
