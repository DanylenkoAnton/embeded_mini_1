#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define ENCODER_CLK_GPIO    4
#define ENCODER_DT_GPIO     5
#define ENCODER_SW_GPIO     6

typedef enum {
    ENC_CW,
    ENC_CCW,
    ENC_PRESS,
} enc_event_t;

esp_err_t encoder_init(void);

/* Returns the event queue created by encoder_init(). Items are enc_event_t. */
QueueHandle_t encoder_queue(void);
