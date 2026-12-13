#include "platform.h"

#include "hardware/i2c.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include <stdio.h>

#define PLATFORM_MISO_PIN 16
#define PLATFORM_CS_PIN 17
#define PLATFORM_SCK_PIN 18
#define PLATFORM_MOSI_PIN 19
#define PLATFORM_DC_PIN 20
#define PLATFORM_RESET_PIN 21
#define PLATFORM_BACKLIGHT_PIN 22
#define PLATFORM_I2C_SDA_PIN 8
#define PLATFORM_I2C_SCL_PIN 9
#define PLATFORM_BME280_ADDRESS 0x76
#define PLATFORM_SPI_HZ 10000000
#define PLATFORM_I2C_HZ 100000
#define PLATFORM_I2C_TIMEOUT_US 10000
#define PLATFORM_I2C_MAX_FRAME 9 // номер регистра и до 8 байтов данных
#define PLATFORM_READ_HALF_PERIOD_US 1

typedef enum
{
    PLATFORM_GPIO_PULL_DISABLE = 0,
    PLATFORM_GPIO_PULL_UP = 1,
    PLATFORM_GPIO_PULL_DOWN = 2,
} platform_gpio_pull_t;

typedef struct
{
    uint pin;
    int dir;
    bool init_level;
    platform_gpio_pull_t pull;
} platform_gpio_t;

// Подключение датчика: семибитный адрес на шине I²C0.
typedef struct
{
    uint8_t address;
} platform_i2c_t;

typedef struct
{
    platform_gpio_t cs;
    platform_gpio_t dc;
    platform_gpio_t reset;
    platform_gpio_t backlight;
} platform_t;

static pif_t pif = {0};
static platform_t platform = {0};
static platform_i2c_t sensor_bus = {.address = PLATFORM_BME280_ADDRESS};

// Линии SCK и SDA отданы программному чтению; панель держит SDA, пока выбрана,
// поэтому периферии SPI их вернёт только подъём CS.
static bool spi_lines_released;

static void platform_gpio_set(void *context, bool high);
static bool platform_gpio_get(void *context);
static void restore_spi_lines(void);

static bool platform_init_gpio(gpio_pif_t *gpio_pif, platform_gpio_t *gpio,
                               uint pin, int dir, bool init_level,
                               platform_gpio_pull_t pull)
{
    if (pin >= NUM_BANK0_GPIOS)
        return false;

    *gpio = (platform_gpio_t){
        .pin = pin,
        .dir = dir,
        .init_level = init_level,
        .pull = pull,
    };

    gpio_init(pin);
    gpio_set_pulls(pin, pull == PLATFORM_GPIO_PULL_UP, pull == PLATFORM_GPIO_PULL_DOWN);
    if (dir == GPIO_OUT)
        gpio_put(pin, init_level);
    gpio_set_dir(pin, dir);

    gpio_pif->context = gpio;
    gpio_pif->get = platform_gpio_get;
    gpio_pif->set = platform_gpio_set;

    return true;
}

