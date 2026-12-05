"""Stage 3 (0.9): non-blocking DS18B20, DHT22 via EXTI without disabling interrupts, error counters.

1-Wire bus shorted to 0, sensor disconnect and conversion timeout are checked by unit
tests on a simulated bus (tests/host/test_sensors.c); on the board they need modified
wiring and are deferred.
"""
import time

import pytest

from conftest import parse_kv

pytestmark = pytest.mark.stage3

HW_DEFERRED = "needs bus short / sensor removal (hardware change)"


def sensdiag(dev):
    lines = dev.query("SENSDIAG?")
    assert lines and lines[0].startswith("OWBUS0 "), lines
    out = {"bus": [], "ds": [], "dht": None, "hdr": None}
    for line in lines:
        kv = parse_kv(line)
        if line.startswith("OWBUS"):
            out["bus"].append(kv)
        elif line.startswith("DS CYCLES="):
            out["hdr"] = kv
        elif line.startswith("DS"):
            out["ds"].append(kv)
        elif line.startswith("DHT22 "):
            out["dht"] = kv
    return out


def loopmax(dev):
    return int(parse_kv(dev.query("INFO?")[3])["LOOPMAX"].rstrip("us"))


def test_sensdiag_buses(dev):
    d = sensdiag(dev)
    assert len(d["bus"]) == 2
    assert d["bus"][0]["PIN"] == "PB10" and d["bus"][0]["EN"] == "1" and d["bus"][0]["LINE"] == "1"
    assert d["bus"][1]["PIN"] == "PB11" and d["bus"][1]["EN"] == "0"     # spare
    assert int(d["hdr"]["SENSORS"]) >= 1


def test_temp_waits_750ms_without_blocking(dev, record_property):
    loopmax(dev)                                   # reset LOOPMAX
    t0 = time.monotonic()
    lines = dev.query("TEMP?", total_s=6.0)
    dt = time.monotonic() - t0
    assert lines and all(" T=" in l for l in lines), lines
    for line in lines:
        kv = parse_kv(line)
        assert 750 <= int(kv["t"].rstrip("ms")) <= 1000, line
    lm = loopmax(dev)
    record_property("temp_query_s", f"{dt:.2f}")
    record_property("loopmax_us_temp", lm)
    assert lm < 25000


def test_temp_repeated_no_errors(dev, record_property):
    before = sensdiag(dev)
    for _ in range(5):
        lines = dev.query("TEMP?", total_s=6.0)
        assert lines and all(" T=" in l for l in lines), lines
    after = sensdiag(dev)
    for a, b in zip(before["ds"], after["ds"]):
        assert int(b["OK"]) - int(a["OK"]) >= 5, (a, b)
        for k in ("CRC", "POR", "ZERO", "FAIL"):
            assert b[k] == a[k], (k, a, b)
        record_property(f"{b['ROM']}_retries", b["RETRY"])
    assert after["bus"][0]["BUS_LOW"] == before["bus"][0]["BUS_LOW"]
    assert after["bus"][0]["TIMEOUTS"] == before["bus"][0]["TIMEOUTS"]


def test_dht_cache_within_2s(dev):
    first = dev.query1("DHT?", total_s=6.0)
    assert first.startswith("DHT22 RH="), first
    reads = int(sensdiag(dev)["dht"]["READS"])
    t0 = time.monotonic()
    second = dev.query1("DHT?")
    assert time.monotonic() - t0 < 1.0
    assert second == first                         # from cache
    assert int(sensdiag(dev)["dht"]["READS"]) == reads


def test_dht_new_read_after_2s(dev):
    dev.query1("DHT?", total_s=6.0)
    reads = int(sensdiag(dev)["dht"]["READS"])
    time.sleep(2.2)
    line = dev.query1("DHT?", total_s=6.0)
    assert line.startswith("DHT22 RH="), line
    assert int(sensdiag(dev)["dht"]["READS"]) == reads + 1


def test_dht_reads_do_not_disturb_adc_windows(dev, record_property):
    """DHT22 without disabling interrupts: ADC windows are not late during DHT22 polls."""
    dev.query("NPLC 1")
    try:
        dev.query("ADC?", total_s=8.0)
        dev.query("ADCDIAG RESET")
        before = sensdiag(dev)["dht"]
        for _ in range(5):
            time.sleep(2.1)
            assert dev.query1("DHT?", total_s=6.0).startswith("DHT22 RH=")
            dev.query("ADC?", total_s=8.0)
        kv = {}
        for line in dev.query("ADCDIAG?"):
            kv.update(parse_kv(line))
        after = sensdiag(dev)["dht"]
        nom = float(kv["NOM"].rstrip("us"))
        lo, hi = float(kv["MIN"].rstrip("us")), float(kv["MAX"].rstrip("us"))
        record_property("win_during_dht_us", f"{lo:.3f}..{hi:.3f} (nom {nom:.3f})")
        record_property("dht_errors", {k: int(after[k]) - int(before[k])
                                       for k in ("NO_RESP", "TIMEOUT", "CRC", "FRAME")})
        assert int(kv["LATE"]) == 0 and int(kv["TIMEOUTS"]) == 0, kv
        assert abs(lo - nom) <= nom * 1e-4 and abs(hi - nom) <= nom * 1e-4, kv
        assert int(after["OK"]) - int(before["OK"]) >= 5
    finally:
        dev.query("NPLC 5")


def test_dht_error_rate(dev, record_property):
    before = sensdiag(dev)["dht"]
    ok = 0
    for _ in range(10):
        time.sleep(2.05)
        if dev.query1("DHT?", total_s=6.0).startswith("DHT22 RH="):
            ok += 1
    after = sensdiag(dev)["dht"]
    errs = {k: int(after[k]) - int(before[k]) for k in ("NO_RESP", "TIMEOUT", "CRC", "FRAME", "LINE_LOW")}
    record_property("dht_10_reads", f"ok={ok} errors={errs}")
    assert ok >= 9, errs


@pytest.mark.skip(reason=HW_DEFERRED)
def test_bus_stuck_low_reported():
    pass


@pytest.mark.skip(reason=HW_DEFERRED)
def test_sensor_removed_reported():
    pass
