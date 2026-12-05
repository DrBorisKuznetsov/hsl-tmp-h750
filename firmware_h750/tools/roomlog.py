"""Многосуточный сбор данных по помещению с HSL-TMP H750 (нужен pyserial).

Каждые --interval с (по умолчанию 10): :MEAS? по всем каналам (101..106 NTC и REF, 201 DS18B20,
301/302 DHT22 T/RH), :FETC:STAT?, :FETC:RAW? (коды АЦП), INFO? (TMCU, время работы, причина
сброса). Строка CSV в файл суток <dir>/roomlog_YYYY-MM-DD.csv (по местному времени), события —
в <dir>/roomlog_events.log: открытие/потеря порта, перезагрузка прибора (UPTIME уменьшился),
ошибки обмена, :SYST:ERR? не пустой.

Порт ищется по USB 0483:5740 (или --port); при потере — повтор каждые 5 с без ограничения.
Работает до остановки (SIGTERM/Ctrl+C) или --hours. Запуск как служба systemd --user —
tools/roomlog.service.

python tools/roomlog.py --dir ~/roomlog
python tools/roomlog.py --dir /tmp/rl --interval 2 --hours 0.01      # короткая проверка
"""
import argparse
import math
import os
import signal
import sys
import time
from datetime import datetime, timezone

import serial
from serial.tools import list_ports

VID_PID = (0x0483, 0x5740)
CHANNELS = ["101", "102", "103", "104", "105", "106", "201", "301", "302"]
NAMES = ["T1", "T2", "T3", "T4", "T5", "REF_q", "DS1", "DHT_T", "DHT_RH"]
SCAN = "(@" + ",".join(CHANNELS) + ")"
NAN_MARK = 9.0e37               # SCPI 9.91E+37 — нет значения

HEADER = (["utc", "local", "unix"] + NAMES + ["raw_" + n for n in NAMES[:6]]
          + ["stat_" + n for n in NAMES] + ["tmcu", "uptime_s", "reset", "fw"])


def find_port():
    p = [x.device for x in list_ports.comports() if (x.vid, x.pid) == VID_PID]
    return p[0] if len(p) == 1 else None


def num(s):
    try:
        v = float(s)
    except ValueError:
        return None
    return None if (math.isnan(v) or abs(v) > NAN_MARK) else v


def fmt(v, nd):
    return "" if v is None else f"{v:.{nd}f}"


