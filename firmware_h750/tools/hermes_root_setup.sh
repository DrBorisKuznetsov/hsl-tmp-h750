#!/usr/bin/env bash
# One-time setup of a Linux host for the HSL-TMP H750 bench (run: sudo bash hermes_root_setup.sh).
# It only does this:
#   1) apt: dfu-util (USB DFU flashing), bc;
#   2) udev rule: non-root access to the instrument (USB CDC 0483:5740) and the ST bootloader (DFU 0483:df11)
#      for the plugdev group, mode 0660; ModemManager leaves these devices alone.
# No other packages, services or users are changed.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
  echo "run with sudo"; exit 1
fi

apt-get update
apt-get install -y dfu-util bc

RULES=/etc/udev/rules.d/70-hsl-tmp-h750.rules
cat >"$RULES" <<'EOF'
# HSL-TMP H750: instrument (USB CDC) and ST system bootloader (USB DFU)
SUBSYSTEM=="usb", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="df11", MODE="0660", GROUP="plugdev"
SUBSYSTEM=="tty", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="5740", MODE="0660", GROUP="plugdev", ENV{ID_MM_DEVICE_IGNORE}="1"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="5740", ENV{ID_MM_DEVICE_IGNORE}="1"
EOF
chmod 0644 "$RULES"
udevadm control --reload-rules
udevadm trigger --subsystem-match=usb --subsystem-match=tty

echo "done: $(dfu-util --version | head -1); rules in $RULES"
echo "user must be in group plugdev (and dialout): $(id -nG "${SUDO_USER:-$USER}")"
