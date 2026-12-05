"""Отправка команд прибору HSL-TMP и вывод ответа (нужен pyserial).

python tools/hsl.py PING                  # USB CDC, порт ищется по VID:PID 0483:5740
python tools/hsl.py *IDN? ADC? TEMP?      # несколько команд подряд
python tools/hsl.py --port COM7 PING      # порт задан явно (USB CDC или USART1)
python tools/hsl.py DFU                   # переход во встроенный загрузчик для записи по USB
python tools/hsl.py                       # интерактивный режим, выход — пустая строка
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
        sys.exit("прибор не найден: нет COM-порта 0483:5740")
    if len(ports) > 1:
        sys.exit("найдено несколько портов 0483:5740: " + ", ".join(p.device for p in ports)
                 + "; укажите --port")
    return ports[0].device


def read_reply(port, quiet_s, total_s):
    """Читает строки, пока порт молчит меньше quiet_s, но не дольше total_s."""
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
    ap.add_argument("--port", help="COM-порт; по умолчанию ищется USB CDC 0483:5740")
    ap.add_argument("--baud", type=int, default=115200, help="скорость для USART1 (для USB CDC не важна)")
    ap.add_argument("--quiet", type=float, default=0.3, help="пауза, после которой ответ считается полным, с")
    ap.add_argument("--timeout", type=float, default=5.0, help="предельное время ожидания ответа, с")
    ap.add_argument("commands", nargs="*")
    args = ap.parse_args()

    name = args.port or find_port()
    with serial.Serial(name, args.baud, timeout=0.05, write_timeout=2) as port:
        time.sleep(0.2)
        port.reset_input_buffer()          # приветствие при открытии порта не нужно
        if args.commands:
            for cmd in args.commands:
                send(port, cmd, args.quiet, args.timeout)
            return
        print(f"{name}: команда и Enter, пустая строка — выход")
        while True:
            cmd = input("> ").strip()
            if not cmd:
                break
            send(port, cmd, args.quiet, args.timeout)


if __name__ == "__main__":
    main()
