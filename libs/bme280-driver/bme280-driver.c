#include "bme280-driver.h"

enum
{
    BME280_REG_CAL_TP = 0x88,     // dig_T1..dig_P9 и dig_H1, 26 байтов
    BME280_REG_CHIP_ID = 0xD0,
    BME280_REG_RESET = 0xE0,
    BME280_REG_CAL_H = 0xE1,      // dig_H2..dig_H6, 7 байтов
    BME280_REG_CTRL_HUM = 0xF2,
    BME280_REG_STATUS = 0xF3,
    BME280_REG_CTRL_MEAS = 0xF4,
    BME280_REG_CONFIG = 0xF5,
    BME280_REG_DATA = 0xF7,       // отсчёты давления, температуры, влажности
    BME280_REG_DATA_END = 0xFE,
    BME280_CAL_TP_LEN = 26,
    BME280_CAL_H_LEN = 7,
    BME280_DATA_LEN = 8,
    BME280_CHIP_ID = 0x60,
    BME280_RESET_VALUE = 0xB6,
    BME280_CONFIG_VALUE = 0x00,
    BME280_CTRL_HUM_X1 = 0x01,
    BME280_CTRL_MEAS_SLEEP = 0x24,  // передышка ×1, давление ×1, режим сна
    BME280_CTRL_MEAS_FORCED = 0x25, // передышка ×1, давление ×1, режим forced
    BME280_STATUS_IM_UPDATE = 0x01,
    BME280_STATUS_MEASURING = 0x08,
    BME280_WAIT_TIMEOUT_US = 20000,
};

static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (uint16_t)bytes[1] << 8);
}

static int16_t le16_signed(const uint8_t *bytes)
{
    return (int16_t)le16(bytes);
}

// Ждёт сброса признаков копирования NVM и измерения в регистре статуса.
static bme280_status_t wait_idle(bme280_t *sensor)
{
    uint64_t deadline = sensor->time_us(sensor->interface) + BME280_WAIT_TIMEOUT_US;

    for (;;)
    {
        uint8_t status = 0;
        if (!sensor->read(sensor->interface, BME280_REG_STATUS, &status, 1))
        {
            return BME280_IO_ERROR;
        }
        if ((status & (BME280_STATUS_IM_UPDATE | BME280_STATUS_MEASURING)) == 0)
        {
            return BME280_OK;
        }
        if (sensor->time_us(sensor->interface) >= deadline)
        {
            return BME280_TIMEOUT;
        }
    }
}

// Ждёт начала измерения. После записи forced-режима настоящий датчик
// выставляет признак измерения с задержкой: мгновенный опрос статуса
// вернул бы «холостой» результат и прежние байты данных.
static bme280_status_t wait_measuring(bme280_t *sensor)
{
    uint64_t deadline = sensor->time_us(sensor->interface) + BME280_WAIT_TIMEOUT_US;

    for (;;)
    {
        uint8_t status = 0;
        if (!sensor->read(sensor->interface, BME280_REG_STATUS, &status, 1))
        {
            return BME280_IO_ERROR;
        }
        if (status & BME280_STATUS_MEASURING)
        {
            return BME280_OK;
        }
        if (sensor->time_us(sensor->interface) >= deadline)
        {
            return BME280_TIMEOUT;
        }
    }
}

static void load_calibration(bme280_t *sensor, const uint8_t *tp, const uint8_t *h)
{
    bme280_calibration_t *c = &sensor->calibration;

    c->dig_T1 = le16(tp + 0);
    c->dig_T2 = le16_signed(tp + 2);
    c->dig_T3 = le16_signed(tp + 4);
    c->dig_P1 = le16(tp + 6);
    c->dig_P2 = le16_signed(tp + 8);
    c->dig_P3 = le16_signed(tp + 10);
    c->dig_P4 = le16_signed(tp + 12);
    c->dig_P5 = le16_signed(tp + 14);
    c->dig_P6 = le16_signed(tp + 16);
    c->dig_P7 = le16_signed(tp + 18);
    c->dig_P8 = le16_signed(tp + 20);
    c->dig_P9 = le16_signed(tp + 22);
    c->dig_H1 = tp[25];
    c->dig_H2 = le16_signed(h + 0);
    c->dig_H3 = h[2];
    c->dig_H4 = (int16_t)(((int16_t)(int8_t)h[3] * 16) | (h[4] & 0x0F));
    c->dig_H5 = (int16_t)(((int16_t)(int8_t)h[5] * 16) | (h[4] >> 4));
    c->dig_H6 = (int8_t)h[6];
}

