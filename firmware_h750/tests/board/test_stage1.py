"""Stage 1 (0.7): non-blocking main loop, reliable link, watchdog.

USB CDC is always tested. USART1 tests are deferred (no adapter on J8):
they are skipped until --uart is given.
IWDG is tested if --debug-hex and --release-hex are given (flash the debug build,
DBG:HANG, then restore the release build); run_gate.ps1 passes both.
"""
import re
import subprocess
import time
from pathlib import Path

import pytest
import serial
from serial.tools import list_ports

from conftest import FW_ROOT, VID_PID, Device, parse_kv

pytestmark = pytest.mark.stage1

UART_DEFERRED = "USART1 deferred by owner"


def info_kv(dev):
    lines = dev.query("INFO?")
    assert len(lines) >= 4, lines
    return parse_kv(lines[3])


def comm(dev):
    lines = dev.query("COMM?")
    assert len(lines) == 2 and lines[0].startswith("USB ") and lines[1].startswith("UART "), lines
    return parse_kv(lines[0]), parse_kv(lines[1])


# ------------------------------------------------------------- USB CDC --------

def test_info_has_reset_and_loop_fields(dev):
    kv = info_kv(dev)
    assert kv["RESET"] in ("SW", "PIN", "POR", "IWDG", "WWDG", "LPWR")
    assert kv["WDG"] == "1000ms"
    assert int(kv["LOOPS"]) > 0
    assert int(kv["UPTIME"].rstrip("ms")) > 0


def test_silence_on_open(dev):
    """Port open: the instrument stays silent until a command arrives; no REF stream either."""
    dev.close()
    with serial.Serial(dev.name, 115200, timeout=0.1) as p:
        time.sleep(3.0)
        got = p.read(4096)
        assert got == b"", f"unsolicited output on open: {got[:200]!r}"
        p.write(b"PING\r\n")
        time.sleep(0.5)
        assert p.read(4096) == b"PONG\r\n"
        time.sleep(2.5)
        got = p.read(4096)
        assert got == b"", f"unsolicited output after a command: {got[:200]!r}"
    dev.open()


def test_long_line_128(dev):
    assert dev.query("X" * 127) == ["ERR unknown command"]
    assert dev.query("X" * 128) == ["ERR line too long"]
    assert dev.query("Y" * 1000) == ["ERR line too long"]
    assert dev.query("PING") == ["PONG"]
    usb, _ = comm(dev)
    assert int(usb["OVF"]) == 0


def test_dtr_low_drops_output(dev):
    """DTR = 0 (host port "closed"): replies do not accumulate and do not arrive later."""
    before, _ = comm(dev)
    dev.port.dtr = False
    time.sleep(0.2)
    dev.port.reset_input_buffer()
    dev.port.write(b"PING\r\n*IDN?\r\n")
    time.sleep(0.5)
    assert dev.port.read(4096) == b""
    dev.port.dtr = True
    time.sleep(0.2)
    assert dev.query("PING") == ["PONG"], "after DTR = 1 the first thing to arrive must be the reply to a new command"
    after, _ = comm(dev)
    assert int(after["CLOSED_DROP"]) > int(before["CLOSED_DROP"])


def test_pipelined_burst_in_order(dev):
    """300 commands in one block (more than the 1 KB receive buffer): all replies, in order."""
    cmds = []
    for i in range(300):
        if i == 100:
            cmds.append("TEMP?")
        elif i == 200:
            cmds.append("DHT?")
        else:
            cmds.append("PING" if i % 3 else "*IDN?")
    dev.port.reset_input_buffer()
    dev.port.write("".join(c + "\r\n" for c in cmds).encode("ascii"))
    lines = dev.read_lines(quiet_s=1.5, total_s=30.0)
    expected_kinds = []
    for c in cmds:
        expected_kinds.append({"PING": "PONG", "*IDN?": "HighSNR Lab,", "TEMP?": "DS", "DHT?": "DHT22 "}[c])
    assert len(lines) == len(cmds), f"{len(lines)} replies of {len(cmds)}"
    for i, (line, kind) in enumerate(zip(lines, expected_kinds)):
        assert line.startswith(kind), f"#{i}: {line!r}, expected {kind!r}"
    usb, _ = comm(dev)
    assert int(usb["OVF"]) == 0 and int(usb["DROP"]) == 0, usb


