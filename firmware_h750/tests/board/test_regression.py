"""On-board regression tests: format and limits of command replies.

Reference replies come from firmware 0.5. Limits are for a bench with dividers T1..T5, REF (R6 = R7),
one DS18B20 and a DHT22 at room conditions.
"""
import re

import pytest

from conftest import parse_kv

IDN_RE = re.compile(r"^HighSNR Lab,HSL-TMP-H750,([0-9A-F]{24}),(\S+)$")
FLOAT = r"[-+]?\d+(?:\.\d+)?"


# ---------------------------------------------------------------- regression ----

@pytest.mark.regression
def test_ping(dev):
    assert dev.query("PING") == ["PONG"]


@pytest.mark.regression
def test_idn_format(dev, fw_version):
    line = dev.query1("*IDN?")
    m = IDN_RE.match(line)
    assert m, line
    ver = m.group(2)
    assert ver.split("+", 1)[0] == fw_version, f"version {ver}, expected {fw_version}"


@pytest.mark.regression
def test_info_fields(dev):
    lines = dev.query("INFO?")
    assert len(lines) >= 2, lines
    a = parse_kv(lines[0])
    assert a["CPUID"] == "0x411FC271"
    assert a["DEV"] == "0x450"
    assert a["FLASH"] == "128K"
    b = parse_kv(lines[1])
    assert re.fullmatch(r"[0-9A-F]{24}", b["UID"])
    assert b["SYSCLK"] == "240000000Hz"
    assert b["HCLK"] == "120000000Hz"
    assert b["HSE"] == "ok"


@pytest.mark.regression
def test_uid_same_in_idn_and_info(dev):
    uid_idn = IDN_RE.match(dev.query1("*IDN?")).group(1)
    uid_info = parse_kv(dev.query("INFO?")[1])["UID"]
    assert uid_idn == uid_info


@pytest.mark.regression
def test_fault_none(dev):
    assert dev.query("FAULT?") == ["FAULT none"]


@pytest.mark.regression
def test_usb_configured(dev):
    kv = parse_kv(dev.query1("USB?"))
    assert kv["STATE"] == "CONFIGURED"
    assert kv["DTR"] == "1"
    assert kv["USBCLK"] == "PLL1Q"
    assert kv["UART_OVR"] == "0"


@pytest.mark.regression
def test_adc_ranges(dev, noise_limit):
    lines = dev.query("ADC?")
    assert len(lines) == 7, lines
    m = re.match(rf"^VREFINT code=({FLOAT}) sd=({FLOAT}) cal=(\d+) VDDA=({FLOAT})V$", lines[0])
    assert m, lines[0]
    vdda = float(m.group(4))
    assert 3.2 <= vdda <= 3.45, vdda
    chans = {}
    for line in lines[1:]:
        m = re.match(rf"^(\S+)\s+(PA\d) INP(\d+) code=({FLOAT}) sd=({FLOAT}) min=(\d+) max=(\d+) "
                     rf"ratio=({FLOAT}) V=({FLOAT})$", line)
        assert m, line
        name = m.group(1)
        code, sd, mn, mx = float(m.group(4)), float(m.group(5)), int(m.group(6)), int(m.group(7))
        ratio = float(m.group(8))
        assert 0 <= mn <= code <= mx <= 65535, line
        noise_limit(sd < 200, f"sd={sd} >= 200: {line}")
        assert 0.0 <= ratio <= 1.0, line
        chans[name] = ratio
    assert list(chans) == ["T1", "T2", "T3", "T4", "T5", "REF"]
    assert 0.499 <= chans["REF"] <= 0.501, chans["REF"]


@pytest.mark.regression
def test_ref_format(dev):
    line = dev.query1("REF?")
    m = re.match(rf"^REF code=({FLOAT}) sd=({FLOAT}) sem=({FLOAT}) n=4096 ratio=({FLOAT}) "
                 rf"dev=([-+]\d+)ppm$", line)
    assert m, line
    assert 0.499 <= float(m.group(4)) <= 0.501
    assert abs(int(m.group(5))) < 2000


@pytest.mark.regression
def test_ow_finds_sensor(dev):
    lines = dev.query("OW?")
    m = re.match(r"^OW LINE=1 COUNT=(\d+)$", lines[0])
    assert m, lines
    count = int(m.group(1))
    assert count >= 1
    assert len(lines) == 1 + count
    for i, line in enumerate(lines[1:]):
        assert re.match(rf"^OW{i} ROM=[0-9A-F]{{16}} FAM=0x[0-9A-F]{{2}}$", line), line


@pytest.mark.regression
def test_temp_range(dev):
    lines = dev.query("TEMP?", total_s=6.0)
    assert lines, "no reply to TEMP?"
    for line in lines:
        m = re.match(rf"^DS\d ROM=[0-9A-F]{{16}} T=({FLOAT})C raw=0x[0-9A-F]{{4}} res=(\d+)b t=(\d+)ms$", line)
        assert m, line
        assert 10.0 <= float(m.group(1)) <= 40.0, line
        assert m.group(2) == "12"
        assert 0 < int(m.group(3)) <= 850


