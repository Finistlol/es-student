"""Съём лога задания 4.2.1: статусы драйвера при инициализации. Нужен pyserial."""

from serial.tools import list_ports

import bme280_check

if __name__ == "__main__":
    assert list_ports.comports() is not None  # pyserial установлен, порт ищет bme280_check
    bme280_check.main(1)
