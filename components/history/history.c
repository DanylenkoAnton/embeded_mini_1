#include "history.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "history";

static record_t         s_buf[HISTORY_CAPACITY];
static size_t           s_head;     /* index where the next record will be written */
static size_t           s_count;    /* number of valid records (<= CAPACITY) */
static SemaphoreHandle_t s_mtx;

esp_err_t history_init(void)
{
    s_mtx = xSemaphoreCreateMutex();
    if (s_mtx == NULL) return ESP_ERR_NO_MEM;
    s_head = 0;
    s_count = 0;
    memset(s_buf, 0, sizeof(s_buf));
    ESP_LOGI(TAG, "history ready (cap=%u, record=%u B)",
             (unsigned)HISTORY_CAPACITY, (unsigned)sizeof(record_t));
    return ESP_OK;
}

void history_add(const record_t *r)
{
    if (r == NULL) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_buf[s_head] = *r;
    s_head = (s_head + 1) % HISTORY_CAPACITY;
    if (s_count < HISTORY_CAPACITY) s_count++;
    xSemaphoreGive(s_mtx);
}

void history_clear(void)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_head = 0;
    s_count = 0;
    xSemaphoreGive(s_mtx);
}

size_t history_count(void)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    size_t c = s_count;
    xSemaphoreGive(s_mtx);
    return c;
}

size_t history_capacity(void)
{
    return HISTORY_CAPACITY;
}

bool history_get_newest_first(size_t idx, record_t *out)
{
    bool ok = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (idx < s_count) {
        /* Newest sits at s_head-1. */
        size_t pos = (s_head + HISTORY_CAPACITY - 1 - idx) % HISTORY_CAPACITY;
        *out = s_buf[pos];
        ok = true;
    }
    xSemaphoreGive(s_mtx);
    return ok;
}

bool history_get_oldest_first(size_t idx, record_t *out)
{
    bool ok = false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (idx < s_count) {
        size_t tail = (s_head + HISTORY_CAPACITY - s_count) % HISTORY_CAPACITY;
        size_t pos = (tail + idx) % HISTORY_CAPACITY;
        *out = s_buf[pos];
        ok = true;
    }
    xSemaphoreGive(s_mtx);
    return ok;
}
