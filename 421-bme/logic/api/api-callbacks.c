#include "api/api-commands.h"
#include "bme280-driver.h"
#include "platform/platform.h"

#include <stdio.h>
#include <string.h>

// Подключение датчика и его контекст. Обращения к драйверу выполняются
// последовательно из суперцикла ядра 0.
static platform_bme280_t sensor_connection = {.address = 0x76};
static bme280_t sensor = {
    .interface = &sensor_connection,
    .read = platform_bme280_read,
    .write = platform_bme280_write,
    .time_us = platform_bme280_time_us,
    .log = platform_bme280_log,
};

// Телеметрия: период в миллисекундах и срок следующего опроса.
static bool telemetry_active;
static uint32_t telemetry_period_ms;
static uint64_t telemetry_next_us;
static bool telemetry_needs_init;

enum
{
    REGS_MAX_COUNT = 32,
    TM_MAX_PERIOD_MS = 60000,
};

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

static bool read_byte(const char *text, uint8_t *byte)
{
    if (strlen(text) != 4 || text[0] != '0' || text[1] != 'x')
    {
        return false;
    }

    int high = hex_digit(text[2]);
    int low = hex_digit(text[3]);
    if (high < 0 || low < 0)
    {
        return false;
    }

    *byte = (uint8_t)(high * 16 + low);
    return true;
}

static bool read_address(const char *text, uint8_t *address)
{
    return read_byte(text, address) && *address >= 0x08 && *address <= 0x77;
}

// Десятичное число без знака из не более чем max_digits цифр.
static bool read_uint(const char *text, uint32_t limit, uint32_t *value)
{
    if (text[0] == '\0' || strlen(text) > 6)
    {
        return false;
    }

    uint32_t result = 0;
    for (const char *p = text; *p != '\0'; ++p)
    {
        if (*p < '0' || *p > '9')
        {
            return false;
        }
        result = result * 10 + (uint32_t)(*p - '0');
        if (result > limit)
        {
            return false;
        }
    }
    *value = result;
    return true;
}

static bool read_reg_count(const char *text, uint8_t *count)
{
    uint32_t value;
    if (!read_uint(text, REGS_MAX_COUNT, &value) || value == 0)
    {
        return false;
    }
    *count = (uint8_t)value;
    return true;
}

static const char *status_name(bme280_status_t status)
{
    switch (status)
    {
    case BME280_OK:
        return "BME280_OK";
    case BME280_BAD_ARGUMENT:
        return "BME280_BAD_ARGUMENT";
    case BME280_IO_ERROR:
        return "BME280_IO_ERROR";
    case BME280_WRONG_DEVICE:
        return "BME280_WRONG_DEVICE";
    case BME280_TIMEOUT:
        return "BME280_TIMEOUT";
    case BME280_UNIMPLEMENTED:
        return "BME280_UNIMPLEMENTED";
    default:
        return "BME280_NOT_INITIALIZED";
    }
}

// Строка измерения: статус и три величины в единицах ТЗ.
static void print_sample(const bme280_sample_t *sample)
{
    int32_t whole = sample->temperature_centi_c / 100;
    int32_t frac = sample->temperature_centi_c % 100;
    if (frac < 0)
    {
        frac = -frac;
    }
    printf("BME280_OK %ld.%02ld °C, %lu Pa, %lu.%03lu %%RH\n",
           (long)whole, (long)frac,
           (unsigned long)sample->pressure_pa,
           (unsigned long)(sample->humidity_milli_pct / 1000),
           (unsigned long)(sample->humidity_milli_pct % 1000));
}

static void cmd_bme_init(const command_t *command)
{
    uint8_t address;
    if (command->argc != 1 || !read_address(command->argv[0], &address))
    {
        puts("error: usage bme_init <address>");
        return;
    }

    sensor_connection.address = address;
    puts(status_name(bme280_init(&sensor)));
}

static void cmd_bme_id(const command_t *command)
{
    (void)command;
    puts(status_name(bme280_check_id(&sensor)));
}

