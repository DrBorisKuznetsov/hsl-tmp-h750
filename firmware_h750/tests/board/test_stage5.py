"""Этап 5 (0.10): калибровки во внешней flash W25Q64 (QSPI), две копии A/B с CRC-32.

:DIAG? поля 9 и 10: JEDEC ID flash и текущая копия с номером (A1, B2; -0 — пусто).
Тесты стирают хранилище (:CAL:DEF) в начале и в конце: сохранённые калибровки теряются.
"""
import time

import pytest

from test_stage4 import errors, send

pytestmark = pytest.mark.stage5


def diag(dev):
    return dev.query1(":DIAG?").split(",")


def reboot(dev):
    try:
        dev.query(":SYST:REB", total_s=0.5)
    except Exception:
        pass                # Linux: чтение из исчезающего порта бросает исключение
    dev.close()
    time.sleep(2.0)         # дождаться отключения, чтобы не открыть старый узел
    deadline = time.monotonic() + 15.0
    while True:
        time.sleep(1.0)
        try:
            dev.open()
            if dev.query1("*IDN?").startswith("HighSNR Lab"):
                return
        except Exception:
            dev.close()
            if time.monotonic() > deadline:
                raise


@pytest.fixture
def store(dev):
    dev.query("*RST;*CLS", total_s=0.5)
    send(dev, ":CAL:DEF")
    assert errors(dev) == []
    yield
    dev.query("*RST;*CLS", total_s=0.5)
    dev.query(":CAL:DEF", total_s=1.5)


def test_flash_present(dev, store, record_property):
    d = diag(dev)
    record_property("jedec", d[8])
    assert d[8] == "EF4017"            # Winbond W25Q64
    assert d[9] == "-0"


def test_store_alternates_and_survives_reboot(dev, store):
    send(dev, ":CAL:RTOP 99500,(@105)")
    send(dev, ":CAL:BETA 3435,10000,(@101)")
    send(dev, ":SENS:NPLC 2")
    send(dev, ":CAL:STOR")
    assert errors(dev) == []
    assert diag(dev)[9] == "A1"
    send(dev, ":CAL:RTOP 99600,(@105)")
    send(dev, ":CAL:STOR")
    assert errors(dev) == []
    assert diag(dev)[9] == "B2"

    reboot(dev)
    assert diag(dev)[9] == "B2"
    assert dev.query1(":CAL:RTOP? (@104,105)") == "100000.0,99600.0"
    assert dev.query1(":CAL:BETA? (@101)") == "3435.0,10000.0"
    assert dev.query1(":SENS:NPLC?") == "2"

    send(dev, ":CAL:DEF")
    assert errors(dev) == []
    assert diag(dev)[9] == "-0"
    assert dev.query1(":CAL:RTOP? (@105)") == "100000.0"
    reboot(dev)
    assert diag(dev)[9] == "-0"
    assert dev.query1(":CAL:RTOP? (@105)") == "100000.0"
    assert dev.query1(":SENS:NPLC?") == "5"


def test_corrupt_copy_falls_back(dev, store):
    """Порча записи A/B (сервисная CALCORRUPT): загрузка берёт верную копию, затем умолчания."""
    send(dev, ":CAL:RTOP 99500,(@105)")
    send(dev, ":CAL:STOR")
    send(dev, ":CAL:RTOP 99600,(@105)")
    send(dev, ":CAL:STOR")
    assert errors(dev) == []
    assert diag(dev)[9] == "B2"

    assert dev.query1("CALCORRUPT B").startswith("OK")
    reboot(dev)
    assert diag(dev)[9] == "A1"                       # B испорчена: загружена A
    assert dev.query1(":CAL:RTOP? (@105)") == "99500.0"

    send(dev, ":CAL:STOR")                            # запись идёт в B и чинит её
    assert errors(dev) == []
    assert diag(dev)[9] == "B2"
    reboot(dev)
    assert diag(dev)[9] == "B2"

    assert dev.query1("CALCORRUPT A").startswith("OK")
    assert dev.query1("CALCORRUPT B").startswith("OK")
    reboot(dev)
    assert diag(dev)[9] == "-0"                       # обе испорчены: заводские значения
    assert dev.query1(":CAL:RTOP? (@105)") == "100000.0"


def test_store_refused_in_continuous(dev, store):
    send(dev, ":INIT:CONT ON")
    send(dev, ":CAL:STOR")
    send(dev, ":INIT:CONT OFF")
    assert errors(dev) == [-200]
    assert diag(dev)[9] == "-0"


def test_store_timing(dev, store, record_property):
    t0 = time.monotonic()
    assert dev.query1(":CAL:STOR;:SYST:ERR?", total_s=3.0) == '0,"No error"'
    dt = time.monotonic() - t0
    record_property("store_s", round(dt, 3))
    assert dt < 1.0
