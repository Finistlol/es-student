#include "ili9341/ili9341-bus.h"

void ili9341_bus_end(const ili9341_bus_t *bus)
{
    bus->cs->set(bus->cs->context, true);
}

bool ili9341_bus_write_data(const ili9341_bus_t *bus, const uint8_t *data, size_t size)
{
    return bus->spi->write(bus->spi->context, data, size) == size;
}

static bool begin_command(const ili9341_bus_t *bus, uint8_t command)
{
    bus->cs->set(bus->cs->context, false);
    bus->dc->set(bus->dc->context, false);
    if (ili9341_bus_write_data(bus, &command, 1))
        return true;

    ili9341_bus_end(bus);
    return false;
}

bool ili9341_bus_begin_write(const ili9341_bus_t *bus, uint8_t command)
{
    if (!begin_command(bus, command))
        return false;

    bus->dc->set(bus->dc->context, true);
    return true;
}

bool ili9341_bus_write_command(const ili9341_bus_t *bus, uint8_t command, const uint8_t *data, size_t size)
{
    if (size == 0)
    {
        if (!begin_command(bus, command))
            return false;

        ili9341_bus_end(bus);
        return true;
    }

    if (data == NULL)
        return false;

    // При сбое в начале обмена CS уже поднят.
    if (!ili9341_bus_begin_write(bus, command))
        return false;

    bool ok = ili9341_bus_write_data(bus, data, size);
    ili9341_bus_end(bus);
    return ok;
}

bool ili9341_bus_read_command(const ili9341_bus_t *bus, uint8_t command, uint8_t *buffer, size_t length)
{
    if (!begin_command(bus, command))
        return false;

    bus->dc->set(bus->dc->context, true);
    size_t read = bus->spi->read(bus->spi->context, buffer, length);
    ili9341_bus_end(bus);
    return read == length;
}
