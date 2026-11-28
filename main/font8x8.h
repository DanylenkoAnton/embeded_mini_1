#pragma once

#include <stdint.h>

/* 8x8 bitmap font.
 * Each glyph is stored as 8 rows, bit 7 of each byte is the leftmost pixel.
 * Only the subset of ASCII required by the clock is defined; other entries
 * are implicitly zero-filled (rendered as blanks). */
extern const uint8_t font8x8[128][8];
