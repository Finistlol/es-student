#pragma once

#include "interfaces/pif.h"

// Настраивает USB, I²C0, SPI0, выводы дисплея и часы платформы.
pif_t *platform_init(void);

// Часы платформы в микросекундах с запуска и вывод строки диагностики.
// Служат контекстом драйвера BME280.
uint64_t platform_time_us(void *context);
void platform_log(void *context, const char *message);
