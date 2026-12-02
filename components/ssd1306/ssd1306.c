#include "ssd1306.h"

#include <string.h>

#include "esp_check.h"
#include "font8x8.h"

static const char *TAG = "ssd1306";

#define SSD1306_SCL_HZ    400000
#define SSD1306_TIMEOUT_MS 1000

#define SSD1306_CTRL_CMD   0x00
#define SSD1306_CTRL_DATA  0x40

static i2c_master_dev_handle_t s_dev;

static const uint8_t s_init_cmds[] = {
    0xAE,        /* display off */
    0x20, 0x02,  /* page addressing mode */
    0xB0,        /* page 0 */
    0xC8,        /* COM scan direction remapped */
    0x00,        /* column low nibble 0 */
    0x10,        /* column high nibble 0 */
    0x40,        /* start line 0 */
    0x81, 0x7F,  /* contrast */
    0xA1,        /* segment remap */
    0xA6,        /* normal (non-inverted) */
    0xA8, 0x3F,  /* multiplex 1/64 */
    0xA4,        /* output follows RAM */
    0xD3, 0x00,  /* display offset 0 */
    0xD5, 0x80,  /* clock divide ratio */
    0xD9, 0x22,  /* precharge */
    0xDA, 0x12,  /* COM pins for 128x64 */
    0xDB, 0x20,  /* VCOMH */
    0x8D, 0x14,  /* enable charge pump */
    0xAF,        /* display on */
};

static esp_err_t send_cmds(const uint8_t *cmds, size_t n)
{
    uint8_t buf[32];
    if (n + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = SSD1306_CTRL_CMD;
    memcpy(&buf[1], cmds, n);
    return i2c_master_transmit(s_dev, buf, n + 1, SSD1306_TIMEOUT_MS);
}

static esp_err_t send_data(const uint8_t *data, size_t n)
{
    /* One page row is 128 bytes; +1 for the control byte. */
    uint8_t buf[SSD1306_WIDTH + 1];
    if (n + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = SSD1306_CTRL_DATA;
    memcpy(&buf[1], data, n);
    return i2c_master_transmit(s_dev, buf, n + 1, SSD1306_TIMEOUT_MS);
}

static esp_err_t set_cursor(uint8_t page, uint8_t col)
{
    uint8_t cmds[3] = {
        (uint8_t)(0xB0 | (page & 0x07)),
        (uint8_t)(0x00 | (col & 0x0F)),
        (uint8_t)(0x10 | ((col >> 4) & 0x0F)),
    };
    return send_cmds(cmds, sizeof(cmds));
}

esp_err_t ssd1306_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SSD1306_I2C_ADDR,
        .scl_speed_hz = SSD1306_SCL_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add dev");
    ESP_RETURN_ON_ERROR(send_cmds(s_init_cmds, sizeof(s_init_cmds)), TAG, "init");
    return ssd1306_clear();
}

esp_err_t ssd1306_clear(void)
{
    uint8_t zeros[SSD1306_WIDTH] = {0};
    for (uint8_t p = 0; p < SSD1306_PAGES; p++) {
        ESP_RETURN_ON_ERROR(set_cursor(p, 0), TAG, "cursor");
        ESP_RETURN_ON_ERROR(send_data(zeros, sizeof(zeros)), TAG, "clear");
    }
    return ESP_OK;
}

/* Transpose one 8x8 glyph (row-major) into display column bytes. */
static void glyph_to_columns_1x(const uint8_t *glyph, uint8_t out[8])
{
    for (int c = 0; c < 8; c++) {
        uint8_t col = 0;
        for (int r = 0; r < 8; r++) {
            if (glyph[r] & (0x80 >> c)) {
                col |= (uint8_t)(1u << r);
            }
        }
        out[c] = col;
    }
}

/* Produce two pages (upper, lower) of 16 column bytes each for the 2x scaled glyph. */
static void glyph_to_columns_2x(const uint8_t *glyph, uint8_t upper[16], uint8_t lower[16])
{
    for (int c = 0; c < 8; c++) {
        uint8_t u = 0;
        for (int r = 0; r < 4; r++) {
            if (glyph[r] & (0x80 >> c)) {
                u |= (uint8_t)(1u << (2 * r));
                u |= (uint8_t)(1u << (2 * r + 1));
            }
        }
        uint8_t l = 0;
        for (int r = 4; r < 8; r++) {
            if (glyph[r] & (0x80 >> c)) {
                l |= (uint8_t)(1u << (2 * (r - 4)));
                l |= (uint8_t)(1u << (2 * (r - 4) + 1));
            }
        }
        upper[c * 2]     = u;
        upper[c * 2 + 1] = u;
        lower[c * 2]     = l;
        lower[c * 2 + 1] = l;
    }
}

esp_err_t ssd1306_draw_text(uint8_t page, uint8_t col, const char *text, uint8_t scale)
{
    if (scale != 1 && scale != 2) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t glyph_w = (uint8_t)(8 * scale);

    for (const char *p = text; *p; ++p) {
        uint8_t ch = (uint8_t)*p;
        if (ch >= 128) ch = ' ';
        if (col + glyph_w > SSD1306_WIDTH) break;

        const uint8_t *glyph = font8x8[ch];
        if (scale == 1) {
            uint8_t bytes[8];
            glyph_to_columns_1x(glyph, bytes);
            ESP_RETURN_ON_ERROR(set_cursor(page, col), TAG, "cursor");
            ESP_RETURN_ON_ERROR(send_data(bytes, sizeof(bytes)), TAG, "data");
        } else {
            uint8_t upper[16], lower[16];
            glyph_to_columns_2x(glyph, upper, lower);
            ESP_RETURN_ON_ERROR(set_cursor(page, col), TAG, "cursor-u");
            ESP_RETURN_ON_ERROR(send_data(upper, sizeof(upper)), TAG, "data-u");
            ESP_RETURN_ON_ERROR(set_cursor((uint8_t)(page + 1), col), TAG, "cursor-l");
            ESP_RETURN_ON_ERROR(send_data(lower, sizeof(lower)), TAG, "data-l");
        }
        col = (uint8_t)(col + glyph_w);
    }
    return ESP_OK;
}
