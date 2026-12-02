#include "bme280.h"

#include <string.h>

#include "esp_check.h"

static const char *TAG = "bme280";

#define BME280_SCL_HZ      400000
#define BME280_TIMEOUT_MS  1000

#define BME280_REG_ID         0xD0
#define BME280_REG_RESET      0xE0
#define BME280_REG_CTRL_HUM   0xF2
#define BME280_REG_STATUS     0xF3
#define BME280_REG_CTRL_MEAS  0xF4
#define BME280_REG_CONFIG     0xF5
#define BME280_REG_DATA       0xF7
#define BME280_REG_CAL_TP     0x88   /* 24 bytes: dig_T1..T3, dig_P1..P9 */
#define BME280_REG_CAL_H1     0xA1
#define BME280_REG_CAL_H26    0xE1   /* 7 bytes: dig_H2..H6 */

#define BME280_CHIP_ID        0x60

static i2c_master_dev_handle_t s_dev;

static struct {
    uint16_t T1;
    int16_t  T2, T3;
    uint16_t P1;
    int16_t  P2, P3, P4, P5, P6, P7, P8, P9;
    uint8_t  H1, H3;
    int16_t  H2, H4, H5;
    int8_t   H6;
} s_cal;

static int32_t s_t_fine;

static esp_err_t write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), BME280_TIMEOUT_MS);
}

static esp_err_t read_regs(uint8_t reg, uint8_t *data, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, data, n, BME280_TIMEOUT_MS);
}

static esp_err_t load_calibration(void)
{
    uint8_t tp[24];
    ESP_RETURN_ON_ERROR(read_regs(BME280_REG_CAL_TP, tp, sizeof(tp)), TAG, "cal TP");
    s_cal.T1 = (uint16_t)(tp[0]  | (tp[1]  << 8));
    s_cal.T2 = (int16_t) (tp[2]  | (tp[3]  << 8));
    s_cal.T3 = (int16_t) (tp[4]  | (tp[5]  << 8));
    s_cal.P1 = (uint16_t)(tp[6]  | (tp[7]  << 8));
    s_cal.P2 = (int16_t) (tp[8]  | (tp[9]  << 8));
    s_cal.P3 = (int16_t) (tp[10] | (tp[11] << 8));
    s_cal.P4 = (int16_t) (tp[12] | (tp[13] << 8));
    s_cal.P5 = (int16_t) (tp[14] | (tp[15] << 8));
    s_cal.P6 = (int16_t) (tp[16] | (tp[17] << 8));
    s_cal.P7 = (int16_t) (tp[18] | (tp[19] << 8));
    s_cal.P8 = (int16_t) (tp[20] | (tp[21] << 8));
    s_cal.P9 = (int16_t) (tp[22] | (tp[23] << 8));

    uint8_t h1;
    ESP_RETURN_ON_ERROR(read_regs(BME280_REG_CAL_H1, &h1, 1), TAG, "cal H1");
    s_cal.H1 = h1;

    uint8_t h[7];
    ESP_RETURN_ON_ERROR(read_regs(BME280_REG_CAL_H26, h, sizeof(h)), TAG, "cal H2-6");
    s_cal.H2 = (int16_t)(h[0] | (h[1] << 8));
    s_cal.H3 = h[2];
    /* H4 and H5 are 12-bit values packed with H5's nibble shared between them. */
    s_cal.H4 = (int16_t)(((int8_t)h[3] << 4) | (h[4] & 0x0F));
    s_cal.H5 = (int16_t)(((int8_t)h[5] << 4) | (h[4] >> 4));
    s_cal.H6 = (int8_t)h[6];
    return ESP_OK;
}

esp_err_t bme280_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = BME280_I2C_ADDR,
        .scl_speed_hz    = BME280_SCL_HZ,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add dev");

    uint8_t id = 0;
    ESP_RETURN_ON_ERROR(read_regs(BME280_REG_ID, &id, 1), TAG, "chip id");
    if (id != BME280_CHIP_ID) {
        ESP_LOGE(TAG, "unexpected chip id 0x%02X (want 0x%02X)", id, BME280_CHIP_ID);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_RETURN_ON_ERROR(load_calibration(), TAG, "cal");

    /* Oversampling x1 on all channels, normal mode, 1 s standby, filter off.
     * ctrl_hum must be written before ctrl_meas for osrs_h to take effect. */
    ESP_RETURN_ON_ERROR(write_reg(BME280_REG_CTRL_HUM,  0x01), TAG, "ctrl_hum");
    ESP_RETURN_ON_ERROR(write_reg(BME280_REG_CTRL_MEAS, (1u<<5) | (1u<<2) | 0x03), TAG, "ctrl_meas");
    ESP_RETURN_ON_ERROR(write_reg(BME280_REG_CONFIG,    (5u<<5)), TAG, "config");
    return ESP_OK;
}

