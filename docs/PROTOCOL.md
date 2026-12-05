# HSL-TMP-H750 communication protocol

This document describes the host interface implemented by firmware **0.11** (`firmware_h750`). It is written from the source code (`Core/Src/scpi.c`, `Core/Src/scpi_dev.c`, `Core/Src/main.c`); where the two disagree, the code wins.

## 1. Physical links

The instrument has two links. Both are active at the same time and accept the same commands. A reply always goes back to the link the command came from.

| Link | Details |
|---|---|
| USB CDC (virtual COM port) | USB-C of the WeAct module, Full Speed. VID:PID `0483:5740`, manufacturer `HighSNR Lab`, product `HSL-TMP Thermometer H750`. Baud rate setting is ignored. Output is sent only while the host holds DTR = 1 (port open); when the port closes, pending output is dropped and a half-received line is discarded. |
| USART1 | PA9 TX, PA10 RX, connector J8, **115200 8N1**, 3.3 V logic only. A line that contains a byte with a framing or noise error is discarded. |

The instrument never talks first: no banner on connect, no periodic output. Everything is request and reply.

## 2. Framing

- Encoding: ASCII.
- Command line: up to 127 characters, terminated by CR, LF or CRLF. Empty lines are ignored. A longer line is dropped and counted as an overflow.
- Reply: one line terminated by **CRLF**.
- Case-insensitive.
- A channel processes one line at a time. While a slow query (`:MEASure?`) is pending, the next line on the same link waits in the receive buffer; sending any new line on that link cancels the pending query with error `-410`.

## 3. SCPI syntax

The command set follows IEEE 488.2 / SCPI conventions in a reduced form.

- Mnemonics have a short form (capital letters) and a long form: `:SENSe:NPLC` may be written `:SENS:NPLC` or `:sense:nplc`. Nodes in square brackets are optional: `:INIT` = `:INITiate:IMMediate`.
- Up to **4 commands per line**, separated by `;`. A header without a leading `:` is relative to the path of the previous command: `:SENS:NPLC 10;LINE 50`.
- Replies of several queries in one line are joined by `;`.
- Booleans: `ON`, `OFF`, `1`, `0`.
- Channel list: `(@101,102)`, ranges `(@101:105)`. Inside a range, numbers that are not channels are skipped (`(@101:302)` = all channels). A repeated channel is error `-221`.
- Commands (no `?`) return nothing on success. Errors go to the error queue; read it with `:SYST:ERR?`.
- "No data" in a numeric field is `9.91E+37` (SCPI NaN).

A line is routed to the SCPI parser when it starts with `*`, `:` or one of the roots `MEASure`, `FETCh`, `INITiate`, `TRIGger`, `ROUTe`, `SENSe`, `CALibration`, `DIAGnostic`, `SYSTem`. Other lines go to the service command set (section 8).

## 4. Channels

| Channel | Sensor | Value | Format |
|---|---|---|---|
| 101–105 | NTC 100 kΩ T1…T5 on ADC1 (16-bit), ratiometric to VREF+ | temperature, °C | `%.4f` |
| 106 | REF divider R6/R7 (2 × 100 kΩ 0.1 %) | ratio, nominal 0.5 | `%.7f` |
| 201–208 | DS18B20 on the 1-Wire bus (PB10) | temperature, °C | `%.4f` |
| 301 | DHT22 (PD5) | air temperature, °C | `%.4f` |
| 302 | DHT22 | relative humidity, % | `%.1f` |

Default scan after power-up and `*RST`: `(@101:106,201,301,302)`. A channel outside the scan returns `9.91E+37` and status `OFF`.

DS18B20 channels: without a mapping, sensors take channels 201, 202, … in bus search order. `:SENS:OWIR:MAP` pins a channel to a ROM code.

Channel status (`:FETCh:STATus?`):

