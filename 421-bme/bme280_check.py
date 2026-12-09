"""Опрос прибора 421-bme и запись лога обмена. Нужен pyserial."""

import time
from datetime import datetime
from pathlib import Path

import serial
from serial.tools import list_ports


class Exchange:
    """Пишет в лог пары «--> команда» и «<-- ответ» с отметками времени."""

    def __init__(self, port, log):
        self.port = port
        self.log = log
        self.started = time.monotonic()

    def record(self, line):
        print(line)
        print(f"{time.monotonic() - self.started:8.3f} {line}", file=self.log, flush=True)

    def listen(self, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            line = self.port.readline().decode("utf-8", errors="replace").strip()
            if line:
                self.record(f"<-- {line}")

    def command(self, text, wait=1.0):
        self.record(f"--> {text}")
        self.port.write((text + "\r").encode("ascii"))
        self.listen(wait)


def scenario_1(ex, address):
    """Статусы драйвера при инициализации и на свободном адресе."""
    free = "0x77" if address == "0x76" else "0x76"
    ex.command("help", 0.8)
    ex.command("bme_id", 0.8)
    ex.command("read_regs 0xD0 1", 0.8)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("bme_id", 0.8)  # после инициализации проверка ждёт BME280_OK
    ex.command("read_regs 0xD0 1", 0.8)
    ex.command(f"bme_init {free}", 1.0)
    ex.command("read_regs 0xD0 1", 0.8)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("read_regs 0xD0 1", 0.8)


def scenario_2(ex, address):
    """Ручные регистры, свежие отсчёты и защита готовности."""
    free = "0x77" if address == "0x76" else "0x76"
    ex.command("help", 0.8)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("write_reg 0xE0 0xB6", 1.5)
    ex.command("write_reg 0xF2 0x01", 1.0)
    ex.command("write_reg 0xF4 0x25", 1.5)
    ex.command("read_regs 0xF4 1", 0.8)
    ex.command("read_regs 0xF7 8", 0.8)
    ex.command("read_regs 0xF7 8", 0.8)
    ex.command("bme_raw", 0.8)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("bme_raw", 1.5)
    del free


def scenario_3(ex, address):
    """Измерение в физических величинах и восстановление после сбоя."""
    free = "0x77" if address == "0x76" else "0x76"
    ex.command("help", 0.8)
    ex.command("measure", 0.8)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("measure", 1.5)
    ex.command(f"bme_init {free}", 1.0)
    ex.command("measure", 0.8)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("measure", 1.5)


def scenario_4(ex, address):
    """Телеметрия: периоды, работа между строками, повторная инициализация."""
    free = "0x77" if address == "0x76" else "0x76"
    ex.listen(1.2)
    ex.command(f"bme_init {address}", 1.5)
    ex.command("bme_tm 1000", 0.8)
    ex.listen(3.5)
    ex.command("bme_id", 0.8)
    ex.command("bme_id", 0.8)
    ex.command("bme_tm 2000", 0.8)
    ex.listen(5.0)
    ex.command("bme_tm 1000", 0.8)
    ex.listen(3.5)
    ex.command(f"bme_init {free}", 1.0)
    ex.listen(3.5)
    ex.command(f"bme_init {address}", 1.5)
    ex.listen(2.5)
    ex.command("bme_tm 0", 0.8)
    ex.listen(1.3)
    ex.command("measure", 1.5)


SCENARIOS = {1: scenario_1, 2: scenario_2, 3: scenario_3, 4: scenario_4}


def main(stage):
    candidates = [p for p in list_ports.comports() if (p.vid, p.pid) == (0x2E8A, 0x000A)]
    if not candidates:
        raise SystemExit("Pico не найдена. Проверьте подключение и прошивку 421-bme.")
    if len(candidates) > 1:
        raise SystemExit("Подключено несколько плат — оставьте одну.")

    board = candidates[0]
    log_path = Path(f"device-4-2-{stage}.log")
    with serial.Serial(board.device, timeout=0.1, write_timeout=1) as port, \
            log_path.open("w", encoding="utf-8") as log:
        print(f"задание: 4.2.{stage}", file=log)
        print("проект: 421-bme", file=log)
        print(f"устройство: {board.vid:04x}:{board.pid:04x}", file=log)
        print(f"серийный номер: {board.serial_number}", file=log)
        print(f"порт: {board.device}", file=log)
        print("начало: " + datetime.now().isoformat(timespec="seconds"), file=log)

        time.sleep(0.2)
        port.reset_input_buffer()
        exchange = Exchange(port, log)
        SCENARIOS[stage](exchange, "0x76")

    print(f"Обмен записан в {log_path}")
