#include "platform/platform.h"
#include "hardware/i2c.h"
#include "pico/stdlib.h"

#include <stdio.h>

enum
{
    BUS_BAUD = 100000,
    I2C_TIMEOUT_US = 10000,
    BME280_MAX_FRAME = 9, // номер регистра и до 8 байтов данных
};

void platform_master_init(void)
{
    stdio_init_all();

    i2c_init(i2c0, BUS_BAUD);
    gpio_disable_pulls(8);
    gpio_set_function(8, GPIO_FUNC_I2C);   // SDA
    gpio_disable_pulls(9);
    gpio_set_function(9, GPIO_FUNC_I2C);   // SCL
}

uint64_t platform_time_us(void)
{
    return to_us_since_boot(get_absolute_time());
}

bool platform_bme280_read(void *interface, uint8_t reg, uint8_t *data, size_t len)
{
    const platform_bme280_t *connection = interface;

    if (len == 0 || len > 0x100)
    {
        return false;
    }
    if (i2c_write_timeout_us(i2c0, connection->address, &reg, 1, true, I2C_TIMEOUT_US) != 1)
    {
        return false;
    }
    return i2c_read_timeout_us(i2c0, connection->address, data, len, false,
                               I2C_TIMEOUT_US) == (int)len;
}

bool platform_bme280_write(void *interface, uint8_t reg, const uint8_t *data, size_t len)
{
    const platform_bme280_t *connection = interface;

    if (len == 0 || len > BME280_MAX_FRAME - 1)
    {
        return false;
    }

    uint8_t bytes[BME280_MAX_FRAME];
    bytes[0] = reg;
    for (size_t i = 0; i < len; ++i)
    {
        bytes[1 + i] = data[i];
    }
    return i2c_write_timeout_us(i2c0, connection->address, bytes, len + 1, false,
                                I2C_TIMEOUT_US) == (int)(len + 1);
}

uint64_t platform_bme280_time_us(void *interface)
{
    (void)interface;
    return platform_time_us();
}

void platform_bme280_log(void *interface, const char *message)
{
    (void)interface;
    printf("%s\n", message);
}