| Status | Meaning |
|---|---|
| `OK` | valid value |
| `OFF` | not in scan, no sensor, no data yet |
| `OPEN` | NTC open (ratio > 0.985) |
| `SHORT` | NTC shorted (ratio < 0.015) |
| `DRIFT` | REF ratio deviates from 0.5 by more than 2000 ppm |
| `CRC` | DS18B20 / DHT22 checksum error, DS18B20 power-on value 85 °C or all-zero block |
| `TIMEOUT` | sensor did not answer |

## 5. Measurement model

The ADC engine runs continuously: T1…T5, REF, then VREFINT, each channel averaged over exactly NPLC mains periods (`:SENS:NPLC` 1, 2, 5 or 10; mains 50 or 60 Hz). The last complete cycle is cached.

- `:FETCh?` returns the cached cycle immediately.
- `:MEASure?` waits for a cycle that started after the query, and for a fresh DS18B20 / DHT22 reading if such channels are requested. Limit 8 s; on timeout it returns what it has and queues `-200`. With NPLC 5 at 50 Hz each analog channel takes 100 ms, so a full cycle is well under a second; a DS18B20 conversion takes about 0.75 s.
- `:INITiate` starts one DS18B20/DHT22 acquisition; `:INITiate:CONTinuous ON` repeats it every `:TRIGger:TIMer` seconds (2…3600, default 2). The DHT22 is not polled more often than every 2 s.

## 6. Command reference

### Common

| Command | Reply / action |
|---|---|
| `*IDN?` | `HighSNR Lab,HSL-TMP-H750,<UID 24 hex>,<version>+<git>` |
| `*RST` | scan, continuous mode, timer, LED, NPLC 5, line 50 Hz back to defaults. Calibration is kept. |
| `*CLS` | clear the error queue |
| `:SYSTem:ERRor[:NEXT]?` | `<code>,"<text>"`; `0,"No error"` when empty |
| `:SYSTem:ERRor:COUNt?` | number of queued errors |

### Measurement

| Command | Reply / action |
|---|---|
| `:MEASure? [(@list)]` | fresh values, comma separated, in list order (default: scan) |
| `:FETCh? [(@list)]` | last cycle values; `-410` if no cycle has completed since boot |
| `:FETCh:STATus? [(@list)]` | status words (section 4) |
| `:FETCh:RAW? [(@list)]` | mean ADC code (`%.3f`) for 101–106, NaN for others |
| `:INITiate[:IMMediate]` | one acquisition of digital sensors |
| `:INITiate:CONTinuous ON\|OFF` / `?` | periodic acquisition |
| `:TRIGger:TIMer <s>` / `?` | period 2…3600 s |
| `:ROUTe:SCAN (@list)` / `?` | set / read the scan list |

### Sensing

| Command | Reply / action |
|---|---|
| `:SENSe:NPLC 1\|2\|5\|10` / `?` | averaging window, mains periods |
| `:SENSe:LINE 50\|60` / `?` | mains frequency, Hz |
| `:SENSe:CORRection ON\|OFF` / `?` | correction of the offset caused by the average ADC input current through the divider: q_meas = q − f·C·R_th·(q − q_r). Default OFF |
| `:SENSe:OWIRe:SCAN` | search the 1-Wire bus (`-200` while a DS18B20 cycle is running) |
| `:SENSe:OWIRe:LIST?` | `<n>,<ROM1>,<ROM2>,…`, ROM as 16 hex digits |
| `:SENSe:OWIRe:MAP <201…208>,<ROM\|NONE>` | pin / unpin a channel; ROM CRC is checked (`-224`), one ROM per channel (`-221`) |
| `:SENSe:OWIRe:MAP? [<ch>]` | `201:<ROM\|NONE>,202:…` |

### Calibration

