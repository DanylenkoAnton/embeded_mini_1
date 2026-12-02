#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "bme280.h"
#include "ds1307.h"
#include "encoder.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "history.h"
#include "i2c_bus.h"
#include "ssd1306.h"
#include "uart_cmd.h"

static const char *TAG = "weather";

/* ---------- configuration ------------------------------------------------- */

#define IDLE_TIMEOUT_MS         30000
#define SCREEN_REFRESH_MS       250
#define DEFAULT_LOG_INTERVAL_S  60

static const uint32_t s_interval_options_s[] = {
    1, 5, 10, 30, 60, 300, 600, 1800, 3600
};
#define N_INTERVALS (sizeof(s_interval_options_s) / sizeof(s_interval_options_s[0]))

/* ---------- UI state ------------------------------------------------------ */

typedef enum {
    UI_BROWSE = 0,
    UI_HIST,
    UI_INTERVAL,
    UI_TIME,
    UI_CLEAR,
} ui_mode_t;

typedef enum {
    MENU_MAIN = 0,
    MENU_HISTORY,
    MENU_INTERVAL,
    MENU_SET_TIME,
    MENU_CLEAR_LOG,
    MENU_COUNT
} menu_item_t;

static const char *const s_menu_labels[MENU_COUNT] = {
    "MAIN", "HISTORY", "INTERVAL", "SET TIME", "CLEAR LOG"
};

typedef enum {
    FIELD_YEAR = 0, FIELD_MONTH, FIELD_DAY,
    FIELD_HOUR, FIELD_MINUTE, FIELD_SECOND,
    FIELD_COUNT
} time_field_t;

/* ---------- global app state --------------------------------------------- */

static ui_mode_t   s_ui = UI_BROWSE;
static menu_item_t s_menu = MENU_MAIN;
static size_t      s_hist_idx;
static uint8_t     s_interval_idx;
static uint32_t    s_log_interval_s = DEFAULT_LOG_INTERVAL_S;
static int64_t     s_last_log_us;
static int64_t     s_last_activity_us;

static ds1307_time_t s_edit_time;
static time_field_t  s_edit_field = FIELD_YEAR;

static int         s_confirm_yes;

static ds1307_time_t s_rtc;
static bool          s_rtc_ok;
static bool          s_rtc_running;

static bme280_data_t s_sensor;
static bool          s_sensor_ok;

/* ---------- helpers ------------------------------------------------------ */

static int64_t now_us(void) { return esp_timer_get_time(); }

static void bump_activity(void) { s_last_activity_us = now_us(); }

static int interval_index_for(uint32_t s)
{
    for (size_t i = 0; i < N_INTERVALS; i++) {
        if (s_interval_options_s[i] == s) return (int)i;
    }
    return 4; /* 60 s */
}

static void format_interval(uint32_t s, char *out, size_t n)
{
    if (s < 60) {
        snprintf(out, n, "%u S", (unsigned)s);
    } else if (s < 3600) {
        snprintf(out, n, "%u MIN", (unsigned)(s / 60));
    } else {
        snprintf(out, n, "%u H", (unsigned)(s / 3600));
    }
}

static uint8_t days_in(uint16_t y, uint8_t m)
{
    static const uint8_t t[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1 || m > 12) return 31;
    if (m == 2) {
        bool leap = ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
        return leap ? 29 : 28;
    }
    return t[m - 1];
}

static void clamp_edit_day(void)
{
    uint8_t max = days_in(s_edit_time.year, s_edit_time.month);
    if (s_edit_time.date > max) s_edit_time.date = max;
    if (s_edit_time.date < 1)   s_edit_time.date = 1;
}

static int wrap_add(int v, int d, int lo, int hi)
{
    int range = hi - lo + 1;
    v = v + d;
    while (v < lo) v += range;
    while (v > hi) v -= range;
    return v;
}

/* ---------- drawing ------------------------------------------------------ */

static void draw_line(uint8_t page, const char *s)
{
    char buf[17];
    size_t n = strnlen(s, 16);
    memcpy(buf, s, n);
    while (n < 16) buf[n++] = ' ';
    buf[16] = '\0';
    ssd1306_draw_text(page, 0, buf, 1);
}

static void draw_menu_footer(const char *label)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "< %-10s >", label);
    draw_line(7, buf);
}

