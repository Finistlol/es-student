#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Данные подключения датчика: семибитный адрес на шине I²C.
typedef struct
{
    uint8_t address;
} platform_bme280_t;

// Настраивает стандартный ввод-вывод и ведущий контроллер I²C0.
void platform_master_init(void);

// Время с загрузки прошивки в микросекундах.
uint64_t platform_time_us(void);

// Функции подключения драйвера BME280 к платформе.
bool platform_bme280_read(void *interface, uint8_t reg, uint8_t *data, size_t len);
bool platform_bme280_write(void *interface, uint8_t reg, const uint8_t *data, size_t len);
uint64_t platform_bme280_time_us(void *interface);
void platform_bme280_log(void *interface, const char *message);