static void cmd_read_regs(const command_t *command)
{
    uint8_t reg, count;
    if (command->argc != 2 || !read_byte(command->argv[0], &reg) ||
        !read_reg_count(command->argv[1], &count))
    {
        puts("error: usage read_regs <register> <count>");
        return;
    }

    uint8_t data[REGS_MAX_COUNT];
    bme280_status_t status = bme280_read_reg(&sensor, reg, data, count);
    if (status != BME280_OK)
    {
        puts(status_name(status));
        return;
    }

    printf("BME280_OK");
    for (uint8_t i = 0; i < count; ++i)
    {
        printf(" 0x%02X", data[i]);
    }
    putchar('\n');
}

static void cmd_write_reg(const command_t *command)
{
    uint8_t reg, value;
    if (command->argc != 2 || !read_byte(command->argv[0], &reg) ||
        !read_byte(command->argv[1], &value))
    {
        puts("error: usage write_reg <register> <value>");
        return;
    }

    puts(status_name(bme280_write_reg(&sensor, reg, value)));
}

static void cmd_bme_raw(const command_t *command)
{
    (void)command;

    bme280_raw_t raw = {0};
    bme280_status_t status = bme280_measure_raw(&sensor, &raw);
    if (status != BME280_OK)
    {
        puts(status_name(status));
        return;
    }

    printf("BME280_OK %lu %lu %lu\n", (unsigned long)raw.temperature,
           (unsigned long)raw.pressure, (unsigned long)raw.humidity);
}

static void cmd_measure(const command_t *command)
{
    (void)command;

    bme280_sample_t sample = {0};
    bme280_status_t status = bme280_measure(&sensor, &sample);
    if (status != BME280_OK)
    {
        puts(status_name(status));
        return;
    }

    print_sample(&sample);
}

static void cmd_bme_tm(const command_t *command)
{
    uint32_t period;
    if (command->argc != 1 || !read_uint(command->argv[0], TM_MAX_PERIOD_MS, &period))
    {
        puts("error: usage bme_tm <period_ms>");
        return;
    }

    if (period == 0)
    {
        telemetry_active = false;
        puts("BME280_OK");
        return;
    }

    telemetry_active = true;
    telemetry_period_ms = period;
    telemetry_next_us = platform_time_us() + (uint64_t)period * 1000;
    puts("BME280_OK");
}

// Одна итерация опроса телеметрии. При сбое следующий срок начинается
// с повторной инициализации датчика.
static void telemetry_step(void)
{
    bme280_status_t status = BME280_OK;
    if (telemetry_needs_init || !sensor._init)
    {
        status = bme280_init(&sensor);
        if (status != BME280_OK)
        {
            printf("TM %s\n", status_name(status));
            return;
        }
        telemetry_needs_init = false;
    }

    bme280_sample_t sample = {0};
    status = bme280_measure(&sensor, &sample);
    if (status != BME280_OK)
    {
        telemetry_needs_init = true;
        printf("TM %s\n", status_name(status));
        return;
    }

    printf("TM ");
    print_sample(&sample);
}

void api_telemetry_poll(void)
{
    if (!telemetry_active)
    {
        return;
    }

    uint64_t now = platform_time_us();
    if (now < telemetry_next_us)
    {
        return;
    }

    telemetry_next_us = now + (uint64_t)telemetry_period_ms * 1000;
    telemetry_step();
}

const api_command_t api_commands[] = {
    {"bme_init", "<address>", cmd_bme_init},
    {"bme_id", "", cmd_bme_id},
    {"read_regs", "<register> <count>", cmd_read_regs},
    {"write_reg", "<register> <value>", cmd_write_reg},
    {"bme_raw", "", cmd_bme_raw},
    {"measure", "", cmd_measure},
    {"bme_tm", "<period_ms>", cmd_bme_tm},
};

const uint32_t api_command_count = sizeof(api_commands) / sizeof(api_commands[0]);