// Компенсации по BME280 datasheet, приложение 8.2/8.3. Формулы Bosch BME280 API.
static int32_t compensate_temperature(uint32_t adc_T, const bme280_calibration_t *c,
                                      int32_t *t_fine)
{
    int32_t var1 = ((int32_t)(adc_T / 8) - (int32_t)c->dig_T1 * 2) * c->dig_T2 / 2048;
    int32_t var2 = (int32_t)(adc_T / 16) - (int32_t)c->dig_T1;
    var2 = ((var2 * var2) / 4096) * (int32_t)c->dig_T3 / 16384;

    *t_fine = var1 + var2;
    return (*t_fine * 5 + 128) / 256;
}

static uint32_t compensate_pressure(int32_t t_fine, uint32_t adc_P,
                                    const bme280_calibration_t *c)
{
    int64_t var1 = (int64_t)t_fine - 128000;
    int64_t var2 = var1 * var1 * (int64_t)c->dig_P6;
    var2 = var2 + ((var1 * (int64_t)c->dig_P5) * 131072);
    var2 = var2 + ((int64_t)c->dig_P4 * 34359738368);
    var1 = ((var1 * var1 * (int64_t)c->dig_P3) / 256) + ((var1 * (int64_t)c->dig_P2) * 4096);
    var1 = ((140737488355328 + var1) * (int64_t)c->dig_P1) / 8589934592;

    if (var1 == 0)
    {
        return 0;
    }

    int64_t var4 = 1048576 - (int64_t)adc_P;
    var4 = ((var4 * 2147483648) - var2) * 3125 / var1;
    var1 = ((int64_t)c->dig_P9 * (var4 / 8192) * (var4 / 8192)) / 33554432;
    var2 = ((int64_t)c->dig_P8 * var4) / 524288;
    var4 = ((var4 + var1 + var2) / 256) + ((int64_t)c->dig_P7 * 16);

    // Bosch возвращает давление в Па, умноженных на 100.
    return (uint32_t)(((var4 / 2) * 100) / 128) / 100;
}

static uint32_t compensate_humidity(int32_t t_fine, uint32_t adc_H,
                                    const bme280_calibration_t *c)
{
    int32_t var1 = t_fine - 76800;
    int32_t var2 = (int32_t)adc_H * 16384;
    int32_t var3 = (int32_t)c->dig_H4 * 1048576;
    int32_t var4 = c->dig_H5 * var1;
    int32_t var5 = ((var2 - var3 - var4) + 16384) / 32768;

    var2 = (var1 * (int32_t)c->dig_H6) / 1024;
    var3 = (var1 * (int32_t)c->dig_H3) / 2048;
    var4 = ((var2 * (var3 + 32768)) / 1024) + 2097152;
    var2 = ((var4 * (int32_t)c->dig_H2) + 8192) / 16384;
    var3 = var5 * var2;
    var4 = ((var3 / 32768) * (var3 / 32768)) / 128;
    var5 = var3 - ((var4 * (int32_t)c->dig_H1) / 16);
    var5 = var5 < 0 ? 0 : (var5 > 419430400 ? 419430400 : var5);

    // Bosch возвращает влажность в %RH, умноженных на 1024.
    uint32_t milli = (uint32_t)(var5 / 4096) * 1000;
    return (milli + 512) / 1024;
}

