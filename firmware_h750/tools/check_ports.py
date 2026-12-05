"""Проверка каналов связи HSL-TMP H750: USB CDC и USART1 (нужен pyserial).

python tools/check_ports.py                 # USB CDC, порт ищется по VID:PID 0483:5740
python tools/check_ports.py --usb COM12     # USB CDC, порт задан явно
python tools/check_ports.py --uart COM7     # дополнительно USART1 через адаптер 3,3 В
python tools/check_ports.py --no-usb --uart COM7   # только USART1
"""
import argparse
import time

import serial
from serial.tools import list_ports


def exchange(port, command, expected):
    port.write(command + b"\r\n")
    deadline = time.monotonic() + 4.0
    received = []
    while time.monotonic() < deadline:
        line = port.readline().decode("ascii", errors="replace").strip()
        if not line:
            continue
        received.append(line)
        if line.startswith(expected):
            print(f"  {command.decode('ascii')!r} -> {line}")
            return line
    raise RuntimeError(f"нет ответа {expected!r} на {command!r}; получено: {received}")


def run_commands(port):
    exchange(port, b"PING", "PONG")
    exchange(port, b"  ping\t", "PONG")
    exchange(port, b"*IDN?", "HighSNR Lab,HSL-TMP")
    exchange(port, b"INFO?", "CPUID=")
    exchange(port, b"USB?", "STATE=")
    exchange(port, b"FAULT?", "FAULT")
    exchange(port, b"ADC?", "VREFINT")
    exchange(port, b"REF?", "REF code=")
    exchange(port, b"OW?", "OW LINE=")
    exchange(port, b"TEMP?", ("DS", "TEMP"))
    exchange(port, b"DHT?", "DHT22 ")
    exchange(port, b"HELP", "*IDN?")
    exchange(port, b"UNKNOWN", "ERR unknown command")
    exchange(port, b"X" * 80, "ERR line too long")
    exchange(port, b"PING", "PONG")


def check_usb(name):
    if not name:
        ports = [p for p in list_ports.comports() if (p.vid, p.pid) == (0x0483, 0x5740)]
        if len(ports) != 1:
            raise RuntimeError(f"ожидался один USB CDC 0483:5740, найдено {len(ports)}")
        name = ports[0].device
    print(f"USB CDC: {name}")
    with serial.Serial(name, 115200, timeout=0.1, write_timeout=2) as port:
        time.sleep(0.3)
        greeting = port.read(port.in_waiting).decode("ascii", errors="replace").strip()
        if greeting:
            print(f"  приветствие: {greeting}")
        run_commands(port)
    # повторное открытие: канал должен пережить закрытие терминала
    with serial.Serial(name, 9600, timeout=0.1, write_timeout=2) as port:
        time.sleep(0.3)
        port.reset_input_buffer()
        exchange(port, b"PING", "PONG")
    print("USB CDC: OK")


def check_uart(name):
    print(f"USART1: {name}, 115200 8N1")
    with serial.Serial(name, 115200, timeout=0.1, write_timeout=2) as port:
        time.sleep(0.1)
        port.reset_input_buffer()
        run_commands(port)
    print("USART1: OK")


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--usb", help="COM-порт USB CDC; по умолчанию поиск по 0483:5740")
    ap.add_argument("--no-usb", action="store_true", help="не проверять USB CDC")
    ap.add_argument("--uart", help="COM-порт адаптера, подключённого к USART1 (PA9/PA10)")
    args = ap.parse_args()

    if not args.no_usb:
        check_usb(args.usb)
    if args.uart:
        check_uart(args.uart)
    print("Проверка завершена")


if __name__ == "__main__":
    main()
