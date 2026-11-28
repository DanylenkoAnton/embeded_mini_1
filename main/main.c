#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bme280.h"
#include "ds1307.h"
#include "ssd1306.h"

static const char *TAG = "app";

/* I2C bus (shared by SSD1306, DS1307, BME280). */
#define I2C_PORT        I2C_NUM_0
#define I2C_SDA_IO      21
#define I2C_SCL_IO      22

/* Row layout on the 128x64 display (pages are 8-pixel rows). */
#define ROW_TIME_PAGE   0   /* 2x glyphs span pages 0 and 1 */
#define ROW_DATE_PAGE   3
#define ROW_T_PAGE      4
#define ROW_RH_PAGE     5
#define ROW_P_PAGE      6

#define LINE_CHARS      16  /* 128 / 8 chars per row at 1x scale */

#define DISPLAY_PERIOD_US   500000   /* refresh display at 2 Hz (seconds always fresh) */
#define BME_PERIOD_US      1000000   /* resample BME280 at 1 Hz */

static i2c_master_bus_handle_t s_bus;
static bool s_rtc_ok  = false;
static bool s_bme_ok  = false;

static esp_err_t i2c_bus_init(void)
{
    i2c_master_bus_config_t cfg = {
        .i2c_port                     = I2C_PORT,
        .sda_io_num                   = I2C_SDA_IO,
        .scl_io_num                   = I2C_SCL_IO,
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_bus);
}

/* Pad `src` to LINE_CHARS with trailing spaces so subsequent draws fully
 * overwrite the previous row and no clear-screen is needed. */
static void pad_line(char *dst, const char *src)
{
    size_t n = strlen(src);
    if (n > LINE_CHARS) n = LINE_CHARS;
    memcpy(dst, src, n);
    memset(dst + n, ' ', LINE_CHARS - n);
    dst[LINE_CHARS] = '\0';
}

/* Buffers are sized against the compiler's worst-case snprintf estimate
 * (uint8_t → up to 3 digits, uint16_t → up to 5), not the physically
 * valid RTC range. The display width check in pad_line still caps the row. */
static void format_time(const ds1307_time_t *t, char *out16)
{
    if (s_rtc_ok) {
        snprintf(out16, 16, "%02u:%02u:%02u", t->hour, t->minute, t->second);
    } else {
        snprintf(out16, 16, "--:--:--");
    }
}

static void format_date(const ds1307_time_t *t, char *out16)
{
    char tmp[24];
    if (s_rtc_ok) {
        snprintf(tmp, sizeof(tmp), "%s %02u.%02u.%04u",
                 ds1307_day_abbrev(t->day_of_week),
                 t->date, t->month, t->year);
    } else {
        snprintf(tmp, sizeof(tmp), "--- --.--.----");
    }
    pad_line(out16, tmp);
}

/* On the display the degree sign is drawn by the apostrophe glyph (see font). */
static void format_bme_display(const bme280_data_t *d, char *tline, char *rhline, char *pline)
{
    char tmp[64];
    if (s_bme_ok) {
        snprintf(tmp, sizeof(tmp), "T: %.1f'C", d->temperature_c);
        pad_line(tline, tmp);
        snprintf(tmp, sizeof(tmp), "RH: %.0f%%", d->humidity_pct);
        pad_line(rhline, tmp);
        snprintf(tmp, sizeof(tmp), "P: %.0f hPa", d->pressure_hpa);
        pad_line(pline, tmp);
    } else {
        pad_line(tline,  "T: ---");
        pad_line(rhline, "RH: ---");
        pad_line(pline,  "P: ---");
    }
}

