# How the original DRL Racer4 electronics work

What we learned about DRL's receiver (RX), the flight controller board (FC) and the video transmitter (VTX), and how they
talk to each other. It comes from reading the three original firmwares, from continuity tests, and from what our own
firmware does on a real drone. DRL's firmware files are not in this repository, because they belong to DRL.

How sure each fact is:

| Label | Meaning |
|---|---|
| **Measured** | Checked with a multimeter on the board |
| **Works** | Our firmware uses it like this on the real drone |
| **Firmware** | Read from DRL's code or saved settings, not checked on the board |
| **Guess** | The best explanation so far |

- [The big picture](#the-big-picture)
- [Wiring between the boards](#wiring-between-the-boards)
- [The receiver](#the-receiver)
- [The flight controller board](#the-flight-controller-board)
- [The Dan protocol](#the-dan-protocol)
- [The video transmitter](#the-video-transmitter)
- [Still open](#still-open)

## The big picture

```mermaid
flowchart LR
    TX["DRL ground station"] -- "915 MHz LoRa" --> RX["RX<br>MK22FN512 + SX1262"]
    RX -- "SBUS: sticks" --> FC["Betaflight<br>flight controller"]
    RX <-- "Dan: status, telemetry" --> EC["EC<br>ATSAMD51"]
    EC <-- "MSP" --> FC
    RX <-- "text commands" --> VTX["VTX<br>dsPIC33 + ADF4355-3"]
    RX -- "off line PTC2" --> VTX
```

The receiver is the hub. It turns the radio link into three separate conversations:

1. **SBUS** to Betaflight, one way. It carries the sticks and switches.
2. **Dan**, DRL's own binary protocol, to a second processor on the FC board called the *EC*. It carries armed, failsafe and
   kill one way, and battery voltage and attitude the other way.
3. **Plain text commands** to the VTX, for example `set_freq 5800`.

The EC and Betaflight are on the same board but are two processors. The EC has no VTX commands, so only the receiver controls
the video.

## Wiring between the boards

| RX ball | RX pin | Goes to | Carries | Evidence |
|---|---|---|---|---|
| A5 | PTC17 | chip marked "65", then the FC's SBUS pad | SBUS | Measured |
| A7 | PTD5 | second input of the "65" chip | polarity select, held high | Measured |
| D7 | PTD7 | EC pin PB13 (leg 26) | Dan, RX to EC | Measured |
| C7 | PTD6 | EC pin PB12 (leg 25) | Dan, EC to RX | Measured |
| C6 | PTD3 | VTX dsPIC RB10 | text commands | Works, the exact dsPIC pin is from the firmware |
| A6 | PTD2 | VTX dsPIC RB11 | answers | Works, the exact dsPIC pin is from the firmware |
| C2 | PTC2 | VTX off line, high = off | on or off | Works, the wire has not been followed |

**PTC2 and PTD5 matter.** An early version of ours left both floating, and the VTX stayed dark on the real drone. Now PTC2 is
held low and PTD5 high, like DRL does, and the VTX runs.

## The receiver

An NXP **MK22FN512CAP12** (Cortex-M4, 512 KB flash, 128 KB RAM) with a Semtech **SX1262** LoRa radio.

### Modes

Two pins, PTC0 and PTC1, choose a role at power-on. The same firmware runs in the ground station and in the drone. (Firmware)

| Mode | Name | Role |
|---|---|---|
| 0 | Taranis | ground side, takes sticks from a radio |
| 1 | Drone | serial monitor for the bench. It sends no sticks to the FC |
| 2 | CTM2-G | ground side |
| 3 | CTM2-D | **in the drone**: SBUS out, Dan to the EC, commands to the VTX |

### Pins

| Ball | Pin | Use |
|---|---|---|
| A5, B5 | PTC17, PTC16 | LPUART0: SBUS out, receive unused in the drone |
| D7, C7 | PTD7, PTD6 | UART0: Dan out and in |
| C6, A6 | PTD3, PTD2 | UART2: VTX out and in |
| A1, C3 | PTC4, PTC3 | UART1: text console out and in, 3.3 V, 115200 8N1 |
| A7 | PTD5 | SBUS polarity, high = inverted = SBUS |
| C2 | PTC2 | VTX off line, high = off |
| D4 | PTB19 | high while UART0 sends. What it drives is unknown |
| C1, B1 | PTC0, PTC1 | mode |
| G5, G4, H3, G3 | PTA14 to PTA17 | radio: chip select, clock, MOSI, MISO |
| H4, D3, B6 | PTA13, PTB18, PTD1 | radio: reset, BUSY, DIO1 |
| H2 | PTA18 | 32 MHz clock |
| H6, E2, E1, D1 | PTA12, PTB10, PTB11, PTB16 | LEDs green, orange, blue, red, all active low |
| B2, A10 | PTC5, PTE3 | radio front end. DRL switches both around every transmission (see below) |
| F4, F7, F5, G1 | PTA3, PTA0, PTA2, RESET_b | SWDIO, SWCLK, SWO, reset |

Ball numbers come from an earlier hardware reference. A5, A7, C7 and D7 were confirmed by measuring.

### Radio

DRL's link is its own LoRa protocol, not ExpressLRS: 500 kHz bandwidth, coding rate 4/5, normal IQ. Racing uses spreading
factor 5 with 48-byte packets, and `revive` uses spreading factor 6 with 24-byte packets. (Firmware)

Before a transmission, DRL sets PTC5 low and PTE3 high, and the opposite before it receives. That looks like an antenna switch
or amplifier control. **Our firmware does not drive these two pins.** The link and telemetry work without them, but it is a
possible way to more range. (Firmware, the effect is a guess)

### Console

Commands are in capitals. `STATUS`, `GET_CFG_LORA_PARAMS` and `GET_VTX_FREQ 0` to `7` only read. `VTX_DISABLE` and `VTX_ENABLE`
drive PTC2. (Firmware)

### What it does with the VTX

It sends `set_freq` with one of eight stored frequencies: 5665, 5685, 5725, 5745, 5860, 5885, 5500 and 5800 MHz. It reads
`rd_gpio`, and uses none of the VTX's other commands. PTC2 goes high on a kill, after a long loss of the link and during a
firmware update. (Firmware)

## The flight controller board

It has two processors.

- **Betaflight** flies the drone and takes SBUS.
- **The EC**, an ATSAMD51J19 with DRL's own code, runs the race electronics: LEDs, OSD, camera and infrared.

| EC port | Pins, receive / transmit | Connected to |
|---|---|---|
| SERCOM4 | PB13 / PB12 | the RX, Dan at 115200 (Measured) |
| SERCOM3 | PA23 / PA22 | Betaflight, MSP at 115200 (Firmware) |
| SERCOM1 | PA17 / PA16 | "Smart Drone Controller", Dan (Firmware) |
| SERCOM0 | PA05 / PA04 | LED controller, Dan (Firmware) |
| USB | USB socket | text console, type `help` |

About every 20 ms the EC asks Betaflight one question over MSP: armed state, stick channels, attitude, motors or version. It has
no SBUS input of its own. Its warning `FC NO SBUS` repeats Betaflight's "no receiver signal".

### The self-test at power-on

The EC checks the battery, the OSD chip and the camera once, when it starts.

- On USB power alone it reports `VBAT FAULT`, and can report `OSD COM FAIL` and `CAM NO CON`. **Plug in the battery first, then USB.**
- If the OSD chip has no power, the EC can hang while it starts. Then its console prints nothing. That is what happened
  with an early version of ours, which left the video side off. (The hang was found by running the EC's firmware on a computer.)

### SBUS and the "65" chip

100000 baud, 8E2, 25 bytes: `0x0F`, 16 channels of 11 bits, a flags byte (bit 2 frame lost, bit 3 failsafe), `0x00`.

The processor sends the signal the right way up, and the five-legged chip marked "65" inverts it. It behaves like an XOR gate:
PTD5 high inverts, which is what SBUS needs, and PTD5 low passes the signal through. The wiring is measured, the type of the
chip is a guess.

## The Dan protocol

Two wires at 115200 baud, 8N1. It was read from both firmwares, and they match.

| Order | Field | Size | Notes |
|---|---|---|---|
| 1 | Start | 1 | `0xBA` |
| 2 | Length | 2 | of the payload, low byte first |
| 3 | Opcode | 1 | kind of message |
| 4 | Destination | 1 | high digit: device, low digit: race channel minus one |
| 5 | Source | 1 | the same |
| 6 | Payload | length | |
| 7 | Checksum | 2 | low byte first |

- **Addresses:** the RX is `0x1n` and the EC `0x4n`. A low digit of `F` means everyone.
- **Escaping:** a `0xBA` or `0xDA` after the start byte is sent as `0xDA` followed by that byte. Length and checksum are worked
  out before that.
- **Checksum:** polynomial `0x1021`, start value 0, from the length to the end of the payload. Each byte enters at the *bottom*, so
  the usual CRC-16 tools give other results. The text `123456789` gives `0xBEEF`. C code: [`source/ec/dan_frame.c`](../source/ec/dan_frame.c).

| Direction | Opcode | Meaning |
|---|---|---|
| RX to EC | `0x21` | status: armed, failsafe, killed, race ready, paired, channel, link health |
| RX to EC | `0xEE`, `0xEF` | kill, revive |
| RX to EC | `0x01` | got your telemetry |
| RX to EC | `0xCE` | a line for the EC's console: `00`, its length, the text with a zero at the end. Any console command works |
| EC to RX | `0x01` | got your console line |
| EC to RX | `0x22` | telemetry, 21 bytes: battery voltage, yaw, pitch, roll, altitude, temperature |

To test the link, take the propellers off and type `info` and then `dan_ping 10` on the EC's USB console (`11` for race channel 2,
and so on). `PING RESPONSE` means that both directions work.

## The video transmitter

A **dsPIC33EP512MC202** controls an **ADF4355-3** frequency synthesizer. The board calls itself *Frequency Agile RF Board*,
version 2.12.

> ⚠️ Six of its built-in channels are around 2 GHz and six around 4 GHz. Those generally need authorization. Use a dummy load on the bench.

### How it runs

1. It loads its settings and reads four channel pins, RA0 to RA3.
2. It tunes the synthesizer with the output muted, and then switches the output on.
3. Every second it checks the channel pins and whether the synthesizer is locked. Without a lock it switches the output off.
4. Every 5 seconds it corrects the video gain for temperature and frequency.

| Channel pins | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| MHz | 3910 | 3930 | 4030 | 4090 | 4170 | 4190 | 5665 | 5725 |
| **Channel pins** | **8** | **9** | **10** | **11** | **12** | **13** | **14** | **15** |
| MHz | 1995 | 2015 | 2040 | 2095 | 2185 | 2205 | 5860 | 5885 |

### Commands

38 text commands at 115200 baud, 8N1, 3.3 V. The useful ones:

| Command | What it does |
|---|---|
| `help`, `help <command>` | lists the commands, or how to use one |
| `rd_ver` | firmware version |
| `set_freq <MHz>` | tunes now. Also applies a new power level and synthesizer register |
| `rd_freq <0 to 15>` | the built-in channel table |
| `rd_ld` | lock: 0 none, 1 or 2 locked |
| `rd_gpio` | pins as hex. Bits 15 and 14 are the transmit switches, bits 3 to 0 the channel pins |
| `wr_gpio <hex>` | drives the transmit switches |
| `rd_ut`, `wr_ut <type>` | unit type. The VTX sets its transmit switches by itself only while this is exactly `vTX` |
| `rd_pwr_lvl_tbl 2`, `wr_pwr_lvl_tbl 2 3900 6100 <0 to 3>` | output level of the synthesizer for 3900 to 6100 MHz |
| `rd_synth 6`, `wr_synth 6 <hex>` | register 6 of the synthesizer. Bit 6 is its RF output |
| `rd_synth 4`, `wr_synth 4 <hex>` | register 4. Bit 6 is its power-down. The other bits differ between boards, so read it first |
| `rd_temp` | temperature |
| `update_flash` | stores **all** current settings for good. Our firmware never sends it |

Three things that cost us time:

- **`wr_pwr_lvl_tbl` never answers.** Nearly every other `set_` and `wr_` command says `ACK` or `NAK`. Waiting for an answer here made our
  firmware report that the VTX was silent. Read the level back with `rd_pwr_lvl_tbl` instead.
- **Clearing the transmit switches is not a real off.** The synthesizer keeps running, and on the real drone a screen nearby still
  showed the picture. Clearing bit 6 of register 6 as well (`wr_synth 6 0x35000036`, then `set_freq`) was not enough either: snow
  for a moment, then the picture was back. This project now also sets the power-down bit in register 4, which stops the synthesizer.
- **No command reports the current frequency.** Whoever tunes the VTX has to remember it.

### Output power

The four levels are -4, -1, +2 and +5 dBm **at the synthesizer chip**. DRL uses the third. What reaches the antenna depends on the
amplifiers behind it and has not been measured.

## Still open

- Which leg of the VTX does PTC2 reach, and does it also power the OSD?
- What does the LED controller do with each pattern number, and why did pattern 0 make it stop?
- What do PTB19, PTC5 and PTE3 of the receiver drive?
- Which part exactly is the "65" chip?
- What does each of the VTX's two transmit switches, RB14 and RB15, control?
- What is the output power at the antenna?

## Datasheets

[MK22FN512](https://www.nxp.com/docs/en/data-sheet/K22P121M120SF7.pdf) ·
[SX1262](https://www.semtech.com/products/wireless-rf/lora-connect/sx1262) ·
[ATSAMD51J19](https://www.microchip.com/en-us/product/ATSAMD51J19A) ·
[dsPIC33EP512MC202](https://www.microchip.com/en-us/product/dsPIC33EP512MC202) ·
[ADF4355-3](https://www.analog.com/en/products/adf4355-3.html)