class Logger:
    def __init__(self, a):
        self.a = a
        self.dir = os.path.expanduser(a.dir)
        os.makedirs(self.dir, exist_ok=True)
        self.ev = open(os.path.join(self.dir, "roomlog_events.log"), "a", encoding="utf-8", buffering=1)
        self.port = None
        self.day = None
        self.csv = None
        self.last_uptime = None
        self.stop = False
        self.rows = 0
        self.errors = 0

    def event(self, msg):
        line = f"{datetime.now().astimezone().isoformat(timespec='seconds')} {msg}"
        self.ev.write(line + "\n")
        print(line, flush=True)

    # ---------- порт ----------
    def open(self):
        name = self.a.port or find_port()
        if not name:
            return False
        try:
            self.port = serial.Serial(name, 115200, timeout=0.1, write_timeout=2)
            time.sleep(0.3)
            self.port.reset_input_buffer()
            self.event(f"PORT_OPEN {name}")
            return True
        except (serial.SerialException, OSError) as e:
            self.port = None
            self.event(f"PORT_OPEN_FAIL {name}: {e}")
            return False

    def close(self):
        if self.port is not None:
            try:
                self.port.close()
            except Exception:
                pass
            self.port = None

    def query(self, cmd, total_s=10.0, quiet_s=0.3):
        """Строки ответа; исключение — потеря порта."""
        self.port.reset_input_buffer()
        self.port.write((cmd + "\r\n").encode())
        buf = b""
        t0 = last = time.monotonic()
        while time.monotonic() - t0 < total_s:
            d = self.port.read(4096)
            if d:
                buf += d
                last = time.monotonic()
            elif buf and time.monotonic() - last > quiet_s:
                break
        return [l.strip() for l in buf.decode(errors="replace").splitlines() if l.strip()]

    # ---------- файл суток ----------
    def csv_for(self, now):
        day = now.strftime("%Y-%m-%d")
        if day != self.day:
            if self.csv:
                self.csv.close()
            path = os.path.join(self.dir, f"roomlog_{day}.csv")
            new = not os.path.exists(path) or os.path.getsize(path) == 0
            self.csv = open(path, "a", encoding="utf-8", buffering=1)
            if new:
                self.csv.write(",".join(HEADER) + "\n")
            self.day = day
        return self.csv

    # ---------- один отсчёт ----------
    def sample(self):
        vals = self.query(":MEAS? " + SCAN, total_s=15.0)
        if not vals:
            raise TimeoutError("no answer to :MEAS?")
        meas = [num(x) for x in vals[-1].split(",")]
        stat = (self.query(":FETC:STAT? " + SCAN) or [""])[-1].split(",")
        raw = [num(x) for x in (self.query(":FETC:RAW? " + SCAN) or [""])[-1].split(",")]
        err = (self.query(":SYST:ERR?") or [""])[-1]
        info = {}
        for line in self.query("INFO?"):
            for tok in line.split():
                if "=" in tok:
                    k, v = tok.split("=", 1)
                    info[k] = v
        if len(meas) != len(CHANNELS) or len(stat) != len(CHANNELS):
            raise ValueError(f"bad answer: meas={vals} stat={stat}")
        if not err.startswith("0,"):
            self.event(f"SCPI_ERROR {err}")
        uptime = num(info.get("UPTIME", "").rstrip("ms"))
        uptime = None if uptime is None else uptime / 1000.0
        if uptime is not None and self.last_uptime is not None and uptime < self.last_uptime:
            self.event(f"DEVICE_REBOOT uptime {self.last_uptime:.0f}s -> {uptime:.0f}s "
                       f"RESET={info.get('RESET', '?')}")
        if uptime is not None:
            self.last_uptime = uptime
        now = datetime.now().astimezone()
        utc = now.astimezone(timezone.utc)
        row = [utc.isoformat(timespec="seconds"), now.isoformat(timespec="seconds"), f"{now.timestamp():.1f}"]
        for i, n in enumerate(NAMES):
            row.append(fmt(meas[i], 7 if n == "REF_q" else 4))
        for i in range(6):
            row.append(fmt(raw[i] if i < len(raw) else None, 3))
        row += [s.strip() for s in stat]
        row += [info.get("TMCU", "").rstrip("C"), fmt(uptime, 1), info.get("RESET", ""),
                info.get("GIT", "")]
        self.csv_for(now).write(",".join(row) + "\n")
        self.rows += 1

    def run(self):
        signal.signal(signal.SIGTERM, lambda *_: setattr(self, "stop", True))
        self.event(f"START interval={self.a.interval}s dir={self.dir}")
        t_end = time.monotonic() + self.a.hours * 3600 if self.a.hours else None
        next_t = time.monotonic()
        lost_logged = False
        while not self.stop and (t_end is None or time.monotonic() < t_end):
            if self.port is None:
                if not self.open():
                    if not lost_logged:
                        self.event("PORT_WAIT device not found, retry every 5 s")
                        lost_logged = True
                    time.sleep(5)
                    continue
                lost_logged = False
                self.query("*CLS", total_s=0.5)
            try:
                self.sample()
            except (serial.SerialException, OSError) as e:
                self.event(f"PORT_LOST {e}")
                self.errors += 1
                self.close()
                continue
            except (TimeoutError, ValueError) as e:
                self.event(f"SAMPLE_ERROR {e}")
                self.errors += 1
            next_t += self.a.interval
            delay = next_t - time.monotonic()
            if delay < 0:
                next_t = time.monotonic()
            else:
                time.sleep(delay)
        self.event(f"STOP rows={self.rows} errors={self.errors}")
        self.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dir", default="~/roomlog")
    ap.add_argument("--port", default=None)
    ap.add_argument("--interval", type=float, default=10.0)
    ap.add_argument("--hours", type=float, default=0.0, help="0 — до остановки")
    try:
        Logger(ap.parse_args()).run()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
