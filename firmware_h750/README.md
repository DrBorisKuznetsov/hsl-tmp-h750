# HSL-TMP H750 firmware 0.11

Module: WeAct MiniSTM32H7xx (STM32H750VBT6), schematic rev 0.6–0.8 (`hardware/kicad_rev0.8_H750`).

The firmware measures five NTC dividers and a reference divider with ADC1, reads DS18B20 sensors on 1-Wire and a DHT22, and talks to the host over USB CDC and USART1. The host protocol (SCPI) is described in [../docs/PROTOCOL.md](../docs/PROTOCOL.md).

## Version history

- **0.1–0.2** (2026-11-30): USB CDC and USART1 links, clock setup, fault capture (`FAULT?`).
- **0.3** (2026-12-01): ADC channels (`ADC?`, `REF?`), VDDA from VREFINT, `DFU` command (jump to the ST bootloader without buttons).
- **0.4** (2026-12-01): 1-Wire driver and DS18B20 (`OW?`, `TEMP?`).
- **0.5** (2026-12-02): DHT22 on PD5 (`DHT?`).
- **0.6** (2026-12-03): git version in `*IDN?`; computations moved to `sensor_math.c`; host unit tests, on-board pytest tests, DFU flashing script and release gate.
- **0.7** (2026-12-03): non-blocking main loop with step-by-step jobs; USART1 on circular DMA; lossless USB CDC reception; no unsolicited output; IWDG 1 s; `COMM?` counters.
- **0.8** (2026-12-03): measurement engine (`adc_engine.c`). ADC1 is triggered by TIM6 from the crystal, samples go through DMA; each channel window is exactly NPLC mains periods (1, 2, 5, 10; 128 triggers per period), so mains interference averages out. Continuous scan of T1…T5, REF and VREFINT with a cache of the last cycle. Ratio = (code + 0.5) / 65536; NTC by the BETA model; channel states OK/OPEN/SHORT/DRIFT. Offset and linearity recalibration every 10 min or on a 2 °C die temperature change. Per-period means with Hampel outlier rejection.
- **0.9** (2026-12-03): non-blocking DS18B20 scheduler (`ds_sched.c`) with CRC retry and rejection of power-on and all-zero readings; DHT22 decoded from EXTI edge timestamps without disabling interrupts; sensor error counters (`SENSDIAG?`).
- **0.9.1** (2026-12-03): Hampel threshold max(5·1.4826·MAD, 3 LSB) for 5 or more periods. Experiment with conversion rate (`SPP n`) showed that the residual REF offset depends on the conversion rate (sampling capacitor recharge through the divider resistance), not on resistor tolerance.
- **0.10** (stage 4): SCPI command set (`scpi.c` parser, `scpi_dev.c` execution), error queue, deferred `:MEAS?`.
- **0.11** (stages 5–6): calibration and settings stored in the external QSPI flash (two copies A/B with CRC-32, `:CAL:STOR`, `:CAL:DEF`); front LED logic with priorities (`led_logic.c`, `:SYST:LED`); optional correction of the ADC input-current offset (`:SENS:CORR`, off by default; `tools/adc_offset.py` applies the same model to logged data).

## Build

GCC (Arm GNU Toolchain, `arm-none-eabi-gcc`), CMake ≥ 3.25, Ninja. The compiler path is taken from the `ARM_TOOLCHAIN_DIR` environment variable or from PATH; STM32CubeProgrammer from `HSL_CUBEPROG_BIN`.

From the `firmware_h750` directory:

```powershell
cmake --preset release
cmake --build --preset release
```

Output: `build/release/hsl_tmp_h750.elf`, `.hex`, `.bin`, `.map`. The `debug` preset (`-Og`) builds into `build/debug`.

Host unit tests (MSVC preset; `tools/run_gate.sh` builds the same tests with gcc on Linux):

```powershell
cmake --preset host; cmake --build --preset host; ctest --preset host
```

The Keil files (`STM32H750VBTx_FLASH.sct`, `startup_stm32h750xx_keil.s`, `tools/build_keil.py`) and `Makefile.txt` are left from versions 0.1–0.5 and are not maintained.

## Flashing

Usual way, over USB without ST-Link or buttons:

```powershell
powershell -ExecutionPolicy Bypass -File tools\flash_dfu.ps1
```

It switches the instrument to DFU, writes the release build and checks `*IDN?`. On Linux use `tools/flash_dfu.sh` (needs dfu-util; `tools/hermes_root_setup.sh` installs it and the udev rule).

Manually with ST-Link over SWD (PA13 SWDIO, PA14 SWCLK, GND):