static void draw_browse(void)
{
    char line1[32];
    if (!s_rtc_ok) {
        snprintf(line1, sizeof(line1), "RTC ERROR");
    } else if (!s_rtc_running) {
        snprintf(line1, sizeof(line1), "RTC STOPPED");
    } else {
        snprintf(line1, sizeof(line1), "%04u-%02u-%02u",
                 s_rtc.year, s_rtc.month, s_rtc.date);
    }
    draw_line(0, line1);

    char line2[32];
    if (s_rtc_ok) {
        snprintf(line2, sizeof(line2), "%s %02u:%02u:%02u",
                 ds1307_day_abbrev(s_rtc.day_of_week),
                 s_rtc.hour, s_rtc.minute, s_rtc.second);
    } else {
        line2[0] = '\0';
    }
    draw_line(1, line2);

    char tl[32], hl[32], pl[32];
    if (s_sensor_ok) {
        int t = s_sensor.temp_x100;
        int neg = t < 0;
        int ta = neg ? -t : t;
        snprintf(tl, sizeof(tl), "T  %s%d.%02d'C",
                 neg ? "-" : "", ta / 100, ta % 100);
        snprintf(hl, sizeof(hl), "H  %u.%02u %%",
                 s_sensor.hum_x100 / 100, s_sensor.hum_x100 % 100);
        snprintf(pl, sizeof(pl), "P  %u.%u hPa",
                 s_sensor.press_x10 / 10, s_sensor.press_x10 % 10);
    } else {
        snprintf(tl, sizeof(tl), "SENSOR ERROR");
        hl[0] = '\0';
        pl[0] = '\0';
    }
    draw_line(3, tl);
    draw_line(4, hl);
    draw_line(5, pl);

    draw_menu_footer(s_menu_labels[s_menu]);
}

static void draw_history(void)
{
    draw_line(0, "HISTORY");
    size_t total = history_count();
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "%u/%u", (unsigned)(total ? s_hist_idx + 1 : 0),
             (unsigned)total);
    draw_line(1, hdr);

    record_t r;
    if (total == 0 || !history_get_newest_first(s_hist_idx, &r)) {
        draw_line(3, "(empty)");
        draw_line(4, "");
        draw_line(5, "");
        draw_line(6, "");
        draw_menu_footer("BACK");
        return;
    }

    char dl[32];
    if (r.timestamp == 0) {
        snprintf(dl, sizeof(dl), "TIME UNKNOWN");
    } else {
        ds1307_time_t t;
        ds1307_from_unix(r.timestamp, &t);
        snprintf(dl, sizeof(dl), "%02u-%02u %02u:%02u:%02u",
                 t.month, t.date, t.hour, t.minute, t.second);
    }
    draw_line(3, dl);

    char tl[32], hl[32], pl[32];
    int t = r.temp_x100, neg = t < 0;
    int ta = neg ? -t : t;
    snprintf(tl, sizeof(tl), "T  %s%d.%02d'C", neg ? "-" : "", ta / 100, ta % 100);
    snprintf(hl, sizeof(hl), "H  %u.%02u %%", r.hum_x100 / 100, r.hum_x100 % 100);
    snprintf(pl, sizeof(pl), "P  %u.%u hPa", r.press_x10 / 10, r.press_x10 % 10);
    draw_line(4, tl);
    draw_line(5, hl);
    draw_line(6, pl);

    draw_menu_footer("BACK");
}

static void draw_interval(void)
{
    draw_line(0, "INTERVAL");
    draw_line(1, "");
    char v[16];
    format_interval(s_interval_options_s[s_interval_idx], v, sizeof(v));
    char line[32];
    snprintf(line, sizeof(line), "< %-10s >", v);
    draw_line(3, line);
    draw_line(4, "");
    draw_line(5, "ROT: CHANGE");
    draw_line(6, "PRESS: SAVE");
    draw_line(7, "");
}