| Command | Reply / action |
|---|---|
| `:CALibration:RTOP <ohm>[,(@list)]` / `? [(@list)]` | top divider resistor, 1 kΩ…1 MΩ, channels 101–106 (default 101–105) |
| `:CALibration:BETA <B>,<R25>[,(@list)]` / `? [(@list)]` | NTC model: B 1000…10000 K, R25 100 Ω…10 MΩ; query replies `B,R25` pairs. Default B = 3950, R25 = 100 kΩ |
| `:CALibration:ADC:CS <pF>` / `?` | effective ADC sampling capacitance used by the correction, 0…20 pF (default 4) |
| `:CALibration:ADC:QR <q>` / `?` | level the sampling capacitor starts from, as a fraction of VREF+, 0…1 (default 0.196) |
| `:CALibration:STORe` | save calibration, 1-Wire map, NPLC, line, scan and correction to QSPI flash (two copies with sequence numbers). Not allowed while `INIT:CONT ON` (`-200`); flash error `-250` |
| `:CALibration:DEFault` | factory values, stored copies erased |

The stored record is loaded at boot.

### Diagnostics and system

| Command | Reply / action |
|---|---|
| `:DIAGnostic?` | `<HSE\|HSI>,<SYSCLK MHz>,<VDDA V>,<TMCU °C>,<uptime ms>,<loop max µs>,<fault before reset 0\|1>,<reset cause>,<flash JEDEC ID>,<cal copy and seq, e.g. A3; -0 = none>` |
| `:DIAGnostic:REF? [<n>]` | `<mean code>,<SD in LSB>,<ratio>,<deviation ppm>` for the REF channel from the last cycle (`n` is accepted, 1…64, and currently ignored) |
| `:SYSTem:LED AUTO\|OFF\|IDENT` / `?` | front LED mode; `IDENT` blinks 5 Hz and returns to `AUTO` after 30 s |
| `:SYSTem:DFU` | jump to the ST system bootloader (USB DFU, `0483:df11`) for firmware update |
| `:SYSTem:REBoot` | restart |

## 7. Errors

The queue is FIFO, 8 entries per link; on overflow the last entry becomes `-350`. A parse error stops the rest of the line; an execution error does not.

| Code | Text |
|---|---|
| -100 | Command error (line too long, more than 4 commands) |
| -102 | Syntax error |
| -108 | Parameter not allowed |
| -109 | Missing parameter |
| -113 | Undefined header |
| -200 | Execution error |
| -221 | Settings conflict |
| -222 | Data out of range |
| -224 | Illegal parameter value |
| -250 | Mass storage error |
| -310 | System error |
| -350 | Queue overflow |
| -410 | Query INTERRUPTED |

Instrument codes 101–402 (HSE failure, VDDA out of range, REF drift, HardFault logged, NTC open/short, 1-Wire stuck / CRC, DHT22 timeout / checksum) have texts reserved in `scpi_error_str()`.

## 8. Service commands

Lines that are not SCPI are handled by the service command set used during bring-up and testing: `PING`, `INFO?`, `USB?`, `COMM?`, `FAULT?`, `ADC?`, `REF?`, `NTC?`, `OW?`, `TEMP?`, `DHT?`, `SENSDIAG?`, `ADCDIAG?`, `DFU`, `HELP` and others (see the header of `Core/Src/main.c`). Their formats may change between versions; use SCPI for automation.

## 9. Examples

```
> *IDN?
< HighSNR Lab,HSL-TMP-H750,<UID>,0.11+<git>
> :MEAS? (@101:105)
< 23.4512,23.4498,23.5120,23.4875,23.4630
> :FETC:STAT? (@101:106,201)
< OK,OK,OK,OK,OK,OK,OK
> :SENS:NPLC 10;:SENS:NPLC?
< 10
> :ROUT:SCAN (@101:105,201:203)
> :SYST:ERR?
< 0,"No error"
```

Python (pyserial), see also `firmware_h750/tools/hsl.py`:

```python
import serial
with serial.Serial("COM7", timeout=10) as p:   # DTR is set on open
    p.write(b":MEAS? (@101:106)\n")
    print(p.readline().decode().strip())
```
