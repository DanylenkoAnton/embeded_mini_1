#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifndef HISTORY_CAPACITY
#define HISTORY_CAPACITY 1000   /* records, 10 bytes each → 10 KB */
#endif

#pragma pack(push, 1)
typedef struct {
    uint32_t timestamp;   /* Unix seconds, 0 = unknown */
    int16_t  temp_x100;   /* 1/100 °C */
    uint16_t hum_x100;    /* 1/100 % */
    uint16_t press_x10;   /* 1/10 hPa */
} record_t;
#pragma pack(pop)

_Static_assert(sizeof(record_t) == 10, "record_t must be 10 bytes");

esp_err_t history_init(void);
void      history_add(const record_t *r);
void      history_clear(void);
size_t    history_count(void);
size_t    history_capacity(void);

/* Fetch an entry by age: 0 = newest, 1 = next newest, ... count-1 = oldest.
 * Returns true on success, false if idx is out of range. */
bool      history_get_newest_first(size_t idx, record_t *out);

/* Fetch an entry in chronological (oldest-first) order. */
bool      history_get_oldest_first(size_t idx, record_t *out);
