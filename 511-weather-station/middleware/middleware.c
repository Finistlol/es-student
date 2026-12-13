#include "middleware.h"

#include "platform/platform.h"

static middleware_t middleware = {0};

middleware_t *middleware_init(pif_t *pif)
{
    ili9341_init(&middleware.ili9341, &middleware.display, &pif->spi, &pif->cs, &pif->dc,
                 &pif->reset, &pif->backlight, &pif->time);

    ili9341_start(&middleware.ili9341);

    // Драйвер датчика работает на операциях платформы: обмен идёт через i2c_pif_t,
    // часы и диагностику датчику дают функции платформы.
    middleware.bme280 = (bme280_t){
        .interface = pif->i2c.context,
        .read = pif->i2c.read,
        .write = pif->i2c.write,
        .time_us = platform_time_us,
        .log = platform_log,
    };

    middleware.time = pif->time;

    return &middleware;
}
