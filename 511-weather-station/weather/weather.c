#include "weather/weather.h"

#include "bme280-driver.h"

static bme280_t *sensor = NULL;
static bool sensor_ready = false;
static bool available = false;
static weather_sample_t sample = {0};

static weather_sample_t to_weather_sample(const bme280_sample_t *raw)
{
    bool negative = raw->temperature_centi_c < 0;
    uint32_t centi = (uint32_t)raw->temperature_centi_c;
    uint32_t deci = ((negative ? 0u - centi : centi) + 5u) / 10u;

    return (weather_sample_t){
        .temperature_deci_c = negative ? -(int32_t)deci : (int32_t)deci,
        .pressure_mm_hg = (raw->pressure_pa * 1000u + 66661u) / 133322u,
        .humidity_deci_pct = raw->humidity_milli_pct / 100u + (raw->humidity_milli_pct % 100u >= 50u),
    };
}

void weather_init(bme280_t *instance)
{
    sensor = instance;
    sensor_ready = false;
    available = false;
}

bool weather_poll(void)
{
    if (sensor == NULL)
        return false;

    // После сбоя драйвер не измеряет до новой инициализации.
    if (!sensor_ready)
    {
        if (bme280_init(sensor) != BME280_OK)
        {
            available = false;
            return false;
        }
        sensor_ready = true;
    }

    bme280_sample_t raw;
    if (bme280_measure(sensor, &raw) != BME280_OK)
    {
        sensor_ready = false;
        available = false;
        return false;
    }

    sample = to_weather_sample(&raw);
    available = true;
    return true;
}

bool weather_get(weather_sample_t *out)
{
    if (out == NULL || !available)
        return false;

    *out = sample;
    return true;
}