/* Bosch reference compensation (int32 for T/H, int64 for P). */
static int32_t compensate_T(int32_t adc_T)
{
    int32_t var1 = ((((adc_T >> 3) - ((int32_t)s_cal.T1 << 1))) * ((int32_t)s_cal.T2)) >> 11;
    int32_t var2 = (((((adc_T >> 4) - ((int32_t)s_cal.T1)) *
                     ((adc_T >> 4) - ((int32_t)s_cal.T1))) >> 12) *
                   ((int32_t)s_cal.T3)) >> 14;
    s_t_fine = var1 + var2;
    return (s_t_fine * 5 + 128) >> 8; /* 0.01 °C */
}

static uint32_t compensate_P(int32_t adc_P)
{
    int64_t var1 = ((int64_t)s_t_fine) - 128000;
    int64_t var2 = var1 * var1 * (int64_t)s_cal.P6;
    var2 = var2 + ((var1 * (int64_t)s_cal.P5) << 17);
    var2 = var2 + (((int64_t)s_cal.P4) << 35);
    var1 = ((var1 * var1 * (int64_t)s_cal.P3) >> 8) + ((var1 * (int64_t)s_cal.P2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)s_cal.P1) >> 33;
    if (var1 == 0) return 0;
    int64_t p = 1048576 - adc_P;
    p = (((p << 31) - var2) * 3125) / var1;
    var1 = (((int64_t)s_cal.P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)s_cal.P8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((int64_t)s_cal.P7) << 4);
    return (uint32_t)p; /* Q24.8 Pa */
}

static uint32_t compensate_H(int32_t adc_H)
{
    int32_t v = s_t_fine - (int32_t)76800;
    v = (((((adc_H << 14) - (((int32_t)s_cal.H4) << 20) - (((int32_t)s_cal.H5) * v)) +
          (int32_t)16384) >> 15) *
         (((((((v * ((int32_t)s_cal.H6)) >> 10) *
              (((v * ((int32_t)s_cal.H3)) >> 11) + (int32_t)32768)) >> 10) +
            (int32_t)2097152) *
           ((int32_t)s_cal.H2) + 8192) >> 14));
    v = v - (((((v >> 15) * (v >> 15)) >> 7) * ((int32_t)s_cal.H1) >> 4));
    if (v < 0) v = 0;
    if (v > 419430400) v = 419430400;
    return (uint32_t)(v >> 12); /* Q22.10 %RH */
}

esp_err_t bme280_read(bme280_data_t *out)
{
    uint8_t d[8];
    ESP_RETURN_ON_ERROR(read_regs(BME280_REG_DATA, d, sizeof(d)), TAG, "data");

    int32_t adc_P = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | (d[2] >> 4);
    int32_t adc_T = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | (d[5] >> 4);
    int32_t adc_H = ((int32_t)d[6] << 8)  |  (int32_t)d[7];

    int32_t  T = compensate_T(adc_T);   /* must run first; sets s_t_fine */
    uint32_t P = compensate_P(adc_P);   /* Pa Q24.8 */
    uint32_t H = compensate_H(adc_H);   /* %RH Q22.10 */

    if (T >  32767) T =  32767;
    if (T < -32768) T = -32768;
    out->temp_x100 = (int16_t)T;

    /* Humidity Q22.10 %RH → 1/100 %: multiply by 100, divide by 1024 with rounding. */
    uint32_t h_x100 = (uint32_t)(((uint64_t)H * 100u + 512u) >> 10);
    if (h_x100 > 10000u) h_x100 = 10000u;
    out->hum_x100 = (uint16_t)h_x100;

    /* Pressure Pa Q24.8 → 1/10 hPa: 1/10 hPa = Pa/1000. */
    uint64_t p_x10 = ((uint64_t)P + 128000u) / 256000u;
    if (p_x10 > 65535u) p_x10 = 65535u;
    out->press_x10 = (uint16_t)p_x10;
    return ESP_OK;
}
