#pragma once

#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#define BME280_I2C_ADDR 0x76

/* Fixed-point representation used throughout the project to avoid floats:
 *   temp_x100  = temperature in 1/100 °C  (2315 = 23.15 °C)
 *   hum_x100   = relative humidity in 1/100 %  (4560 = 45.60 %)
 *   press_x10  = pressure in 1/10 hPa  (10132 = 1013.2 hPa) */
typedef struct {
    int16_t  temp_x100;
    uint16_t hum_x100;
    uint16_t press_x10;
} bme280_data_t;

esp_err_t bme280_init(i2c_master_bus_handle_t bus);
esp_err_t bme280_read(bme280_data_t *out);
