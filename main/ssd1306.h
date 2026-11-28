#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#define SSD1306_I2C_ADDR 0x3C
#define SSD1306_WIDTH    128
#define SSD1306_HEIGHT   64
#define SSD1306_PAGES    (SSD1306_HEIGHT / 8)

esp_err_t ssd1306_init(i2c_master_bus_handle_t bus);
esp_err_t ssd1306_clear(void);

/* Draw NUL-terminated ASCII text using the 8x8 font.
 * scale = 1 → 8x8 glyph occupying one page.
 * scale = 2 → 16x16 glyph occupying two pages (page and page+1). */
esp_err_t ssd1306_draw_text(uint8_t page, uint8_t col, const char *text, uint8_t scale);