def test_main_loop_not_blocked_by_measurements(dev, record_property):
    """Long measurements run in steps: the longest main loop pass is shorter than 25 ms."""
    dev.query("INFO?")                       # reset LOOPMAX
    for cmd in ("ADC?", "REF?", "OW?", "TEMP?", "DHT?"):
        assert dev.query(cmd, total_s=6.0), cmd
    kv = info_kv(dev)
    loopmax = int(kv["LOOPMAX"].rstrip("us"))
    record_property("loopmax_us_during_measurements", loopmax)
    assert loopmax < 25000, f"LOOPMAX={loopmax} us"


def _reopen_cycles(dev, cycles, gap_s):
    loops_prev = int(info_kv(dev)["LOOPS"])
    for i in range(cycles):
        # Long reply while the port closes at once: the tail must not arrive after reopening
        dev.port.write(b"ADC?\r\n")
        time.sleep(0.05)
        dev.close()
        time.sleep(gap_s)
        dev.port = serial.Serial(dev.name, dev.baud, timeout=0.05, write_timeout=2)
        time.sleep(0.3)
        assert dev.port.read(4096) == b"", f"cycle {i}: unsolicited output after open"
        lines = dev.query("PING", total_s=3.0)
        assert lines == ["PONG"], f"cycle {i}: {lines}"
        loops = int(info_kv(dev)["LOOPS"])
        assert loops > loops_prev, f"cycle {i}: main loop stalled"
        loops_prev = loops


def test_reopen_20_cycles(dev, request):
    gap = float(request.config.getoption("--reopen-gap"))
    _reopen_cycles(dev, 20, gap)
    usb, _ = comm(dev)
    assert int(usb["OVF"]) == 0


# ---------------------------------------------------------------- IWDG --------

def _port_present(name):
    return any(p.device == name for p in list_ports.comports() if (p.vid, p.pid) == VID_PID)


def _wait_port(name, present, timeout_s):
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout_s:
        if _port_present(name) == present:
            return time.monotonic()
        time.sleep(0.02)
    return None


def _flash(hex_path, port):
    ps = FW_ROOT / "tools" / "flash_dfu.ps1"
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ps),
                        "-Hex", str(hex_path), "-Port", port, "-NoReadback"],
                       capture_output=True, text=True, timeout=120)
    assert r.returncode == 0, r.stdout + r.stderr
    return r.stdout