static void restore_spi_lines(void)
{
    if (!spi_lines_released)
        return;

    spi_lines_released = false;
    gpio_set_function(PLATFORM_SCK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(PLATFORM_MOSI_PIN, GPIO_FUNC_SPI);
}

static void platform_gpio_set(void *context, bool high)
{
    if (context == NULL)
        return;

    const platform_gpio_t *gpio = context;
    gpio_put(gpio->pin, high);
    if (high && gpio == &platform.cs)
        restore_spi_lines();
}

static bool platform_gpio_get(void *context)
{
    if (context == NULL)
        return false;

    const platform_gpio_t *gpio = context;
    return gpio_get(gpio->pin);
}

static void platform_delay_ms(void *context, uint32_t ms)
{
    (void)context;
    sleep_ms(ms);
}

static uint64_t platform_now_ms(void *context)
{
    (void)context;
    return time_us_64() / 1000u;
}

// Панель модуля отвечает на чтение по линии SDA — той же, по которой принимает
// данные. Периферия SPI слушать её не может, поэтому линии SCK и SDA на время
// чтения отходят программному обмену: полупериод 1 мкс медленнее предела чтения
// ILI9341 (150 нс).
static size_t platform_spi_read(void *context, uint8_t *buffer, size_t length)
{
    (void)context;

    if (buffer == NULL)
        return 0;

    // Выход SIO для SCK включается до переключения функции: в SIO с отключённым
    // выходом линия отпущена, а без драйвера она единицу не держит (измерено:
    // через 1 мкс читается как 0). При первом после запуска чтении такой интервал
    // сдвигал ответ на бит.
    gpio_put(PLATFORM_SCK_PIN, 1);
    gpio_set_dir(PLATFORM_SCK_PIN, GPIO_OUT);
    gpio_set_function(PLATFORM_SCK_PIN, GPIO_FUNC_SIO);
    gpio_set_dir(PLATFORM_MOSI_PIN, GPIO_IN);
    gpio_set_function(PLATFORM_MOSI_PIN, GPIO_FUNC_SIO);

    for (size_t i = 0; i < length; ++i)
    {
        uint8_t byte = 0;
        for (int bit = 7; bit >= 0; --bit)
        {
            // Спад: панель меняет данные. Отбор перед нарастающим фронтом.
            gpio_put(PLATFORM_SCK_PIN, 0);
            busy_wait_us(PLATFORM_READ_HALF_PERIOD_US);
            byte |= gpio_get(PLATFORM_MOSI_PIN) ? (uint8_t)(1u << bit) : 0;
            gpio_put(PLATFORM_SCK_PIN, 1);
            busy_wait_us(PLATFORM_READ_HALF_PERIOD_US);
        }
        buffer[i] = byte;
    }

    spi_lines_released = true;
    return length;
}

static size_t platform_spi_write(void *context, const uint8_t *data, size_t size)
{
    // Драйвер поднимает CS до следующей записи; проверка на случай другого порядка.
    restore_spi_lines();
    return (size_t)spi_write_blocking(context, data, size);
}

static bool platform_i2c_read(void *context, uint8_t reg, uint8_t *buffer, size_t length)
{
    const platform_i2c_t *bus = context;

    if (bus == NULL || buffer == NULL || length == 0 || length > 0x100)
        return false;

    // Номер регистра уходит с повторным стартом: за ним сразу читаются данные.
    if (i2c_write_timeout_us(i2c0, bus->address, &reg, 1, true, PLATFORM_I2C_TIMEOUT_US) != 1)
        return false;
    return i2c_read_timeout_us(i2c0, bus->address, buffer, length, false,
                               PLATFORM_I2C_TIMEOUT_US) == (int)length;
}

static bool platform_i2c_write(void *context, uint8_t reg, const uint8_t *data, size_t size)
{
    const platform_i2c_t *bus = context;

    if (bus == NULL || data == NULL || size == 0 || size > PLATFORM_I2C_MAX_FRAME - 1)
        return false;

    uint8_t bytes[PLATFORM_I2C_MAX_FRAME];
    bytes[0] = reg;
    for (size_t i = 0; i < size; ++i)
    {
        bytes[1 + i] = data[i];
    }
    return i2c_write_timeout_us(i2c0, bus->address, bytes, size + 1, false,
                                PLATFORM_I2C_TIMEOUT_US) == (int)(size + 1);
}

uint64_t platform_time_us(void *context)
{
    (void)context;
    return time_us_64();
}

void platform_log(void *context, const char *message)
{
    (void)context;
    printf("%s\n", message);
}

pif_t *platform_init(void)
{
    spi_init(spi0, PLATFORM_SPI_HZ);
    // Режим 3: данные меняются на спаде такта и отбираются на фронте, а после
    // передачи SCK остаётся в единице. Панель начинает выдавать данные чтения
    // только со спада, поэтому линию SDA после команды можно отпустить без спешки.
    spi_set_format(spi0, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
    gpio_set_function(PLATFORM_MISO_PIN, GPIO_FUNC_SPI);
    gpio_set_function(PLATFORM_SCK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(PLATFORM_MOSI_PIN, GPIO_FUNC_SPI);
    gpio_pull_down(PLATFORM_MISO_PIN);

    pif.spi.context = spi0;
    pif.spi.read = platform_spi_read;
    pif.spi.write = platform_spi_write;

    platform_init_gpio(&pif.cs, &platform.cs, PLATFORM_CS_PIN, GPIO_OUT, true, PLATFORM_GPIO_PULL_DISABLE);
    platform_init_gpio(&pif.dc, &platform.dc, PLATFORM_DC_PIN, GPIO_OUT, false, PLATFORM_GPIO_PULL_DISABLE);
    platform_init_gpio(&pif.reset, &platform.reset, PLATFORM_RESET_PIN, GPIO_OUT, true, PLATFORM_GPIO_PULL_DISABLE);
    platform_init_gpio(&pif.backlight, &platform.backlight, PLATFORM_BACKLIGHT_PIN, GPIO_OUT, false, PLATFORM_GPIO_PULL_DISABLE);

    // Датчик BME280 на шине I²C0.
    i2c_init(i2c0, PLATFORM_I2C_HZ);
    gpio_disable_pulls(PLATFORM_I2C_SDA_PIN);
    gpio_set_function(PLATFORM_I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_disable_pulls(PLATFORM_I2C_SCL_PIN);
    gpio_set_function(PLATFORM_I2C_SCL_PIN, GPIO_FUNC_I2C);

    pif.i2c.context = &sensor_bus;
    pif.i2c.read = platform_i2c_read;
    pif.i2c.write = platform_i2c_write;

    pif.time.delay_ms = platform_delay_ms;
    pif.time.now_ms = platform_now_ms;

    stdio_init_all();

    return &pif;
}
