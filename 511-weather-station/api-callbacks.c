#include "api/api-commands.h"
#include "api-callbacks.h"
#include "api-parser/api-parser.h"
#include "clock/clock.h"
#include "weather/weather.h"

#include <inttypes.h>
#include <stdio.h>

static void version_command(const command_t *command)
{
    if (command->argc != 0)
    {
        puts("ERR_ARGS");
        return;
    }

    puts("OK 511-weather-station");
}

// Десятые доли в текст: знак, целая часть, точка и одна цифра.
static void format_deci(int32_t deci, char *text, size_t size)
{
    bool negative = deci < 0;
    uint32_t digits = negative ? 0u - (uint32_t)deci : (uint32_t)deci;

    snprintf(text, size, "%s%" PRIu32 ".%" PRIu32, negative ? "-" : "", digits / 10u, digits % 10u);
}

static void measure_command(const command_t *command)
{
    if (command->argc != 0)
    {
        puts("ERR_ARGS");
        return;
    }

    // Показания берутся из последнего опроса: датчик команда не опрашивает.
    weather_sample_t sample;
    if (!weather_get(&sample))
    {
        puts("ERR_SENSOR");
        return;
    }

    char temperature[16], humidity[16];
    format_deci(sample.temperature_deci_c, temperature, sizeof temperature);
    format_deci((int32_t)sample.humidity_deci_pct, humidity, sizeof humidity);
    printf("OK %s C, %" PRIu32 " mm Hg, %s %%RH\n", temperature, sample.pressure_mm_hg, humidity);
}

static void time_set_command(const command_t *command)
{
    clock_datetime_t datetime;

    // Ошибочная команда ход часов не меняет: clock_set проверяет дату до записи.
    if (!api_parse_datetime(command, &datetime) || !clock_set(&datetime))
    {
        puts("ERR_ARGS");
        return;
    }

    puts("OK");
}

const api_command_t api_commands[] = {
    {"version", "show firmware name", version_command},
    {"measure", "show last temperature, pressure and humidity", measure_command},
    {"time_set", "set date and time YYYY-MM-DD HH:MM:SS", time_set_command},
};

const uint32_t api_command_count = sizeof api_commands / sizeof api_commands[0];