// Запускает разовое измерение и дожидается его завершения. Гарантирует
// свежие байты в регистрах данных к моменту возврата BME280_OK.
static bme280_status_t run_forced_measurement(bme280_t *sensor)
{
    bme280_status_t status = wait_idle(sensor);
    if (status != BME280_OK)
    {
        if (status == BME280_TIMEOUT && sensor->log != NULL)
        {
            sensor->log(sensor->interface, "Истекло время ожидания измерения");
        }
        return status;
    }

    const uint8_t ctrl_meas = BME280_CTRL_MEAS_FORCED;
    if (!sensor->write(sensor->interface, BME280_REG_CTRL_MEAS, &ctrl_meas, 1))
    {
        return BME280_IO_ERROR;
    }

    status = wait_measuring(sensor);
    if (status != BME280_OK)
    {
        if (status == BME280_TIMEOUT && sensor->log != NULL)
        {
            sensor->log(sensor->interface, "Истекло время ожидания измерения");
        }
        return status;
    }

    status = wait_idle(sensor);
    if (status != BME280_OK)
    {
        if (status == BME280_TIMEOUT && sensor->log != NULL)
        {
            sensor->log(sensor->interface, "Истекло время ожидания измерения");
        }
        return status;
    }

    return BME280_OK;
}

bme280_status_t bme280_read_reg(bme280_t *sensor, uint8_t reg, uint8_t *out, size_t len)
{
    if (sensor == NULL || sensor->read == NULL || out == NULL || len == 0 ||
        (size_t)reg + len > 0x100)
    {
        return BME280_BAD_ARGUMENT;
    }
    if (!sensor->_init)
    {
        return BME280_NOT_INITIALIZED;
    }
    if (!sensor->read(sensor->interface, reg, out, len))
    {
        return BME280_IO_ERROR;
    }
    return BME280_OK;
}

bme280_status_t bme280_write_reg(bme280_t *sensor, uint8_t reg, uint8_t value)
{
    if (sensor == NULL || sensor->write == NULL)
    {
        return BME280_BAD_ARGUMENT;
    }
    if (!sensor->_init)
    {
        return BME280_NOT_INITIALIZED;
    }

    sensor->ready = false;
    if (!sensor->write(sensor->interface, reg, &value, 1))
    {
        return BME280_IO_ERROR;
    }
    return wait_idle(sensor);
}

bme280_status_t bme280_check_id(bme280_t *sensor)
{
    if (sensor == NULL || sensor->read == NULL)
    {
        return BME280_BAD_ARGUMENT;
    }
    if (!sensor->_init)
    {
        return BME280_NOT_INITIALIZED;
    }

    uint8_t id = 0;
    if (!sensor->read(sensor->interface, BME280_REG_CHIP_ID, &id, 1))
    {
        return BME280_IO_ERROR;
    }
    return id == BME280_CHIP_ID ? BME280_OK : BME280_WRONG_DEVICE;
}

