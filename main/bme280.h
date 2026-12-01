#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#define BME280_I2C_ADDR 0x76

typedef struct {
    float temperature_c;   /* °C */
    float humidity_pct;    /* %RH */
    float pressure_hpa;    /* hPa */
} bme280_data_t;

esp_err_t bme280_init(i2c_master_bus_handle_t bus);
esp_err_t bme280_read(bme280_data_t *out);