def test_iwdg_reset_on_hang(dev, request, record_property):
    dbg = request.config.getoption("--debug-hex")
    rel = request.config.getoption("--release-hex")
    if not dbg or not rel:
        pytest.skip("needs --debug-hex and --release-hex")
    dev.close()
    try:
        out = _flash(Path(dbg), dev.name)
        assert "IDN:" in out
        with serial.Serial(dev.name, 115200, timeout=0.05) as p:
            time.sleep(0.3)
            p.reset_input_buffer()
            p.write(b"DBG:HANG\r\n")
            deadline = time.monotonic() + 2.0
            reply = b""
            while b"\n" not in reply and time.monotonic() < deadline:
                reply += p.read(256)
            t_hang = time.monotonic()
            assert reply.startswith(b"OK hanging"), reply
            # the instrument does not answer while hung
            p.write(b"PING\r\n")
            time.sleep(0.3)
            assert b"PONG" not in p.read(256)
        # The reset moment is estimated by the instrument itself: time to the first reply after
        # restart minus its UPTIME (Windows detects the port disconnect late)
        assert _wait_port(dev.name, False, 5.0) is not None, "port did not disappear: no reset"
        assert _wait_port(dev.name, True, 10.0) is not None, "port did not come back after reset"
        time.sleep(0.3)
        d = Device(dev.name)
        try:
            t_q = time.monotonic()
            kv = info_kv(d)
            uptime_s = int(kv["UPTIME"].rstrip("ms")) / 1000.0
            dt = (t_q - t_hang) - uptime_s
            record_property("iwdg_reset_after_hang_s", f"{dt:.2f}")
            assert kv["RESET"] == "IWDG", kv
            assert dt <= 1.5, f"reset after {dt:.2f} s"
            fault = d.query("FAULT?")
            assert any(l.startswith("FAULT watchdog reset RESET=IWDG") for l in fault), fault
            assert d.query("PING") == ["PONG"]
        finally:
            d.close()
        print(f"IWDG: reset {dt:.2f} s after DBG:HANG")
    finally:
        _flash(Path(rel), dev.name)
        time.sleep(0.5)
        dev.open()
    assert info_kv(dev)["RESET"] == "SW"


# -------------------------------------------------------------- USART1 --------

@pytest.fixture(scope="module")
def uart(request):
    name = request.config.getoption("--uart")
    if not name:
        pytest.skip(UART_DEFERRED)
    p = serial.Serial(name, 115200, timeout=0.05, write_timeout=2)
    p.reset_input_buffer()
    p.write(b"PING\r\n")
    time.sleep(0.3)
    if b"PONG" not in p.read(256):
        p.close()
        pytest.skip(f"{UART_DEFERRED}: no PING reply on {name}")
    yield p
    p.close()


def _uart_read_lines(p, n, total_s):
    buf = b""
    t0 = time.monotonic()
    while buf.count(b"\n") < n and time.monotonic() - t0 < total_s:
        buf += p.read(4096)
    return [l.decode("ascii", "replace").rstrip("\r") for l in buf.split(b"\n") if l]


def test_uart_1000_commands_no_leak_to_usb(dev, uart):
    dev.port.reset_input_buffer()
    uart.reset_input_buffer()
    for i in range(0, 1000, 50):
        uart.write(b"PING\r\n" * 50)
        if i % 200 == 0:
            assert dev.query("PING") == ["PONG"]
    lines = _uart_read_lines(uart, 1000, 30.0)
    assert lines.count("PONG") == 1000, f"UART: {len(lines)} lines"
    time.sleep(0.3)
    assert dev.port.read(65536) == b"", "USART1 replies leaked into USB"
    _, u = comm(dev)
    assert int(u["FE"]) == 0 and int(u["NE"]) == 0 and int(u["ORE"]) == 0 and int(u["LOST"]) == 0, u


def test_uart_no_loss_during_dht_temp(dev, uart):
    uart.reset_input_buffer()
    for k in range(5):
        dev.port.write(b"DHT?\r\nTEMP?\r\n")
        uart.write(b"PING\r\n" * 40)
        time.sleep(0.2)
    lines = _uart_read_lines(uart, 200, 20.0)
    assert lines.count("PONG") == 200
    usb = dev.read_lines(quiet_s=1.0, total_s=10.0)
    assert sum(l.startswith("DHT22") for l in usb) == 5
    assert sum(l.startswith("DS") for l in usb) == 5


def test_uart_long_line(uart):
    uart.reset_input_buffer()
    uart.write(b"Z" * 200 + b"\r\nPING\r\n")
    assert _uart_read_lines(uart, 2, 3.0) == ["ERR line too long", "PONG"]


def test_uart_reply_only_to_source(dev, uart):
    uart.reset_input_buffer()
    dev.port.reset_input_buffer()
    assert dev.query("*IDN?")[0].startswith("HighSNR Lab,")
    time.sleep(0.3)
    assert uart.read(4096) == b""
