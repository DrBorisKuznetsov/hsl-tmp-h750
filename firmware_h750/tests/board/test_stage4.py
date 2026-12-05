"""Stage 4 (0.10): SCPI, reduced set. Legacy commands are covered by the stage 0–3 tests.

Commands (not queries) return nothing; errors only through :SYST:ERR?.
"""
import re
import time

import pytest

pytestmark = pytest.mark.stage4

NAN = 9.91e37
SCAN_DEFAULT = "(@101,102,103,104,105,106,201,301,302)"


def send(dev, cmd):
    """A command without a reply: there must be no reply."""
    lines = dev.query(cmd, quiet_s=0.2, total_s=0.6)
    assert lines == [], (cmd, lines)


def errors(dev):
    out = []
    for _ in range(20):
        line = dev.query1(":SYST:ERR?")
        code = int(line.split(",")[0])
        if code == 0:
            return out
        out.append(code)
    return out


def nums(line):
    return [float(x) for x in line.split(",")]


@pytest.fixture
def clean(dev):
    dev.query("*CLS", total_s=0.5)
    dev.query("*RST", total_s=0.5)
    yield
    dev.query("*RST;*CLS", total_s=0.5)
    dev.query(":CAL:DEF", total_s=0.5)


def test_idn_and_no_error(dev, clean):
    idn = dev.query1("*IDN?")
    assert idn.startswith("HighSNR Lab,HSL-TMP-H750,")
    assert dev.query1(":SYST:ERR?") == '0,"No error"'
    assert dev.query1(":syst:err:coun?") == "0"


def test_errors_go_to_queue(dev, clean):
    send(dev, ":FOO")
    send(dev, ":SENS:NPLC 3")
    send(dev, ":SENS:LINE 55")
    send(dev, ":MEAS? (@107)")
    assert errors(dev) == [-113, -222, -224, -222]


def test_queue_overflow_8(dev, clean):
    for _ in range(10):
        send(dev, ":FOO")
    assert dev.query1(":SYST:ERR:COUN?") == "8"
    e = errors(dev)
    assert e == [-113] * 7 + [-350]


def test_settings_and_compound(dev, clean):
    assert dev.query1(":SENS:NPLC 2;NPLC?;LINE?") == "2;50"
    assert dev.query1(":SENS:LINE 60;LINE?;:SENS:NPLC?") == "60;2"
    send(dev, "*RST")
    assert dev.query1(":SENS:NPLC?;LINE?") == "5;50"
    assert dev.query1(":ROUT:SCAN?") == SCAN_DEFAULT
    assert dev.query1(":TRIG:TIM?;:INIT:CONT?") == "2.0;0"
    assert errors(dev) == []


def test_meas_waits_for_new_cycle(dev, clean, record_property):
    t0 = time.monotonic()
    line = dev.query1(":MEAS? (@101:106)", total_s=10.0)
    dt = time.monotonic() - t0
    v = nums(line)
    record_property("meas_101_106_s", f"{dt:.2f}")
    record_property("meas_101_106", line)
    assert len(v) == 6
    assert 0.499 <= v[5] <= 0.501                      # REF
    assert 10.0 < v[4] < 45.0                          # T5 is the room
    assert all(x == NAN for x in v[:4])                # T1..T4 free: OPEN -> 9.91E+37
    assert 0.6 <= dt <= 2.5                            # NPLC 5: up to two cycles of ~0.67 s
    assert errors(dev) == []


def test_fetch_is_immediate(dev, clean):
    dev.query1(":MEAS? (@105)", total_s=10.0)
    t0 = time.monotonic()
    line = dev.query1(":FETC?")
    assert time.monotonic() - t0 < 0.6
    assert len(nums(line)) == 9                        # default scan
    st = dev.query1(":FETC:STAT? (@101,105,106)")
    assert st == "OPEN,OK,OK", st
    raw = nums(dev.query1(":FETC:RAW? (@106,201)"))
    assert 32500 < raw[0] < 33000 and raw[1] == NAN


def test_meas_digital(dev, clean, record_property):
    line = dev.query1(":MEAS? (@201,301,302)", total_s=10.0)
    record_property("meas_201_301_302", line)
    t_ds, t_dht, rh = nums(line)
    assert 5.0 < t_ds < 45.0
    assert 5.0 < t_dht < 45.0
    assert 5.0 < rh < 95.0
    assert dev.query1(":FETC:STAT? (@201,301,302)") == "OK,OK,OK"
    assert errors(dev) == []


