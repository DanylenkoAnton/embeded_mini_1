#include "encoder.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

static const char *TAG = "encoder";

#define ENC_QUEUE_LEN           16
#define ENC_DEBOUNCE_US         2000      /* rotation edge debounce */
#define BTN_DEBOUNCE_US         30000     /* button debounce */

static QueueHandle_t s_queue;

static volatile int64_t s_last_clk_us;
static volatile int64_t s_last_btn_us;
static volatile int      s_last_btn_level = 1;

static void IRAM_ATTR clk_isr(void *arg)
{
    (void)arg;
    int64_t now = esp_timer_get_time();
    if (now - s_last_clk_us < ENC_DEBOUNCE_US) {
        return;
    }
    s_last_clk_us = now;

    /* We trigger on CLK falling edges only (see gpio_config below).
     * At the falling edge, DT level tells the direction. */
    int dt = gpio_get_level(ENCODER_DT_GPIO);
    enc_event_t ev = (dt != 0) ? ENC_CW : ENC_CCW;
    BaseType_t hp = pdFALSE;
    xQueueSendFromISR(s_queue, &ev, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static void IRAM_ATTR sw_isr(void *arg)
{
    (void)arg;
    int64_t now = esp_timer_get_time();
    if (now - s_last_btn_us < BTN_DEBOUNCE_US) {
        return;
    }
    int level = gpio_get_level(ENCODER_SW_GPIO);
    if (level == s_last_btn_level) {
        return;
    }
    s_last_btn_level = level;
    s_last_btn_us = now;
    /* Report a press on the active-low falling edge. */
    if (level == 0) {
        enc_event_t ev = ENC_PRESS;
        BaseType_t hp = pdFALSE;
        xQueueSendFromISR(s_queue, &ev, &hp);
        if (hp) portYIELD_FROM_ISR();
    }
}

esp_err_t encoder_init(void)
{
    s_queue = xQueueCreate(ENC_QUEUE_LEN, sizeof(enc_event_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    gpio_config_t clk_cfg = {
        .pin_bit_mask = 1ULL << ENCODER_CLK_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&clk_cfg), TAG, "clk cfg");

    gpio_config_t dt_cfg = {
        .pin_bit_mask = 1ULL << ENCODER_DT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&dt_cfg), TAG, "dt cfg");

    gpio_config_t sw_cfg = {
        .pin_bit_mask = 1ULL << ENCODER_SW_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&sw_cfg), TAG, "sw cfg");

    /* install_isr_service may already be installed by another component. */
    esp_err_t e = gpio_install_isr_service(0);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return e;
    }
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(ENCODER_CLK_GPIO, clk_isr, NULL), TAG, "clk isr");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(ENCODER_SW_GPIO,  sw_isr,  NULL), TAG, "sw isr");

    ESP_LOGI(TAG, "encoder ready (CLK=%d DT=%d SW=%d)",
             ENCODER_CLK_GPIO, ENCODER_DT_GPIO, ENCODER_SW_GPIO);
    return ESP_OK;
}

QueueHandle_t encoder_queue(void)
{
    return s_queue;
}
