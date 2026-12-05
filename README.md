# HSL-TMP-H750 — multichannel lab thermometer

A small instrument for multi-day logging of air and surface temperature around a test bench. Built on a WeAct MiniSTM32H7xx module (STM32H750VBT6), powered and controlled over USB.

**Channels**

- 5 × NTC 100 kΩ on the 16-bit ADC, ratiometric to VREF+, averaged over whole mains periods (NPLC 1–10)
- 1 reference divider (2 × 100 kΩ 0.1 %) to watch ADC drift
- up to 8 × DS18B20 on 1-Wire
- DHT22 for humidity and air temperature

**Interface:** USB CDC (virtual COM port) and USART1, SCPI-style commands. See [docs/PROTOCOL.md](docs/PROTOCOL.md).

**Accuracy:** NTC channels ±0.27…0.31 °C uncalibrated, ±0.05 °C after a 2-point calibration (k = 2). See [docs/METROLOGY.md](docs/METROLOGY.md).

```
> :MEAS? (@101:105)
< 23.4512,23.4498,23.5120,23.4875,23.4630
```

## Repository

| Path | Contents |
|---|---|
| `firmware_h750/` | firmware 0.11 (C, HAL, CMake + arm-none-eabi-gcc; Keil project optional), host unit tests, on-board pytest tests, Python tools (`hsl.py`, logging, Allan deviation) |
| `hardware/kicad_rev0.8_H750/` | KiCad schematic and placement map, board revision 0.8 (perfboard, hand-wired), pinout, signal notes |
| `docs/PROTOCOL.md` | communication protocol |
| `docs/METROLOGY.md` | metrology reference: uncertainty budget of each channel |



## Build and flash

```powershell
cd firmware_h750
cmake --preset release
cmake --build --preset release
powershell -ExecutionPolicy Bypass -File tools\flash_dfu.ps1   # USB DFU, no buttons or ST-Link needed
```

Details, toolchain and the release gate are in [firmware_h750/README.md](firmware_h750/README.md).

## Status

Working prototype, in use for room and bench logging. The ADC input-current correction (`:SENS:CORR`) is experimental and off by default.

## License

MIT, see [LICENSE](LICENSE): firmware, tools, KiCad design and documentation. ST HAL, CMSIS and USB Device library under `firmware_h750/Drivers` and `firmware_h750/Middlewares` are © STMicroelectronics and keep their own licenses.
