# HSL-TMP: signals and constraints (valid for rev 0.7 and 0.8)

> **Changes from rev 0.6 (decision of 2026-11-30):**
> - **The remote OLED was removed:** J9, R36, C16, C17, R37, R38 and nets OLED_VCC, OLED_SCL_PB8, OLED_SDA_PB9 are deleted from the schematic.
> - **PB8, PB9 (P1-6, P1-5) are not connected**; the schematic shows no-connect flags.
> - The rest of the schematic is unchanged.

Based on rev 0.6 (itself derived from rev 0.5 and a preliminary rev 0.6 on the F411). Open `thermometer.kicad_pro`.

## WeAct MiniSTM32H7xx
Two 2×22 headers, 2.54 mm pitch. In symbol U2, pins P1-1…P1-44 / P2-1…P2-44 match the headers of the vendor schematic V1.1 and were checked against the silkscreen of the purchased module. No footprint is assigned: check the actual row spacing, header direction and orientation. On the module as delivered the pins point to the MCU/display side, so choose the orientation or re-solder the headers before assembly.

## Signals
- NTC1..5: PA0, PA1, PA2, PA3, PA4; REF: PA5. ADC1 channels 16, 17, 14, 15, 18, 19. The camera is not connected (PA4 and PB8/PB9 also go to DCMI).
- Keep R9 on the WeAct module: VREF+ (P2-16) is tied to VDDA. The dividers are fed from VREF+, not from a separate +3V3 rail. AGND goes to P2-15, GND to the other ground pins; AGND and GND are joined inside the module. Check the voltage, load and noise of VREF+ with the dividers, external C11 and the ADC running; revise the source or add a buffer if needed. R1–R7: 100 kΩ 0.1 %, TCR ≤ 25 ppm/°C. Other values unchanged.
- DS18B20 on PB10, spare bus PB11. DHT22 on PD5 (FT_h, 5 V, open-drain); do not use PB6, it is taken by QSPI. MEAS LED on PD1.
- Use the module's own USB-C; do not connect external D+/D−. USART1 on PA9/PA10, connector J8; 3.3 V adapter only, TX/RX crossed, GND, do not supply power through it. Check or disable VBUS sensing if PA9 is used as TX; do not apply external 5 V together with USB. Check SB6 and the real power budget.
- **The instrument has no display (rev 0.7).** The module's built-in ST7735 TFT is not used for measurements and may be used for debugging; camera and SD are not connected.

## Checks before assembly
Rev 0.7: after removing the OLED, S-expression bracket balance and the absence of references to deleted parts were checked. Rev 0.6: S-expression structure, unique references, 88 pins and label pairs of signal nets were checked. ERC and visual inspection in Eeschema have not been run, and there is no routing. Do not use as a finished PCB. Check DFU, measure supply and VREF noise, verify pinout and dimensions, then run ERC.

Sources:
- https://github.com/WeActStudio/MiniSTM32H7xx
- https://www.thebackshed.com/forum/uploads/disco4now/2024-02-08_082345_STM32H7xx%20SchDoc%20V11-WeAct100.pdf
- https://www.st.com/resource/en/datasheet/stm32h750xb.pdf