static void draw_time_edit(void)
{
    draw_line(0, "SET TIME");

    char date_line[32], time_line[32];
    snprintf(date_line, sizeof(date_line), "%04u-%02u-%02u",
             s_edit_time.year, s_edit_time.month, s_edit_time.date);
    snprintf(time_line, sizeof(time_line), "%02u:%02u:%02u",
             s_edit_time.hour, s_edit_time.minute, s_edit_time.second);
    draw_line(2, date_line);
    draw_line(3, time_line);

    char caret[17];
    memset(caret, ' ', sizeof(caret));
    caret[16] = '\0';
    static const uint8_t date_cols[3] = {0, 5, 8};
    static const uint8_t date_lens[3] = {4, 2, 2};
    static const uint8_t time_cols[3] = {0, 3, 6};
    static const uint8_t time_lens[3] = {2, 2, 2};
    if (s_edit_field <= FIELD_DAY) {
        uint8_t c = date_cols[s_edit_field];
        for (int i = 0; i < date_lens[s_edit_field]; i++) caret[c + i] = '-';
    }
    draw_line(4, caret);

    memset(caret, ' ', 16);
    caret[16] = '\0';
    if (s_edit_field >= FIELD_HOUR) {
        int k = s_edit_field - FIELD_HOUR;
        uint8_t c = time_cols[k];
        for (int i = 0; i < time_lens[k]; i++) caret[c + i] = '-';
    }
    draw_line(5, caret);

    draw_line(6, "ROT:CHG PRESS:NXT");
    draw_line(7, "");
}

static void draw_clear_confirm(void)
{
    draw_line(0, "CLEAR LOG?");
    draw_line(1, "");
    draw_line(3, "");
    char line[32];
    snprintf(line, sizeof(line), "< %-10s >", s_confirm_yes ? "YES" : "NO");
    draw_line(4, line);
    draw_line(5, "");
    draw_line(6, "ROT: CHANGE");
    draw_line(7, "PRESS: APPLY");
}

static void redraw(void)
{
    switch (s_ui) {
    case UI_BROWSE:    draw_browse(); break;
    case UI_HIST:      draw_history(); break;
    case UI_INTERVAL:  draw_interval(); break;
    case UI_TIME:      draw_time_edit(); break;
    case UI_CLEAR:     draw_clear_confirm(); break;
    }
}

/* ---------- RTC + sensor acquisition ------------------------------------- */

static void refresh_rtc(void)
{
    static uint8_t last_second = 0xFF;
    static int64_t last_change_us = 0;

    ds1307_time_t t;
    if (ds1307_read(&t) != ESP_OK) {
        s_rtc_ok = false;
        s_rtc_running = false;
        return;
    }
    s_rtc = t;
    s_rtc_ok = true;

    if (t.second != last_second) {
        last_second = t.second;
        last_change_us = now_us();
        s_rtc_running = true;
    } else if (now_us() - last_change_us > 2 * 1000 * 1000) {
        s_rtc_running = false;
    }
}

static void refresh_sensor(void)
{
    bme280_data_t d;
    if (bme280_read(&d) == ESP_OK) {
        s_sensor = d;
        s_sensor_ok = true;
    } else {
        s_sensor_ok = false;
    }
}

/* ---------- logging ------------------------------------------------------ */

static void maybe_log_record(void)
{
    int64_t now = now_us();
    if (now - s_last_log_us < (int64_t)s_log_interval_s * 1000000) return;
    if (!s_sensor_ok) return;
    s_last_log_us = now;

    record_t r = {
        .timestamp = (s_rtc_ok && s_rtc_running) ? ds1307_to_unix(&s_rtc) : 0,
        .temp_x100 = s_sensor.temp_x100,
        .hum_x100  = s_sensor.hum_x100,
        .press_x10 = s_sensor.press_x10,
    };
    history_add(&r);
    ESP_LOGI(TAG, "log ts=%lu T=%d.%02d H=%u.%02u P=%u.%u (count=%u)",
             (unsigned long)r.timestamp,
             r.temp_x100 / 100, (r.temp_x100 < 0 ? -r.temp_x100 : r.temp_x100) % 100,
             r.hum_x100 / 100, r.hum_x100 % 100,
             r.press_x10 / 10, r.press_x10 % 10,
             (unsigned)history_count());
}

/* ---------- encoder event handling --------------------------------------- */