@pytest.mark.regression
def test_dht_sane(dev):
    line = dev.query1("DHT?")
    m = re.match(rf"^DHT22 RH=({FLOAT})% T=({FLOAT})C raw=[0-9A-F]{{10}}$", line)
    assert m, line
    assert 5.0 <= float(m.group(1)) <= 95.0, line
    assert 10.0 <= float(m.group(2)) <= 40.0, line


@pytest.mark.regression
def test_help_lists_commands(dev):
    line = dev.query1("HELP")
    for cmd in ("*IDN?", "INFO?", "USB?", "FAULT?", "ADC?", "REF?", "OW?", "TEMP?", "DHT?", "DFU", "PING"):
        assert cmd in line.split(), cmd


@pytest.mark.regression
def test_unknown_command(dev):
    assert dev.query("UNKNOWN") == ["ERR unknown command"]
    assert dev.query("PING?") == ["ERR unknown command"]


@pytest.mark.regression
def test_long_line(dev):
    # Since 0.7 the line buffer is 128 bytes: 127 characters are still parsed, 128 and more is an error
    # (64 bytes in 0.5–0.6)
    assert dev.query("X" * 127) == ["ERR unknown command"]
    assert dev.query("X" * 128) == ["ERR line too long"]
    assert dev.query("X" * 300) == ["ERR line too long"]
    assert dev.query("PING") == ["PONG"]   # parsing recovers after an overflow


@pytest.mark.regression
@pytest.mark.parametrize("raw", [b"  ping\t\r\n", b"PiNg\r\n", b"ping\n", b"ping\r", b"\tPING  \n"])
def test_whitespace_and_case(dev, raw):
    assert dev.query_raw(raw) == ["PONG"]


@pytest.mark.regression
def test_empty_lines_ignored(dev):
    assert dev.query_raw(b"\r\n\r\n\nPING\r\n") == ["PONG"]


@pytest.mark.regression
def test_blank_line_is_unknown(dev):
    # 0.5 behaviour: a line of spaces only is not empty before trimming -> "unknown command"
    assert dev.query_raw(b"  \t\r\n") == ["ERR unknown command"]


@pytest.mark.regression
def test_idn_lowercase(dev):
    assert IDN_RE.match(dev.query1("*idn?"))


@pytest.mark.regression
def test_port_reopen(dev):
    # The link must survive closing the terminal and reopening at another baud rate
    dev.reopen(baud=9600)
    assert dev.query("PING") == ["PONG"]
    dev.reopen()
    assert dev.query("PING") == ["PONG"]


# ------------------------------------------------------------------ stage 0 ----

@pytest.mark.stage0
def test_idn_has_git(dev, fw_version, expect_git):
    ver = IDN_RE.match(dev.query1("*IDN?")).group(2)
    base, _, git = ver.partition("+")
    assert base == fw_version
    assert git and git != "nogit", ver
    if expect_git:
        assert git == expect_git, f"board has {git}, expected {expect_git}"


@pytest.mark.stage0
def test_info_fw_line_matches_idn(dev):
    lines = dev.query("INFO?")
    assert len(lines) >= 3, lines
    kv = parse_kv(lines[2])
    ver = IDN_RE.match(dev.query1("*IDN?")).group(2)
    assert f"{kv['FW']}+{kv['GIT']}" == ver


@pytest.mark.stage0
def test_ref_ppm_consistent(dev):
    # dev = (ratio / 0.5 - 1) * 1e6 (sensor_math.c), ratio = (code + 0.5) / 65536 (since 0.8)
    line = dev.query1("REF?")
    kv = parse_kv(line)
    code, ratio = float(kv["code"]), float(kv["ratio"])
    ppm = int(kv["dev"].rstrip("ppm"))
    # output rounding: code to 0.005 (7.6e-8 in ratio) and ratio to 5e-8
    assert abs((code + 0.5) / 65536 - ratio) < 2e-7
    assert abs((ratio / 0.5 - 1) * 1e6 - ppm) <= 1.0


@pytest.mark.stage0
def test_vdda_consistent(dev):
    kv = parse_kv(dev.query("ADC?")[0])
    code, cal, vdda = float(kv["code"]), int(kv["cal"]), float(kv["VDDA"].rstrip("V"))
    assert abs(3.3 * cal / code - vdda) < 2e-4


@pytest.mark.stage0
def test_temp_raw_consistent(dev):
    for line in dev.query("TEMP?", total_s=6.0):
        kv = parse_kv(line)
        raw = int(kv["raw"], 16)
        raw = raw - 0x10000 if raw & 0x8000 else raw
        assert abs(raw / 16 - float(kv["T"].rstrip("C"))) < 1e-4, line


@pytest.mark.stage0
def test_dht_raw_consistent(dev):
    line = dev.query1("DHT?")
    kv = parse_kv(line)
    b = bytes.fromhex(kv["raw"])
    assert (sum(b[:4]) & 0xFF) == b[4]
    rh = ((b[0] << 8) | b[1]) / 10
    t10 = ((b[2] & 0x7F) << 8) | b[3]
    t = -t10 / 10 if b[2] & 0x80 else t10 / 10
    assert abs(rh - float(kv["RH"].rstrip("%"))) < 0.051
    assert abs(t - float(kv["T"].rstrip("C"))) < 0.051
