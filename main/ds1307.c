#include "ds1307.h"

#include "esp_check.h"

static const char *TAG = "ds1307";

#define DS1307_SCL_HZ    100000
#define DS1307_TIMEOUT_MS 1000

#define DS1307_REG_SECONDS 0x00
#define DS1307_CH_BIT      0x80

static i2c_master_dev_handle_t s_dev;

static inline uint8_t bcd_to_bin(uint8_t v)
{
    return (uint8_t)(((v >> 4) & 0x0F) * 10 + (v & 0x0F));
}

static inline uint8_t bin_to_bcd(uint8_t v)
{
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

esp_err_t ds1307_read(ds1307_time_t *out)
{
    uint8_t reg = DS1307_REG_SECONDS;
    uint8_t raw[7];
    ESP_RETURN_ON_ERROR(
        i2c_master_transmit_receive(s_dev, &reg, 1, raw, sizeof(raw), DS1307_TIMEOUT_MS),
        TAG, "read");

    out->second      = bcd_to_bin(raw[0] & 0x7F);
    out->minute      = bcd_to_bin(raw[1] & 0x7F);
    out->hour        = bcd_to_bin(raw[2] & 0x3F); /* assumes 24-hour mode */
    out->day_of_week = (uint8_t)(raw[3] & 0x07);
    out->date        = bcd_to_bin(raw[4] & 0x3F);
    out->month       = bcd_to_bin(raw[5] & 0x1F);
    out->year        = (uint16_t)(2000 + bcd_to_bin(raw[6]));
    return ESP_OK;
}

esp_err_t ds1307_write(const ds1307_time_t *in)
{
    uint8_t buf[8];
    buf[0] = DS1307_REG_SECONDS;
    buf[1] = (uint8_t)(bin_to_bcd(in->second) & 0x7F); /* CH=0 → oscillator enabled */
    buf[2] = bin_to_bcd(in->minute);
    buf[3] = (uint8_t)(bin_to_bcd(in->hour) & 0x3F);   /* force 24-hour mode */
    buf[4] = (uint8_t)(in->day_of_week & 0x07);
    buf[5] = bin_to_bcd(in->date);
    buf[6] = bin_to_bcd(in->month);
    buf[7] = bin_to_bcd((uint8_t)(in->year % 100));
    return i2c_master_transmit(s_dev, buf, sizeof(buf), DS1307_TIMEOUT_MS);
}

esp_err_t ds1307_init(i2c_master_bus_handle_t bus, const ds1307_time_t *fallback_time)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = DS1307_I2C_ADDR,
        .scl_speed_hz    = DS1307_SCL_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add dev");

    /* The CH (Clock Halt) bit is 1 on a fresh / unpowered DS1307.
     * If the clock is halted and a fallback time is provided, seed the RTC
     * with it so the display shows a sensible value immediately. */
    uint8_t reg = DS1307_REG_SECONDS;
    uint8_t seconds_reg = 0;
    ESP_RETURN_ON_ERROR(
        i2c_master_transmit_receive(s_dev, &reg, 1, &seconds_reg, 1, DS1307_TIMEOUT_MS),
        TAG, "probe");

    if (seconds_reg & DS1307_CH_BIT) {
        if (fallback_time != NULL) {
            return ds1307_write(fallback_time);
        }
        /* No fallback: clear the CH bit so the oscillator starts regardless. */
        uint8_t clear[2] = {DS1307_REG_SECONDS, (uint8_t)(seconds_reg & 0x7F)};
        return i2c_master_transmit(s_dev, clear, sizeof(clear), DS1307_TIMEOUT_MS);
    }
    return ESP_OK;
}

const char *ds1307_day_abbrev(uint8_t day_of_week)
{
    static const char *const names[] = {
        "???", "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"
    };
    if (day_of_week < 1 || day_of_week > 7) return names[0];
    return names[day_of_week];
}