static void handle_browse(enc_event_t ev)
{
    switch (ev) {
    case ENC_CW:
        s_menu = (s_menu + 1) % MENU_COUNT;
        break;
    case ENC_CCW:
        s_menu = (s_menu + MENU_COUNT - 1) % MENU_COUNT;
        break;
    case ENC_PRESS:
        switch (s_menu) {
        case MENU_MAIN: break;
        case MENU_HISTORY:
            s_hist_idx = 0;
            s_ui = UI_HIST;
            break;
        case MENU_INTERVAL:
            s_interval_idx = interval_index_for(s_log_interval_s);
            s_ui = UI_INTERVAL;
            break;
        case MENU_SET_TIME:
            s_edit_time = s_rtc_ok ? s_rtc :
                (ds1307_time_t){.year=2026,.month=1,.date=1,
                                .hour=0,.minute=0,.second=0,.day_of_week=5};
            s_edit_field = FIELD_YEAR;
            s_ui = UI_TIME;
            break;
        case MENU_CLEAR_LOG:
            s_confirm_yes = 0;
            s_ui = UI_CLEAR;
            break;
        default: break;
        }
        break;
    }
}

static void handle_history(enc_event_t ev)
{
    size_t total = history_count();
    switch (ev) {
    case ENC_CW:
        if (total > 0 && s_hist_idx + 1 < total) s_hist_idx++;
        break;
    case ENC_CCW:
        if (s_hist_idx > 0) s_hist_idx--;
        break;
    case ENC_PRESS:
        s_ui = UI_BROWSE;
        break;
    }
}

static void handle_interval(enc_event_t ev)
{
    switch (ev) {
    case ENC_CW:
        if (s_interval_idx + 1 < N_INTERVALS) s_interval_idx++;
        break;
    case ENC_CCW:
        if (s_interval_idx > 0) s_interval_idx--;
        break;
    case ENC_PRESS:
        s_log_interval_s = s_interval_options_s[s_interval_idx];
        s_last_log_us = 0;
        ESP_LOGI(TAG, "interval set to %u s", (unsigned)s_log_interval_s);
        s_ui = UI_BROWSE;
        break;
    }
}

static void handle_time_edit(enc_event_t ev)
{
    int d = (ev == ENC_CW) ? 1 : (ev == ENC_CCW) ? -1 : 0;
    if (d) {
        switch (s_edit_field) {
        case FIELD_YEAR:   s_edit_time.year = (uint16_t)wrap_add(s_edit_time.year, d, 2000, 2099); break;
        case FIELD_MONTH:  s_edit_time.month = (uint8_t)wrap_add(s_edit_time.month, d, 1, 12); break;
        case FIELD_DAY:    s_edit_time.date  = (uint8_t)wrap_add(s_edit_time.date, d, 1, days_in(s_edit_time.year, s_edit_time.month)); break;
        case FIELD_HOUR:   s_edit_time.hour   = (uint8_t)wrap_add(s_edit_time.hour, d, 0, 23); break;
        case FIELD_MINUTE: s_edit_time.minute = (uint8_t)wrap_add(s_edit_time.minute, d, 0, 59); break;
        case FIELD_SECOND: s_edit_time.second = (uint8_t)wrap_add(s_edit_time.second, d, 0, 59); break;
        default: break;
        }
        clamp_edit_day();
        return;
    }
    if (s_edit_field + 1 < FIELD_COUNT) {
        s_edit_field++;
        clamp_edit_day();
    } else {
        if (ds1307_write(&s_edit_time) == ESP_OK) {
            ESP_LOGI(TAG, "RTC set to %04u-%02u-%02u %02u:%02u:%02u",
                     s_edit_time.year, s_edit_time.month, s_edit_time.date,
                     s_edit_time.hour, s_edit_time.minute, s_edit_time.second);
        } else {
            ESP_LOGE(TAG, "ds1307_write failed");
        }
        s_ui = UI_BROWSE;
    }
}

static void handle_clear(enc_event_t ev)
{
    switch (ev) {
    case ENC_CW:
    case ENC_CCW:
        s_confirm_yes = !s_confirm_yes;
        break;
    case ENC_PRESS:
        if (s_confirm_yes) {
            history_clear();
            ESP_LOGI(TAG, "history cleared");
        }
        s_ui = UI_BROWSE;
        break;
    }
}

