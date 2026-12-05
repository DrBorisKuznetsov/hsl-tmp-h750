"""Long-term link test of the HSL-TMP H750 over USB CDC (needs pyserial).

Every --interval s: PING -> PONG. Every 10 s: INFO? (main loop running, no reset,
uptime growing). Every 60 s: TEMP?, DHT?, REF?, COMM?. Every --reopen-every min:
the port is closed for --reopen-gap s, after reopening the first line must be the reply
to the first command. Totals every hour and at the end (and on Ctrl+C); exit code 0 if there were
no errors.

While the run is going the PC does not sleep: SYSTEM_REQUIRED request via SetThreadExecutionState
(global power settings are not changed, the request is released on exit). If the port disappears,
the event is logged with a timestamp and reconnection is tried every 5 s until the end of the run;
each port loss counts as an error (PORT_LOST in the totals).

With --csv (firmware 0.8 and newer) an NTC? row is written every --data-interval s: codes and
ratios of REF and T5, T5 temperature, per-period SD, die temperature from INFO?,
for the Allan deviation (tools/allan.py).

python tools/soak.py --hours 12 --log test/reports/0.7/soak_12h.log
python tools/soak.py --hours 0.05 --reopen-every 1 --reopen-gap 5     # quick check
python tools/soak.py --hours 9 --log test/reports/night/soak.log --csv test/reports/night/adc.csv
"""
import argparse
import ctypes
import os
import re
import sys
import time
from datetime import datetime

import serial
from serial.tools import list_ports

VID_PID = (0x0483, 0x5740)
ES_CONTINUOUS = 0x80000000
ES_SYSTEM_REQUIRED = 0x00000001


def keep_awake(on):
    """Prevent (on) or allow again PC sleep while the process runs. 1 = success."""
    if sys.platform != "win32":
        return 0
    flags = ES_CONTINUOUS | (ES_SYSTEM_REQUIRED if on else 0)
    return 1 if ctypes.windll.kernel32.SetThreadExecutionState(flags) else 0


def find_port():
    ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == VID_PID]
    return ports[0] if len(ports) == 1 else None


