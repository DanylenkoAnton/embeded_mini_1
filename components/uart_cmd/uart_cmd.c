#include "uart_cmd.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "uart_cmd";

#define UART_PORT       UART_NUM_0
#define UART_BAUD       115200
#define UART_RX_BUF     512
#define CMD_LINE_MAX        128

static uart_cmd_callbacks_t s_cb;

static void trim_tail(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n-1] == ' ' || s[n-1] == '\t' ||
                     s[n-1] == '\r' || s[n-1] == '\n')) {
        s[--n] = '\0';
    }
}

static void print_help(void)
{
    printf("\r\n");
    printf("Commands:\r\n");
    printf("  HELP                          - this message\r\n");
    printf("  GET                           - current reading\r\n");
    printf("  SET YYYY-MM-DD HH:MM:SS       - set RTC\r\n");
    printf("  DUMP                          - dump history as CSV\r\n");
    printf("  CLEAR                         - clear history\r\n");
}

static void handle_get(void)
{
    ds1307_time_t t;
    int16_t temp; uint16_t hum, press;
    if (s_cb.get_now == NULL || !s_cb.get_now(&t, &temp, &hum, &press)) {
        printf("ERR: sensor/RTC unavailable\r\n");
        return;
    }
    printf("%04u-%02u-%02u %02u:%02u:%02u  T=%d.%02d C  H=%u.%02u %%  P=%u.%u hPa\r\n",
           t.year, t.month, t.date, t.hour, t.minute, t.second,
           temp / 100, (temp < 0 ? -temp : temp) % 100,
           hum / 100, hum % 100,
           press / 10, press % 10);
}

static bool parse_set(const char *rest, ds1307_time_t *out)
{
    unsigned y, mo, d, h, mi, s;
    if (sscanf(rest, "%u-%u-%u %u:%u:%u", &y, &mo, &d, &h, &mi, &s) != 6) {
        return false;
    }
    if (y < 2000 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
        h > 23 || mi > 59 || s > 59) {
        return false;
    }
    out->year   = (uint16_t)y;
    out->month  = (uint8_t)mo;
    out->date   = (uint8_t)d;
    out->hour   = (uint8_t)h;
    out->minute = (uint8_t)mi;
    out->second = (uint8_t)s;
    out->day_of_week = 1; /* not used; written as-is but overwritten on next read */
    return true;
}

static void handle_set(const char *rest)
{
    ds1307_time_t t;
    if (!parse_set(rest, &t)) {
        printf("ERR: usage: SET YYYY-MM-DD HH:MM:SS\r\n");
        return;
    }
    if (s_cb.set_time == NULL || !s_cb.set_time(&t)) {
        printf("ERR: cannot set time\r\n");
        return;
    }
    printf("OK\r\n");
}

static void handle_dump(void)
{
    printf("idx,timestamp,datetime,temp_C,hum_pct,press_hPa\r\n");
    if (s_cb.dump_history != NULL) {
        s_cb.dump_history();
    }
}

static void handle_clear(void)
{
    if (s_cb.clear_history != NULL) {
        s_cb.clear_history();
    }
    printf("OK\r\n");
}

static void handle_line(char *line)
{
    trim_tail(line);
    /* Skip leading whitespace. */
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0') return;

    /* Uppercase the leading verb so commands are case-insensitive. */
    char verb[16] = {0};
    size_t i = 0;
    while (line[i] && line[i] != ' ' && i < sizeof(verb) - 1) {
        verb[i] = (char)toupper((unsigned char)line[i]);
        i++;
    }
    verb[i] = '\0';
    const char *rest = line + i;
    while (*rest == ' ') rest++;

    if      (strcmp(verb, "HELP")  == 0) print_help();
    else if (strcmp(verb, "GET")   == 0) handle_get();
    else if (strcmp(verb, "SET")   == 0) handle_set(rest);
    else if (strcmp(verb, "DUMP")  == 0) handle_dump();
    else if (strcmp(verb, "CLEAR") == 0) handle_clear();
    else printf("ERR: unknown command (try HELP)\r\n");
}

static void uart_task(void *arg)
{
    (void)arg;
    char line[CMD_LINE_MAX];
    size_t len = 0;

    printf("\r\nweather station ready, type HELP\r\n");

    while (1) {
        uint8_t ch;
        int n = uart_read_bytes(UART_PORT, &ch, 1, pdMS_TO_TICKS(100));
        if (n <= 0) continue;

        if (ch == '\r' || ch == '\n') {
            if (len > 0) {
                line[len] = '\0';
                handle_line(line);
                len = 0;
            }
        } else if (ch == 0x08 || ch == 0x7F) {   /* backspace / DEL */
            if (len > 0) len--;
        } else if (len < sizeof(line) - 1) {
            line[len++] = (char)ch;
        } else {
            /* Overflow: drop line */
            len = 0;
            printf("ERR: line too long\r\n");
        }
    }
}

esp_err_t uart_cmd_init(const uart_cmd_callbacks_t *cbs)
{
    if (cbs == NULL) return ESP_ERR_INVALID_ARG;
    s_cb = *cbs;

    uart_config_t cfg = {
        .baud_rate = UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    /* UART0 pins are already routed to the USB-serial bridge on the dev board,
     * so we do not reassign TX/RX here. */
    esp_err_t e = uart_driver_install(UART_PORT, UART_RX_BUF, 0, 0, NULL, 0);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return e;
    }
    ESP_RETURN_ON_ERROR(uart_param_config(UART_PORT, &cfg), TAG, "param");

    if (xTaskCreate(uart_task, "uart_cmd", 4096, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "uart_cmd ready @ %d baud", UART_BAUD);
    return ESP_OK;
}
