#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_adc/adc_continuous.h"
#include "driver/uart.h"
#include "esp_log.h"

#define ADC_UNIT                ADC_UNIT_1
#define ADC_CHANNEL             ADC_CHANNEL_3        // GPIO4 on ESP32-S3
#define ADC_ATTEN               ADC_ATTEN_DB_12
#define ADC_BIT_WIDTH           SOC_ADC_DIGI_MAX_BITWIDTH
#define ADC_OUTPUT_TYPE         ADC_DIGI_OUTPUT_FORMAT_TYPE2
#define ADC_SAMPLE_FREQ_HZ      20000
#define ADC_FRAME_SIZE          256
#define ADC_POOL_SIZE           1024

#define UART_PORT               UART_NUM_0
#define UART_BAUD_RATE          115200
#define UART_TX_PIN             UART_PIN_NO_CHANGE
#define UART_RX_PIN             UART_PIN_NO_CHANGE
#define UART_TX_BUF_SIZE        2048
#define UART_RX_BUF_SIZE        0

static const char *TAG = "ADC_UART_DMA";

static adc_continuous_handle_t adc_handle = NULL;
static TaskHandle_t adc_task_handle = NULL;

static bool IRAM_ATTR adc_conv_done_cb(adc_continuous_handle_t handle,
                                       const adc_continuous_evt_data_t *edata,
                                       void *user_data)
{
    BaseType_t mustYield = pdFALSE;
    vTaskNotifyGiveFromISR(adc_task_handle, &mustYield);
    return mustYield == pdTRUE;
}

static void adc_dma_init(void)
{
    adc_continuous_handle_cfg_t pool_cfg = {
        .max_store_buf_size = ADC_POOL_SIZE,
        .conv_frame_size    = ADC_FRAME_SIZE,
    };
    ESP_ERROR_CHECK(adc_continuous_new_handle(&pool_cfg, &adc_handle));

    adc_digi_pattern_config_t pattern = {
        .atten      = ADC_ATTEN,
        .channel    = ADC_CHANNEL,
        .unit       = ADC_UNIT,
        .bit_width  = ADC_BIT_WIDTH,
    };

    adc_continuous_config_t dig_cfg = {
        .sample_freq_hz = ADC_SAMPLE_FREQ_HZ,
        .conv_mode      = ADC_CONV_SINGLE_UNIT_1,
        .format         = ADC_OUTPUT_TYPE,
        .pattern_num    = 1,
        .adc_pattern    = &pattern,
    };
    ESP_ERROR_CHECK(adc_continuous_config(adc_handle, &dig_cfg));

    adc_continuous_evt_cbs_t cbs = {
        .on_conv_done = adc_conv_done_cb,
    };
    ESP_ERROR_CHECK(adc_continuous_register_event_callbacks(adc_handle, &cbs, NULL));
}

static void uart_dma_init(void)
{
    uart_config_t uart_cfg = {
        .baud_rate  = UART_BAUD_RATE,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(UART_PORT, 256, UART_TX_BUF_SIZE, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_PORT, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT, UART_TX_PIN, UART_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
}

static void adc_read_task(void *arg)
{
    uint8_t  buf[ADC_FRAME_SIZE] = {0};
    char     line[64];
    uint32_t bytes_read = 0;

    ESP_ERROR_CHECK(adc_continuous_start(adc_handle));

    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        esp_err_t ret = adc_continuous_read(adc_handle, buf, ADC_FRAME_SIZE,
                                            &bytes_read, 0);
        if (ret == ESP_OK && bytes_read > 0) {
            uint32_t sum = 0;
            uint32_t cnt = 0;
            for (uint32_t i = 0; i < bytes_read; i += SOC_ADC_DIGI_RESULT_BYTES) {
                adc_digi_output_data_t *p = (adc_digi_output_data_t *)&buf[i];
                if (p->type2.channel == ADC_CHANNEL) {
                    sum += p->type2.data;
                    cnt++;
                }
            }
            if (cnt > 0) {
                uint32_t avg = sum / cnt;
                int len = snprintf(line, sizeof(line),
                                   "ADC[CH%d] = %lu (raw)\r\n",
                                   ADC_CHANNEL, (unsigned long)avg);
                uart_write_bytes(UART_PORT, line, len);
            }
        } else if (ret != ESP_ERR_TIMEOUT) {
            ESP_LOGE(TAG, "adc_continuous_read failed: %d", ret);
        }

        vTaskDelay(pdMS_TO_TICKS(200));
        adc_continuous_flush_pool(adc_handle);
    }
}

void app_main(void)
{
    uart_dma_init();
    adc_dma_init();

    xTaskCreate(adc_read_task, "adc_read_task", 4096, NULL, 5, &adc_task_handle);
}