static esp_err_t render_screen(const ds1307_time_t *t, const bme280_data_t *b)
{
    char time_str[16];
    char date_line[LINE_CHARS + 1];
    char t_line   [LINE_CHARS + 1];
    char rh_line  [LINE_CHARS + 1];
    char p_line   [LINE_CHARS + 1];

    format_time(t, time_str);
    format_date(t, date_line);
    format_bme_display(b, t_line, rh_line, p_line);

    /* Time at 2x scale spans the full 128 px (8 chars * 16 px). */
    esp_err_t err = ssd1306_draw_text(ROW_TIME_PAGE, 0, time_str, 2);
    if (err != ESP_OK) return err;

    if ((err = ssd1306_draw_text(ROW_DATE_PAGE, 0, date_line, 1)) != ESP_OK) return err;
    if ((err = ssd1306_draw_text(ROW_T_PAGE,    0, t_line,    1)) != ESP_OK) return err;
    if ((err = ssd1306_draw_text(ROW_RH_PAGE,   0, rh_line,   1)) != ESP_OK) return err;
    if ((err = ssd1306_draw_text(ROW_P_PAGE,    0, p_line,    1)) != ESP_OK) return err;
    return ESP_OK;
}

static void log_snapshot(const ds1307_time_t *t, const bme280_data_t *b)
{
    const char *day = s_rtc_ok ? ds1307_day_abbrev(t->day_of_week) : "---";
    if (s_rtc_ok && s_bme_ok) {
        ESP_LOGI(TAG,
                 "%s %04u-%02u-%02u %02u:%02u:%02u | T=%.2f °C  RH=%.1f %%  P=%.2f hPa",
                 day, t->year, t->month, t->date, t->hour, t->minute, t->second,
                 b->temperature_c, b->humidity_pct, b->pressure_hpa);
    } else if (s_rtc_ok) {
        ESP_LOGI(TAG, "%s %04u-%02u-%02u %02u:%02u:%02u | BME280 unavailable",
                 day, t->year, t->month, t->date, t->hour, t->minute, t->second);
    } else if (s_bme_ok) {
        ESP_LOGI(TAG, "RTC unavailable | T=%.2f °C  RH=%.1f %%  P=%.2f hPa",
                 b->temperature_c, b->humidity_pct, b->pressure_hpa);
    } else {
        ESP_LOGW(TAG, "RTC and BME280 both unavailable");
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(i2c_bus_init());

    /* The display is mandatory — refuse to boot without it. */
    ESP_ERROR_CHECK(ssd1306_init(s_bus));

    /* Fallback matches today (2026-11-28, Sat) so first boot shows a sane time
     * even when the RTC's backup battery is missing. */
    const ds1307_time_t fallback = {
        .second = 0, .minute = 33, .hour = 15,
        .day_of_week = 7,  /* 1=Sun ... 7=Sat */
        .date = 28, .month = 11, .year = 2026,
    };
    s_rtc_ok = (ds1307_init(s_bus, &fallback) == ESP_OK);
    if (!s_rtc_ok) ESP_LOGE(TAG, "DS1307 init failed");

    s_bme_ok = (bme280_init(s_bus) == ESP_OK);
    if (!s_bme_ok) ESP_LOGE(TAG, "BME280 init failed");

    ds1307_time_t  now = {0};
    bme280_data_t  env = {0};

    int64_t next_display = 0;
    int64_t next_bme     = 0;

    for (;;) {
        int64_t t_us = esp_timer_get_time();

        if (s_bme_ok && t_us >= next_bme) {
            if (bme280_read(&env) != ESP_OK) {
                ESP_LOGW(TAG, "bme280_read failed");
            }
            next_bme = t_us + BME_PERIOD_US;
        }

        if (t_us >= next_display) {
            if (s_rtc_ok && ds1307_read(&now) != ESP_OK) {
                ESP_LOGW(TAG, "ds1307_read failed");
            }
            if (render_screen(&now, &env) != ESP_OK) {
                ESP_LOGW(TAG, "render failed");
            }
            log_snapshot(&now, &env);
            next_display = t_us + DISPLAY_PERIOD_US;
        }

        /* Yield to the scheduler — this is not a busy-wait delay. */
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