bme280_status_t bme280_init(bme280_t *sensor)
{
    if (sensor == NULL || sensor->read == NULL || sensor->write == NULL ||
        sensor->time_us == NULL)
    {
        return BME280_BAD_ARGUMENT;
    }

    sensor->_init = false;
    sensor->ready = false;

    uint8_t id = 0;
    if (!sensor->read(sensor->interface, BME280_REG_CHIP_ID, &id, 1))
    {
        return BME280_IO_ERROR;
    }
    if (id != BME280_CHIP_ID)
    {
        return BME280_WRONG_DEVICE;
    }

    const uint8_t reset = BME280_RESET_VALUE;
    if (!sensor->write(sensor->interface, BME280_REG_RESET, &reset, 1))
    {
        return BME280_IO_ERROR;
    }

    bme280_status_t status = wait_idle(sensor);
    if (status != BME280_OK)
    {
        if (status == BME280_TIMEOUT && sensor->log != NULL)
        {
            sensor->log(sensor->interface, "Истекло время ожидания готовности после сброса");
        }
        return status;
    }

    uint8_t cal_tp[BME280_CAL_TP_LEN];
    uint8_t cal_h[BME280_CAL_H_LEN];
    if (!sensor->read(sensor->interface, BME280_REG_CAL_TP, cal_tp, sizeof cal_tp) ||
        !sensor->read(sensor->interface, BME280_REG_CAL_H, cal_h, sizeof cal_h))
    {
        return BME280_IO_ERROR;
    }
    load_calibration(sensor, cal_tp, cal_h);

    const uint8_t ctrl_hum = BME280_CTRL_HUM_X1;
    const uint8_t config = BME280_CONFIG_VALUE;
    const uint8_t ctrl_meas = BME280_CTRL_MEAS_SLEEP;
    if (!sensor->write(sensor->interface, BME280_REG_CTRL_HUM, &ctrl_hum, 1) ||
        !sensor->write(sensor->interface, BME280_REG_CONFIG, &config, 1) ||
        !sensor->write(sensor->interface, BME280_REG_CTRL_MEAS, &ctrl_meas, 1))
    {
        return BME280_IO_ERROR;
    }

    sensor->_init = true;
    sensor->ready = true;
    return BME280_OK;
}

bme280_status_t bme280_measure_raw(bme280_t *sensor, bme280_raw_t *out)
{
    if (sensor == NULL || out == NULL || sensor->read == NULL || sensor->write == NULL ||
        sensor->time_us == NULL)
    {
        return BME280_BAD_ARGUMENT;
    }
    if (!sensor->_init)
    {
        return BME280_NOT_INITIALIZED;
    }
    if (!sensor->ready)
    {
        return BME280_BAD_ARGUMENT;
    }

    sensor->ready = false;
    bme280_status_t status = run_forced_measurement(sensor);
    if (status != BME280_OK)
    {
        return status;
    }

    uint8_t data[BME280_DATA_LEN];
    if (!sensor->read(sensor->interface, BME280_REG_DATA, data, sizeof data))
    {
        return BME280_IO_ERROR;
    }

    out->pressure = ((uint32_t)data[0] << 12) | ((uint32_t)data[1] << 4) | (data[2] >> 4);
    out->temperature = ((uint32_t)data[3] << 12) | ((uint32_t)data[4] << 4) | (data[5] >> 4);
    out->humidity = ((uint32_t)data[6] << 8) | data[7];

    sensor->ready = true;
    return BME280_OK;
}

bme280_status_t bme280_measure(bme280_t *sensor, bme280_sample_t *out)
{
    if (sensor == NULL || out == NULL || sensor->read == NULL || sensor->write == NULL ||
        sensor->time_us == NULL)
    {
        return BME280_BAD_ARGUMENT;
    }
    if (!sensor->_init)
    {
        return BME280_NOT_INITIALIZED;
    }
    if (!sensor->ready)
    {
        return BME280_BAD_ARGUMENT;
    }

    sensor->ready = false;
    bme280_status_t status = run_forced_measurement(sensor);
    if (status != BME280_OK)
    {
        return status;
    }

    uint8_t data[BME280_DATA_LEN];
    if (!sensor->read(sensor->interface, BME280_REG_DATA, data, sizeof data))
    {
        return BME280_IO_ERROR;
    }

    bme280_raw_t raw;
    raw.pressure = ((uint32_t)data[0] << 12) | ((uint32_t)data[1] << 4) | (data[2] >> 4);
    raw.temperature = ((uint32_t)data[3] << 12) | ((uint32_t)data[4] << 4) | (data[5] >> 4);
    raw.humidity = ((uint32_t)data[6] << 8) | data[7];

    int32_t t_fine = 0;
    out->temperature_centi_c = compensate_temperature(raw.temperature, &sensor->calibration, &t_fine);
    out->pressure_pa = compensate_pressure(t_fine, raw.pressure, &sensor->calibration);
    out->humidity_milli_pct = compensate_humidity(t_fine, raw.humidity, &sensor->calibration);

    sensor->ready = true;
    return BME280_OK;
}