```powershell
$cli = "$env:HSL_CUBEPROG_BIN\STM32_Programmer_CLI.exe"
& $cli -c port=SWD freq=4000 -d .\build\release\hsl_tmp_h750.hex -v -rst
```

If SWD does not connect, add `mode=UR` (needs the NRST wire) or lower to `freq=1000`.

Through the built-in USB DFU bootloader: `python tools\hsl.py DFU`, or hold BOOT0, press and release reset, release BOOT0. "STM32 BOOTLOADER" appears in Device Manager. Then:

```powershell
& $cli -c port=USB1 -d .\build\release\hsl_tmp_h750.hex -v -g 0x08000000
```

## Release gate

From `firmware_h750`, with the instrument connected over USB:

```powershell
powershell -ExecutionPolicy Bypass -File tools\run_gate.ps1
```

G1: release and debug builds (any warning fails), G2: `ctest --preset host`, G3: release flashing over DFU with a read-back of the previous flash into `build\prev\`, G4: `pytest -m regression`, G5: stage tests (the IWDG test flashes the debug build, runs `DBG:HANG` and restores the release build). Deferred tests (USART1) are marked DEFERRED and do not fail the gate. Exit code 0 means all gates passed.

Long-term link test: `python tools\soak.py --hours 12 --log test/reports/0.11/soak_12h.log`. Multi-day logging: `tools/roomlog.py` (can run as a systemd user service, `tools/roomlog.service`), summary with `tools/roomlog_summary.py`.

## Hardware notes

- **USB CDC** on the module's USB-C (OTG FS, PA11/PA12), VID:PID `0483:5740`. Windows 10/11 uses the built-in usbser.sys driver. VBUS sensing is off because PA9 is used by USART1.
- **USART1**: PA9 TX, PA10 RX, 115200 8N1, connector J8. 3.3 V adapter only, TX/RX crossed, common GND, do not power the board from the adapter.
- **Clocks** (as in the WeAct examples): HSE 25 MHz → PLL1, SYSCLK 240 MHz, HCLK 120 MHz, USB 48 MHz from PLL1Q, VOS2. If the crystal does not start: HSI 64 MHz, USB from HSI48 trimmed by CRS on SOF.
- **ADC**: ADC1 16 bit, triggered by TIM6, DMA, sampling time 810.5 cycles, offset and linearity calibration at start. Kernel clock HSI 64 MHz / 4. Channels: T1 PA0 INP16, T2 PA1 INP17, T3 PA2 INP14, T4 PA3 INP15, T5 PA4 INP18, REF PA5 INP19. The dividers are fed from the module VREF+, so the ratio does not depend on the supply voltage. VDDA is estimated from VREFINT on ADC3.
- **REF**: R6 = R7 = 100 kΩ 0.1 %, expected ratio 0.5 ± 0.001.
- **LEDs**: PE3 (module LED) mirrors the front LED; fast 5 Hz blinking means the crystal did not start. The front LED D2 is a host-activity indicator: a short 50 ms flash on every command received over USB or USART1, dark when the host is silent; brightness is set by a 1 kHz software PWM (`LED_MEAS_DUTY_PCT` in `Core/Inc/main.h`, 20 % by default). Fault, no-link and locate patterns are kept.

## Service commands

Besides SCPI, the firmware keeps the service commands used during bring-up: `PING`, `INFO?`, `COMM?`, `USB?`, `FAULT?`, `ADC?`, `REF?`, `NTC?`, `OW?`, `TEMP?`, `DHT?`, `SENSDIAG?`, `ADCDIAG?`, `DFU`, `HELP` and others listed in the header of `Core/Src/main.c`. Their formats may change between versions.

How to read `USB?` if no COM port appears:
- `RESETS=0`: the host does not see a connection (D+ pull-up, cable, connector, USB supply).
- `RESETS>0`, `SETUPS=0`: bus reset but no traffic (USB clock, data lines).
- `SETUPS>0`, state not `CONFIGURED`: enumeration did not finish (descriptors, host driver).

## Layout

- `Core/`: application code (main loop, measurement engine, sensors, SCPI, calibration storage, indication, watchdog).
- `USB_DEVICE/`: USB OTG FS low level, descriptors, CDC interface.
- `Drivers/`, `Middlewares/`: STM32H7 HAL, CMSIS and USB Device Library from ST, only the needed files, with their licenses.
- `tests/host/`: host unit tests (pure code without HAL); `tests/board/`: on-board pytest tests.
- `tools/`: host scripts (`hsl.py` to send commands, flashing, release gate, soak and room logging, analysis).

Module setup sources: WeAct examples `SDK/HAL/STM32H750/01-GPIO` (PE3 LED) and `04-SD_Test` (clocks, USB OTG FS), https://github.com/WeActStudio/MiniSTM32H7xx