static void drain_encoder_events(void)
{
    QueueHandle_t q = encoder_queue();
    enc_event_t ev;
    while (q != NULL && xQueueReceive(q, &ev, 0) == pdTRUE) {
        bump_activity();
        switch (s_ui) {
        case UI_BROWSE:   handle_browse(ev); break;
        case UI_HIST:     handle_history(ev); break;
        case UI_INTERVAL: handle_interval(ev); break;
        case UI_TIME:     handle_time_edit(ev); break;
        case UI_CLEAR:    handle_clear(ev); break;
        }
    }
}

static void maybe_idle_timeout(void)
{
    if (s_ui == UI_BROWSE) return;
    if (now_us() - s_last_activity_us > (int64_t)IDLE_TIMEOUT_MS * 1000) {
        s_ui = UI_BROWSE;
        ESP_LOGI(TAG, "idle timeout; back to main");
    }
}

/* ---------- UART callbacks ----------------------------------------------- */

static bool uart_get_now(ds1307_time_t *when, int16_t *t, uint16_t *h, uint16_t *p)
{
    if (!s_rtc_ok || !s_sensor_ok) return false;
    *when = s_rtc;
    *t = s_sensor.temp_x100;
    *h = s_sensor.hum_x100;
    *p = s_sensor.press_x10;
    return true;
}

static bool uart_set_time(const ds1307_time_t *when)
{
    if (ds1307_write(when) != ESP_OK) return false;
    ESP_LOGI(TAG, "RTC set via UART");
    return true;
}

static void uart_dump_history(void)
{
    size_t n = history_count();
    for (size_t i = 0; i < n; i++) {
        record_t r;
        if (!history_get_oldest_first(i, &r)) continue;
        if (r.timestamp == 0) {
            printf("%u,0,,", (unsigned)i);
        } else {
            ds1307_time_t t;
            ds1307_from_unix(r.timestamp, &t);
            printf("%u,%lu,%04u-%02u-%02u %02u:%02u:%02u,",
                   (unsigned)i, (unsigned long)r.timestamp,
                   t.year, t.month, t.date, t.hour, t.minute, t.second);
        }
        int temp = r.temp_x100;
        int neg = temp < 0;
        int ta = neg ? -temp : temp;
        printf("%s%d.%02d,%u.%02u,%u.%u\r\n",
               neg ? "-" : "", ta / 100, ta % 100,
               r.hum_x100 / 100, r.hum_x100 % 100,
               r.press_x10 / 10, r.press_x10 % 10);
    }
}

static void uart_clear_history_cb(void)
{
    history_clear();
    ESP_LOGI(TAG, "history cleared via UART");
}

/* ---------- init + main loop --------------------------------------------- */

static void init_all(void)
{
    ESP_ERROR_CHECK(i2c_bus_init());

    if (ssd1306_init(i2c_bus_handle()) != ESP_OK) {
        ESP_LOGE(TAG, "ssd1306 init failed");
    }

    ds1307_time_t fallback = {
        .year = 2026, .month = 1, .date = 1, .day_of_week = 5,
        .hour = 0, .minute = 0, .second = 0,
    };
    if (ds1307_init(i2c_bus_handle(), &fallback) != ESP_OK) {
        ESP_LOGE(TAG, "ds1307 init failed");
    }

    if (bme280_init(i2c_bus_handle()) != ESP_OK) {
        ESP_LOGE(TAG, "bme280 init failed");
    }

    ESP_ERROR_CHECK(history_init());
    ESP_ERROR_CHECK(encoder_init());

    uart_cmd_callbacks_t cbs = {
        .get_now       = uart_get_now,
        .set_time      = uart_set_time,
        .dump_history  = uart_dump_history,
        .clear_history = uart_clear_history_cb,
    };
    ESP_ERROR_CHECK(uart_cmd_init(&cbs));

    s_interval_idx = interval_index_for(s_log_interval_s);
    s_last_activity_us = now_us();
}

void app_main(void)
{
    init_all();
    ssd1306_clear();

    TickType_t last = xTaskGetTickCount();
    while (1) {
        refresh_rtc();
        refresh_sensor();
        maybe_log_record();
        drain_encoder_events();
        maybe_idle_timeout();

        ssd1306_clear();
        redraw();

        vTaskDelayUntil(&last, pdMS_TO_TICKS(SCREEN_REFRESH_MS));
    }
}
