#!/usr/bin/env bash
# Flash the firmware over USB DFU (Linux, dfu-util). Counterpart of tools/flash_dfu.ps1.
#   tools/flash_dfu.sh [-p /dev/ttyACM0] [-b build/release/hsl_tmp_h750.bin]
# The instrument is switched to the bootloader by the DFU command over USB CDC; if no port is found, the
# board is expected to be in DFU mode already (BOOT0). Writes at 0x08000000, then :leave starts the firmware.
# Needs: dfu-util, a udev rule for 0483:df11 and 0483:5740 (tools/hermes_root_setup.sh).
set -euo pipefail

PORT=""
BIN="build/release/hsl_tmp_h750.bin"
while getopts "p:b:" o; do
  case "$o" in
    p) PORT="$OPTARG" ;;
    b) BIN="$OPTARG" ;;
    *) echo "usage: $0 [-p port] [-b file.bin]"; exit 2 ;;
  esac
done

HERE="$(cd "$(dirname "$0")" && pwd)"
FW_ROOT="$(dirname "$HERE")"
PY="${HSL_PY:-$HOME/hsl/bin/python}"
[ -x "$PY" ] || PY=python3

[ -f "$BIN" ] || { echo "no image: $BIN"; exit 2; }
command -v dfu-util >/dev/null || { echo "dfu-util not installed (tools/hermes_root_setup.sh)"; exit 2; }

find_port() {
  "$PY" - <<'EOF'
from serial.tools import list_ports
p = [x.device for x in list_ports.comports() if (x.vid, x.pid) == (0x0483, 0x5740)]
print(p[0] if len(p) == 1 else "")
EOF
}

[ -n "$PORT" ] || PORT="$(find_port)"
if [ -n "$PORT" ]; then
  echo "port $PORT: sending DFU"
  "$PY" - "$PORT" <<'EOF'
import sys, time, serial
s = serial.Serial(sys.argv[1], 115200, timeout=0.2, write_timeout=2)
s.write(b"DFU\r\n")
time.sleep(0.5)
try:
    print(s.read(200).decode(errors="replace").strip())
except serial.SerialException:
    print("(port gone: device left for DFU)")   # Linux: reading from a vanished port
try:
    s.close()
except serial.SerialException:
    pass
EOF
fi

t0=$(date +%s.%N)
for i in $(seq 1 100); do
  if dfu-util -l 2>/dev/null | grep -q "0483:df11"; then break; fi
  sleep 0.1
done
dfu-util -l 2>/dev/null | grep -q "0483:df11" || { echo "DFU device 0483:df11 not found"; exit 3; }
echo "DFU device present after $(echo "$(date +%s.%N) - $t0" | bc 2>/dev/null || echo '?') s"

# After :leave the ST bootloader starts the firmware at once and does not answer the last get_status:
# dfu-util reports "Error during download get_status" and exits with an error. Success is indicated by
# "File downloaded successfully"; then the port return and *IDN? are checked.
DFU_LOG="$(mktemp)"
set +e
dfu-util -a 0 -d 0483:df11 -s 0x08000000:leave -D "$BIN" 2>&1 | tee "$DFU_LOG"
set -e
grep -q "File downloaded successfully" "$DFU_LOG" || { rm -f "$DFU_LOG"; echo "dfu-util: download failed"; exit 5; }
rm -f "$DFU_LOG"

for i in $(seq 1 100); do
  P="$(find_port)"
  [ -n "$P" ] && break
  sleep 0.1
done
[ -n "$P" ] || { echo "port did not come back"; exit 4; }
sleep 0.5
echo "port back: $P"
"$PY" - "$P" <<'EOF'
import sys, time, serial
s = serial.Serial(sys.argv[1], 115200, timeout=0.2, write_timeout=2)
time.sleep(0.3)
s.reset_input_buffer()
s.write(b"*IDN?\r\n")
time.sleep(0.4)
print("IDN:", s.read(300).decode(errors="replace").strip())
s.close()
EOF
