"""Общие средства тестов прибора HSL-TMP H750 на плате (нужны pytest и pyserial).

Запуск из каталога firmware_h750:
    python -m pytest tests/board -m "regression or stage0"
    python -m pytest tests/board --port COM16 --expect-git fw-h750-0.6
"""
import re
import time
import warnings
from pathlib import Path

import pytest
import serial
from serial.tools import list_ports

VID_PID = (0x0483, 0x5740)
FW_ROOT = Path(__file__).resolve().parents[2]


def pytest_addoption(parser):
    parser.addoption("--port", default=None, help="COM-порт; по умолчанию поиск USB CDC 0483:5740")
    parser.addoption("--fw-version", default=None,
                     help="ожидаемая версия прошивки; по умолчанию FW_VERSION из Core/Inc/main.h")
    parser.addoption("--expect-git", default=None,
                     help="ожидаемое описание git в *IDN? (после '+'); не задано — не проверяется")
    parser.addoption("--uart", default=None,
                     help="COM-порт адаптера USART1 (J8); тесты USART1 отложены владельцем")
    parser.addoption("--debug-hex", default=None,
                     help="hex отладочной сборки для проверки IWDG (DBG:HANG); не задан — тест пропускается")
    parser.addoption("--release-hex", default=None,
                     help="hex, который записывается обратно после проверки IWDG")
    parser.addoption("--bench", default="lab", choices=["lab", "hermes"],
                     help="профиль стенда: lab — все пределы строгие; hermes — плата питается от "
                          "USB сервера (известная наводка), шумовые пределы дают WARN, а не FAIL")
    parser.addoption("--noise-log", default=None,
                     help="файл для списка шумовых предупреждений (профиль hermes)")
    parser.addoption("--reopen-gap", default="5",
                     help="пауза между закрытием и открытием порта в тесте 20 циклов, с (в прогоне на 12 ч — 60)")


def find_port():
    ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == VID_PID]
    if len(ports) != 1:
        pytest.exit(f"ожидался один USB CDC 0483:5740, найдено: {ports}", returncode=3)
    return ports[0]


def fw_version_from_header():
    text = (FW_ROOT / "Core" / "Inc" / "main.h").read_text(encoding="utf-8")
    m = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', text)
    return m.group(1) if m else None


class Device:
    """Обмен строками с прибором: команда -> список строк ответа."""

    def __init__(self, name, baud=115200):
        self.name = name
        self.baud = baud
        self.port = None
        self.open()

    def open(self, baud=None):
        self.port = serial.Serial(self.name, baud or self.baud, timeout=0.05, write_timeout=2)
        time.sleep(0.3)
        # До 0.7 при открытии порта прибор выдавал приветствие, отчёт АЦП и поток REF до первой
        # команды; PING останавливает поток у старых версий и безвреден для новых
        self.port.write(b"PING\r\n")
        self.read_lines(quiet_s=0.4, total_s=3.0)
        self.port.reset_input_buffer()

    def close(self):
        if self.port is not None:
            self.port.close()
            self.port = None

    def reopen(self, baud=None):
        self.close()
        time.sleep(0.2)
        self.open(baud)

    def read_lines(self, quiet_s=0.3, total_s=5.0):
        lines = []
        start = last = time.monotonic()
        while time.monotonic() - start < total_s:
            raw = self.port.readline()
            if raw:
                lines.append(raw.decode("ascii", errors="replace").rstrip("\r\n"))
                last = time.monotonic()
            elif lines and time.monotonic() - last > quiet_s:
                break
        return lines

    def query_raw(self, data: bytes, quiet_s=0.3, total_s=5.0):
        self.port.reset_input_buffer()
        self.port.write(data)
        return self.read_lines(quiet_s, total_s)

    def query(self, cmd: str, quiet_s=0.3, total_s=5.0):
        return self.query_raw(cmd.encode("ascii") + b"\r\n", quiet_s, total_s)

    def query1(self, cmd: str, **kw):
        lines = self.query(cmd, **kw)
        assert len(lines) == 1, f"{cmd!r}: ожидалась одна строка, получено {lines}"
        return lines[0]


@pytest.fixture(scope="session")
def port_name(request):
    return request.config.getoption("--port") or find_port()


@pytest.fixture(scope="session")
def dev(port_name):
    d = Device(port_name)
    yield d
    d.close()


@pytest.fixture(scope="session")
def fw_version(request):
    return request.config.getoption("--fw-version") or fw_version_from_header()


@pytest.fixture(scope="session")
def expect_git(request):
    return request.config.getoption("--expect-git")


def parse_kv(line):
    """'A=1 B=x' -> {'A': '1', 'B': 'x'}"""
    return dict(m.groups() for m in re.finditer(r"(\w+)=(\S+)", line))


class NoiseWarning(UserWarning):
    """Шумовой предел не выполнен на стенде с известной наводкой (профиль hermes)."""


NOISE_WARNINGS = []


@pytest.fixture
def noise_limit(request):
    """Проверка шумового предела: noise_limit(условие, сообщение с цифрами).

    Профиль lab — обычный отказ теста. Профиль hermes — предупреждение NoiseWarning с цифрами,
    тест продолжается; список попадает в --noise-log и в сводку гейта как WARN."""
    soft = request.config.getoption("--bench") == "hermes"

    def check(cond, msg):
        if cond:
            return
        text = f"{request.node.name}: {msg}"
        if soft:
            NOISE_WARNINGS.append(text)
            warnings.warn(NoiseWarning(text))
        else:
            pytest.fail(text)
    return check


def pytest_sessionfinish(session):
    path = session.config.getoption("--noise-log")
    if path:
        Path(path).write_text("".join(w + "\n" for w in NOISE_WARNINGS), encoding="utf-8")
