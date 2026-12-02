#pragma once

#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#define DS1307_I2C_ADDR 0x68

/* Day-of-week convention used by this driver:
 * 1 = Sun, 2 = Mon, 3 = Tue, 4 = Wed, 5 = Thu, 6 = Fri, 7 = Sat. */
typedef struct {
    uint8_t  second;        /* 0..59 */
    uint8_t  minute;        /* 0..59 */
    uint8_t  hour;          /* 0..23 (always 24-hour) */
    uint8_t  day_of_week;   /* 1..7 */
    uint8_t  date;          /* 1..31 */
    uint8_t  month;         /* 1..12 */
    uint16_t year;          /* e.g. 2026 */
} ds1307_time_t;

esp_err_t ds1307_init(i2c_master_bus_handle_t bus, const ds1307_time_t *fallback_time);
esp_err_t ds1307_read(ds1307_time_t *out);
esp_err_t ds1307_write(const ds1307_time_t *in);

/* Returns a 3-letter English abbreviation (uppercase) for the given day_of_week. */
const char *ds1307_day_abbrev(uint8_t day_of_week);

/* Convert calendar fields to Unix timestamp (seconds since 1970-01-01 00:00:00 UTC).
 * day_of_week is ignored. Returns 0 if the input is clearly out of range. */
uint32_t ds1307_to_unix(const ds1307_time_t *in);

/* Convert a Unix timestamp back to calendar fields.
 * day_of_week is written (1=Sun..7=Sat). */
void ds1307_from_unix(uint32_t ts, ds1307_time_t *out);