def test_scan_list(dev, clean):
    send(dev, ":ROUT:SCAN (@105,106)")
    assert dev.query1(":ROUT:SCAN?") == "(@105,106)"
    dev.query1(":MEAS?", total_s=10.0)
    assert len(nums(dev.query1(":FETC?"))) == 2
    assert dev.query1(":FETC:STAT? (@101,105)") == "OFF,OK"
    assert nums(dev.query1(":FETC? (@101)")) == [NAN]
    send(dev, "*RST")
    assert dev.query1(":ROUT:SCAN?") == SCAN_DEFAULT


def test_onewire_list_and_map(dev, clean):
    lst = dev.query1(":SENS:OWIR:LIST?").split(",")
    n = int(lst[0])
    assert n >= 1 and len(lst) == n + 1
    rom = lst[1]
    assert re.fullmatch(r"[0-9A-F]{16}", rom)
    send(dev, f":SENS:OWIR:MAP 201,{rom}")
    assert dev.query1(":SENS:OWIR:MAP? 201") == f"201:{rom}"
    assert dev.query1(":SENS:OWIR:MAP? 202") == "202:NONE"
    t = nums(dev.query1(":MEAS? (@201)", total_s=10.0))[0]
    assert 5.0 < t < 45.0
    bad = rom[:-2] + ("00" if rom[-2:] != "00" else "01")
    send(dev, f":SENS:OWIR:MAP 202,{bad}")              # ROM CRC mismatch
    send(dev, f":SENS:OWIR:MAP 203,{rom}")              # the same ROM on a second channel
    assert errors(dev) == [-224, -221]
    send(dev, ":SENS:OWIR:MAP 201,NONE")
    assert dev.query1(":SENS:OWIR:MAP? 201") == "201:NONE"


def test_calibration_params(dev, clean):
    send(dev, ":CAL:RTOP 99500,(@105)")
    assert dev.query1(":CAL:RTOP? (@104,105)") == "100000.0,99500.0"
    send(dev, ":CAL:BETA 3435,10000,(@101)")
    assert dev.query1(":CAL:BETA? (@101,102)") == "3435.0,10000.0,3950.0,100000.0"
    send(dev, ":CAL:RTOP 500")
    assert errors(dev) == [-222]
    send(dev, ":CAL:DEF")
    assert dev.query1(":CAL:RTOP? (@105)") == "100000.0"


def test_diag(dev, clean, record_property):
    d = dev.query1(":DIAG?").split(",")
    record_property("diag", ",".join(d))
    assert len(d) == 10 and d[0] == "HSE" and d[1] == "240"
    assert 3.15 < float(d[2]) < 3.45 and 15.0 < float(d[3]) < 70.0
    r = nums(dev.query1(":DIAG:REF?"))
    assert len(r) == 4 and 0.499 < r[2] < 0.501 and abs(r[3]) < 2000
    send(dev, ":DIAG:REF? 65")
    assert errors(dev) == [-222]


def test_led_modes(dev, clean):
    for m in ("OFF", "IDENT", "AUTO"):
        send(dev, f":SYST:LED {m}")
        assert dev.query1(":SYST:LED?") == m


def test_deferred_in_compound(dev, clean):
    line = dev.query1("*IDN?;:MEAS? (@106)", total_s=10.0)
    idn, ref = line.rsplit(";", 1)
    assert idn.startswith("HighSNR Lab") and 0.499 < float(ref) < 0.501


def test_new_line_interrupts_meas(dev, clean):
    dev.port.reset_input_buffer()
    dev.port.write(b":MEAS? (@101:106)\r\n")
    time.sleep(0.05)
    lines = dev.query("*IDN?", total_s=3.0, quiet_s=1.5)
    assert len(lines) == 1 and lines[0].startswith("HighSNR Lab"), lines
    assert errors(dev) == [-410]


def test_legacy_commands_still_work(dev, clean):
    assert dev.query1("PING") == "PONG"
    assert dev.query1("NPLC?") == "NPLC 5"
    assert dev.query("NTC?", total_s=8.0)[0].startswith("NTC SEQ=")
