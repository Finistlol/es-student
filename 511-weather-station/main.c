#include "api/api.h"
#include "api-callbacks.h"
#include "clock/clock.h"
#include "middleware/middleware.h"
#include "platform/platform.h"
#include "ui/ui.h"
#include "weather/weather.h"

#include <stdio.h>
#include <string.h>

static const char *const github_username = "Finistlol";

enum
{
    WEATHER_POLL_PERIOD_MS = 1000,
    DATE_LENGTH = 20, // «09.12.2026 Ср» и завершающий ноль
    TIME_LENGTH = 12  // «16:20:30» и завершающий ноль
};

// Экран прибора. Поле перерисовывается, только когда его данные изменились.
typedef struct
{
    ui_t ui;
    bool ready;
    bool sample_available;
    weather_sample_t sample;
    bool time_set;
    clock_datetime_t datetime;
} screen_t;

static screen_t screen;

static void screen_init(const display_mif_t *display)
{
    screen.ready = ui_init(&screen.ui, display, github_username);
}

static void screen_show_sample(const weather_sample_t *sample)
{
    bool available = sample != NULL;

    if (!screen.ready ||
        (available == screen.sample_available &&
         (!available || memcmp(sample, &screen.sample, sizeof screen.sample) == 0)))
        return;

    if (!ui_draw_measurements(&screen.ui, sample))
        return;

    screen.sample_available = available;
    if (available)
        screen.sample = *sample;
}

static void screen_show_clock(void)
{
    clock_datetime_t datetime;
    bool set = clock_get(&datetime);

    if (!screen.ready ||
        (set == screen.time_set &&
         (!set || memcmp(&datetime, &screen.datetime, sizeof datetime) == 0)))
        return;

    char date[DATE_LENGTH], time[TIME_LENGTH];
    if (set)
        clock_format(&datetime, date, sizeof date, time, sizeof time);
    if (!ui_draw_clock(&screen.ui, set ? date : NULL, set ? time : NULL))
        return;

    screen.time_set = set;
    if (set)
        screen.datetime = datetime;
}

int main(void)
{
    pif_t *pif = platform_init();
    middleware_t *middleware = middleware_init(pif);

    weather_init(&middleware->bme280);
    clock_init(&middleware->time);
    screen_init(&middleware->display);

    stdio_text_protocol_init();

    // Первый опрос — сразу, следующие — через период после прошлого опроса.
    uint64_t next_poll_ms = 0;
    while (1)
    {
        uint64_t now_ms = pif->time.now_ms(pif->time.context);
        if (now_ms >= next_poll_ms)
        {
            weather_poll();

            weather_sample_t sample;
            screen_show_sample(weather_get(&sample) ? &sample : NULL);
            next_poll_ms = now_ms + WEATHER_POLL_PERIOD_MS;
        }
        screen_show_clock();

        bool invalid_quotes;
        const command_t *command = stdio_text_protocol_handle_quoted(&invalid_quotes);
        if (command != NULL)
        {
            api_handle(command);
        }
        else if (invalid_quotes)
        {
            puts("ERR_ARGS");
        }
    }
}
