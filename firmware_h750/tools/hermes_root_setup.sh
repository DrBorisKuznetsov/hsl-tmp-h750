#!/usr/bin/env bash
# Однократная настройка сервера для стенда HSL-TMP H750 (запускать: sudo bash hermes_root_setup.sh).
# Делает только это:
#   1) apt: dfu-util (запись через USB DFU), bc;
#   2) правило udev: доступ без root к прибору (USB CDC 0483:5740) и к загрузчику ST (DFU 0483:df11)
#      для группы plugdev, режим 0660; ModemManager не трогает эти устройства.
# Другие пакеты, службы и пользователи не изменяются.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
  echo "run with sudo"; exit 1
fi

apt-get update
apt-get install -y dfu-util bc

RULES=/etc/udev/rules.d/70-hsl-tmp-h750.rules
cat >"$RULES" <<'EOF'
# HSL-TMP H750: прибор (USB CDC) и встроенный загрузчик ST (USB DFU)
SUBSYSTEM=="usb", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="df11", MODE="0660", GROUP="plugdev"
SUBSYSTEM=="tty", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="5740", MODE="0660", GROUP="plugdev", ENV{ID_MM_DEVICE_IGNORE}="1"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="5740", ENV{ID_MM_DEVICE_IGNORE}="1"
EOF
chmod 0644 "$RULES"
udevadm control --reload-rules
udevadm trigger --subsystem-match=usb --subsystem-match=tty

echo "done: $(dfu-util --version | head -1); rules in $RULES"
echo "user must be in group plugdev (and dialout): $(id -nG "${SUDO_USER:-$USER}")"
