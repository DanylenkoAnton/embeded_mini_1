#include <stdio.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ds1307.h"
#include "ssd1306.h"

#define I2C_PORT       I2C_NUM_0
#define I2C_SDA_GPIO   8
#define I2C_SCL_GPIO   9

#define TIME_PAGE      1
#define TIME_COL       0   /* 8 chars * 16 px = 128 px, fills the row */
#define DATE_PAGE      5
#define DATE_COL       8   /* "SAT 14.02.2026" = 14 chars * 8 px = 112 px, centered */

static const char *TAG = "clock";

static esp_err_t i2c_bus_init(i2c_master_bus_handle_t *out_bus)
{
    i2c_master_bus_config_t cfg = {
        .i2c_port                     = I2C_PORT,
        .sda_io_num                   = I2C_SDA_GPIO,
        .scl_io_num                   = I2C_SCL_GPIO,
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, out_bus);
}

static void render(const ds1307_time_t *t)
{
    char time_buf[16];
    char date_buf[32];

    snprintf(time_buf, sizeof(time_buf), "%02u:%02u:%02u",
             t->hour, t->minute, t->second);
    snprintf(date_buf, sizeof(date_buf), "%s %02u.%02u.%04u",
             ds1307_day_abbrev(t->day_of_week),
             t->date, t->month, t->year);

    ssd1306_draw_text(TIME_PAGE, TIME_COL, time_buf, 2);
    ssd1306_draw_text(DATE_PAGE, DATE_COL, date_buf, 1);
}

void app_main(void)
{
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_bus_init(&bus));

    ESP_ERROR_CHECK(ssd1306_init(bus));

    /* Seed the RTC on first power-up so the display shows the example value
     * from the task spec (Sat 14.02.2026 15:33:59). Once set, the DS1307
     * keeps running from its backup battery and this seed is ignored. */
    const ds1307_time_t seed = {
        .second = 59, .minute = 33, .hour = 15,
        .day_of_week = 7, .date = 14, .month = 2, .year = 2026,
    };
    ESP_ERROR_CHECK(ds1307_init(bus, &seed));

    ESP_LOGI(TAG, "clock running");

    ds1307_time_t now;
    while (1) {
        if (ds1307_read(&now) == ESP_OK) {
            render(&now);
        } else {
            ESP_LOGW(TAG, "RTC read failed");
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
