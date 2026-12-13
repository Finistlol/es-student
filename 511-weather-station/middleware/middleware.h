#pragma once

#include "interfaces/pif.h"
#include "bme280-driver.h"
#include "ili9341/ili9341-driver.h"

typedef struct
{
    ili9341_driver_t ili9341;
    display_mif_t display;
    bme280_t bme280;
    // Монотонное время платформы для модулей, которым оно нужно: например, часам.
    time_pif_t time;
} middleware_t;

middleware_t *middleware_init(pif_t *pif);
