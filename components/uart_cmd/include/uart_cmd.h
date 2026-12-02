#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ds1307.h"
#include "esp_err.h"

/* Callbacks the application supplies so the UART component can answer commands
 * without owning application state. All callbacks run from the UART task. */
typedef struct {
    /* Fill in the current reading snapshot. Return false on sensor error. */
    bool (*get_now)(ds1307_time_t *when, int16_t *temp_x100,
                    uint16_t *hum_x100, uint16_t *press_x10);

    /* Apply a new wall-clock time from SET YYYY-MM-DD HH:MM:SS. */
    bool (*set_time)(const ds1307_time_t *when);

    /* Called by DUMP after the header; the callback should print each row. */
    void (*dump_history)(void);

    /* Clear the in-RAM history ring buffer. */
    void (*clear_history)(void);
} uart_cmd_callbacks_t;

esp_err_t uart_cmd_init(const uart_cmd_callbacks_t *cbs);