class Soak:
    def __init__(self, args):
        self.args = args
        for f in (args.log, args.csv):
            if f and os.path.dirname(f):
                os.makedirs(os.path.dirname(f), exist_ok=True)
        self.log_f = open(args.log, "a", encoding="utf-8", buffering=1) if args.log else None
        self.port = None
        self.name = args.port
        self.n = {"cmd": 0, "ok": 0, "err": 0, "reopen": 0, "reconnect": 0, "port_lost": 0}
        self.hour_n = dict(self.n)
        self.last_info = None
        self.t_end = None
        self.tmcu = ""
        self.csv_f = None
        if args.csv:
            new = not os.path.exists(args.csv) or os.path.getsize(args.csv) == 0
            self.csv_f = open(args.csv, "a", encoding="utf-8", buffering=1)
            if new:
                self.csv_f.write("time,unix,seq,ref_code,ref_q,ref_subsd,t5_code,t5_q,t5_T,"
                                 "t5_subsd,ref_spikes,t5_spikes,tmcu\n")

    def log(self, msg):
        line = f"{datetime.now():%Y-%m-%d %H:%M:%S} {msg}"
        print(line, flush=True)
        if self.log_f:
            self.log_f.write(line + "\n")

    def open(self):
        name = self.name or find_port()
        if not name:
            raise serial.SerialException("port 0483:5740 not found")
        self.name = name
        self.port = serial.Serial(name, 115200, timeout=0.05, write_timeout=2)
        time.sleep(0.3)
        stray = self.port.read(4096)
        if stray:
            self.error(f"unsolicited output on open: {stray[:120]!r}")

    def close(self):
        if self.port:
            try:
                self.port.close()
            except serial.SerialException:
                pass
            self.port = None

    def error(self, msg):
        self.n["err"] += 1
        self.log(f"ERROR {msg}")

    def query(self, cmd, total_s=3.0, quiet_s=0.25):
        self.n["cmd"] += 1
        if self.port is None:
            raise serial.SerialException("port not open")
        self.port.reset_input_buffer()
        self.port.write(cmd.encode("ascii") + b"\r\n")
        lines, start = [], time.monotonic()
        last = start
        while time.monotonic() - start < total_s:
            raw = self.port.readline()
            if raw:
                lines.append(raw.decode("ascii", "replace").rstrip("\r\n"))
                last = time.monotonic()
            elif lines and time.monotonic() - last > quiet_s:
                break
        return lines

    def check(self, cmd, pred, total_s=3.0):
        try:
            lines = self.query(cmd, total_s)
        except (serial.SerialException, OSError) as e:
            self.error(f"{cmd}: {e}")
            self.reconnect()
            return None
        if lines and pred(lines):
            self.n["ok"] += 1
            return lines
        self.error(f"{cmd}: {lines}")
        return None

    def reconnect(self):
        """Port lost: reconnect every 5 s until the end of the run. 1 = port came back."""
        self.n["reconnect"] += 1
        self.n["port_lost"] += 1
        self.close()
        self.error(f"PORT LOST {self.name}")
        t0 = time.monotonic()
        while self.t_end is None or time.monotonic() < self.t_end:
            time.sleep(5)
            try:
                self.open()
            except (serial.SerialException, OSError):
                continue
            self.log(f"reconnected after {time.monotonic() - t0:.0f} s")
            self.last_info = None
            return 1
        self.log(f"ERROR port did not come back before the end of the run ({time.monotonic() - t0:.0f} s)")
        return 0

    def check_info(self):
        lines = self.check("INFO?", lambda l: len(l) >= 4 and l[3].startswith("RESET="))
        if not lines:
            return
        kv = dict(re.findall(r"(\w+)=(\S+)", lines[3]))
        cur = (int(kv["UPTIME"].rstrip("ms")), int(kv["LOOPS"]))
        if self.last_info:
            if cur[0] < self.last_info[0]:
                self.error(f"instrument restarted: {lines[3]}")
            # LOOPS is a uint32 counter: at ~280k passes/s it wraps every ~4.3 h
            elif (cur[1] - self.last_info[1]) % (1 << 32) == 0:
                self.error(f"main loop stalled: {lines[3]}")
        self.tmcu = kv.get("TMCU", "").rstrip("C")
        if int(kv["LOOPMAX"].rstrip("us")) > 25000:
            self.error(f"long loop pass: {lines[3]}")
        self.last_info = cur

    def reopen_cycle(self):
        self.n["reopen"] += 1
        try:
            if self.port:
                self.port.write(b"ADC?\r\n")
        except (serial.SerialException, OSError):
            pass
        time.sleep(0.05)
        self.close()
        time.sleep(self.args.reopen_gap)
        try:
            self.open()
        except (serial.SerialException, OSError) as e:
            self.error(f"open after pause: {e}")
            self.reconnect()
            return
        self.check("PING", lambda l: l == ["PONG"])

    def log_data(self):
        lines = self.check("NTC?", lambda l: len(l) == 7 and l[0].startswith("NTC SEQ="), 8.0)
        if not lines:
            return
        hdr = dict(re.findall(r"(\w+)=(\S+)", lines[0]))
        ch = {l.split()[0]: dict(re.findall(r"(\w+)=(\S+)", l)) for l in lines[1:]}
        ref, t5 = ch.get("REF", {}), ch.get("T5", {})
        row = [f"{datetime.now():%Y-%m-%d %H:%M:%S}", f"{time.time():.1f}", hdr.get("SEQ", ""),
               ref.get("code", ""), ref.get("q", ""), ref.get("subsd", ""),
               t5.get("code", ""), t5.get("q", ""), t5.get("T", "").rstrip("C"), t5.get("subsd", ""),
               ref.get("spikes", ""), t5.get("spikes", ""), self.tmcu]
        self.csv_f.write(",".join(row) + "\n")

    def summary(self, title, n):
        self.log(f"{title}: commands={n['cmd']} ok={n['ok']} errors={n['err']} "
                 f"reopens={n['reopen']} reconnects={n['reconnect']} PORT_LOST={n['port_lost']}")

    def run(self):
        a = self.args
        self.log(f"soak start: port={self.name or 'auto'} hours={a.hours} interval={a.interval}s "
                 f"reopen every {a.reopen_every} min, gap {a.reopen_gap} s")
        self.t_end = time.monotonic() + a.hours * 3600
        if sys.platform == "win32":
            self.log("keep-awake: SYSTEM_REQUIRED " + ("on" if keep_awake(True) else "NOT SET"))
        else:
            self.log("keep-awake: not needed on " + sys.platform + " (server, no sleep)")
        try:
            try:
                self.open()
                self.log(f"IDN {self.query('*IDN?')}")
            except (serial.SerialException, OSError) as e:
                self.error(f"port open: {e}")
                self.reconnect()
            self.loop()
        except KeyboardInterrupt:
            self.log("interrupted (Ctrl+C)")
        finally:
            self.summary("TOTAL", self.n)
            self.log("SOAK PASS" if self.n["err"] == 0 else "SOAK FAIL")
            self.close()
            keep_awake(False)
        return 0 if self.n["err"] == 0 else 1

    def loop(self):
        a = self.args
        t_end = self.t_end
        t_info = t_meas = t_hour = t_data = time.monotonic()
        t_reopen = time.monotonic() + a.reopen_every * 60
        hour = 0
        while time.monotonic() < t_end:
            t0 = time.monotonic()
            self.check("PING", lambda l: l == ["PONG"])
            now = time.monotonic()
            if now - t_info >= 10:
                t_info = now
                self.check_info()
            if self.csv_f and now - t_data >= a.data_interval:
                t_data = now
                self.log_data()
            if now - t_meas >= 60:
                t_meas = now
                self.check("TEMP?", lambda l: all(x.startswith("DS") and " T=" in x for x in l), 5.0)
                self.check("DHT?", lambda l: len(l) == 1 and l[0].startswith("DHT22 RH="))
                self.check("REF?", lambda l: len(l) == 1 and l[0].startswith("REF code="))
                c = self.check("COMM?", lambda l: len(l) == 2)
                if c:
                    self.log(c[0])
            if now >= t_reopen:
                t_reopen = now + a.reopen_every * 60
                self.reopen_cycle()
                self.last_info = None
            if now - t_hour >= 3600:
                t_hour = now
                hour += 1
                delta = {k: self.n[k] - self.hour_n[k] for k in self.n}
                self.summary(f"hour {hour}", delta)
                self.hour_n = dict(self.n)
            dt = a.interval - (time.monotonic() - t0)
            if dt > 0:
                time.sleep(dt)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--hours", type=float, default=12.0)
    ap.add_argument("--interval", type=float, default=0.5)
    ap.add_argument("--reopen-every", type=float, default=30.0, help="min")
    ap.add_argument("--reopen-gap", type=float, default=60.0, help="s")
    ap.add_argument("--log")
    ap.add_argument("--csv", help="write NTC? rows for tools/allan.py (firmware 0.8+)")
    ap.add_argument("--data-interval", type=float, default=10.0, help="s")
    ap.add_argument("--dry-run", action="store_true",
                    help="no board: check arguments, port search, log writing and exit")
    args = ap.parse_args()
    if args.dry_run:
        sys.exit(dry_run(args))
    sys.exit(Soak(args).run())


def dry_run(args):
    """Environment check (Windows and Linux) without talking to the instrument. 0 = all ready except the board."""
    ok = True
    print(f"platform={sys.platform} python={sys.version.split()[0]} pyserial={serial.__version__}")
    ports = [f"{p.device} {p.vid:04x}:{p.pid:04x}" if p.vid else p.device for p in list_ports.comports()]
    print("ports:", ", ".join(ports) or "none")
    port = args.port or find_port()
    print("board port:", port or "not found (0483:5740)")
    for f in (args.log, args.csv):
        if f:
            try:
                d = os.path.dirname(f)
                if d:
                    os.makedirs(d, exist_ok=True)
                with open(f, "a", encoding="utf-8"):
                    pass
                print("writable:", f)
            except OSError as e:
                ok = False
                print("NOT writable:", f, e)
    print(f"plan: {args.hours} h, PING every {args.interval} s, reopen every {args.reopen_every} min "
          f"(gap {args.reopen_gap} s), data every {args.data_interval} s")
    return 0 if ok else 1


if __name__ == "__main__":
    main()
