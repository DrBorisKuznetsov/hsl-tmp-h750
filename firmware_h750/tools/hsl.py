"""Send commands to the HSL-TMP instrument and print the reply (needs pyserial).

python tools/hsl.py PING                  # USB CDC, port found by VID:PID 0483:5740
python tools/hsl.py *IDN? ADC? TEMP?      # several commands in a row
python tools/hsl.py --port COM7 PING      # explicit port (USB CDC or USART1)
python tools/hsl.py DFU                   # jump to the system bootloader for USB flashing
python tools/hsl.py                       # interactive mode, an empty line exits
"""
import argparse
import sys
import time

import serial
from serial.tools import list_ports

VID_PID = (0x0483, 0x5740)


def find_port():
    ports = [p for p in list_ports.comports() if (p.vid, p.pid) == VID_PID]
    if not ports:
        sys.exit("instrument not found: no COM port 0483:5740")
    if len(ports) > 1:
        sys.exit("several 0483:5740 ports found: " + ", ".join(p.device for p in ports)
                 + "; use --port")
    return ports[0].device


def read_reply(port, quiet_s, total_s):
    """Reads lines while the port is silent for less than quiet_s, but no longer than total_s."""
    lines = []
    start = last = time.monotonic()
    while time.monotonic() - start < total_s:
        line = port.readline()
        if line:
            lines.append(line.decode("ascii", errors="replace").rstrip())
            last = time.monotonic()
        elif lines and time.monotonic() - last > quiet_s:
            break
    return lines


def send(port, cmd, quiet_s, total_s):
    port.reset_input_buffer()
    port.write(cmd.encode("ascii") + b"\r\n")
    for line in read_reply(port, quiet_s, total_s):
        print(line)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="COM port; by default the USB CDC 0483:5740 is searched for")
    ap.add_argument("--baud", type=int, default=115200, help="baud rate for USART1 (irrelevant for USB CDC)")
    ap.add_argument("--quiet", type=float, default=0.3, help="silence after which the reply is complete, s")
    ap.add_argument("--timeout", type=float, default=5.0, help="maximum time to wait for a reply, s")
    ap.add_argument("commands", nargs="*")
    args = ap.parse_args()

    name = args.port or find_port()
    with serial.Serial(name, args.baud, timeout=0.05, write_timeout=2) as port:
        time.sleep(0.2)
        port.reset_input_buffer()          # discard any greeting on port open
        if args.commands:
            for cmd in args.commands:
                send(port, cmd, args.quiet, args.timeout)
            return
        print(f"{name}: type a command and Enter, an empty line exits")
        while True:
            cmd = input("> ").strip()
            if not cmd:
                break
            send(port, cmd, args.quiet, args.timeout)


if __name__ == "__main__":
    main()
