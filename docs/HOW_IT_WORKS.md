# How it works

[Back to the start page](../README.md)

## How the original system works

The drone has three boards. The receiver is the hub, and it has a separate conversation with each of the others:

```mermaid
flowchart LR
    TX["Radio and<br>transmitter"] -- "915 MHz" --> RX["RX<br>MK22FN512 + SX1262"]
    RX -- "SBUS: sticks" --> FC["Betaflight<br>flight controller"]
    RX <-- "Dan: status, telemetry" --> EC["EC<br>ATSAMD51"]
    EC <-- "MSP" --> FC
    RX <-- "text commands" --> VTX["VTX<br>dsPIC33 + ADF4355-3"]
```

| Link | Pins on the RX | How it works |
|---|---|---|
| RX to Betaflight | PTC17 | SBUS. A small chip marked "65" inverts the signal while PTD5 is high |
| RX to EC | PTD7 out, PTD6 in | *Dan*, DRL's binary protocol, 115200 baud. The RX reports armed, failsafe and kill, the EC sends battery voltage and attitude |
| RX to VTX | PTD3 out, PTD2 in | plain text at 115200 baud, for example `set_freq 5800`, which the VTX answers with `ACK` |
| VTX off line | PTC2 | high switches the VTX off |

Things that are good to know:

- **The FC board has two processors.** Betaflight flies the drone. The *EC* runs DRL's extras such as LEDs, OSD and camera.
- **DRL's radio link is its own**, so ELRS transmitters cannot talk to the original firmware.
- **The VTX is frequency agile.** It covers far more than the FPV band, and some of its built-in channels are around 2 and 4 GHz. DRL's receiver only offered eight fixed frequencies, one of them at 5500 MHz.
- **The EC tests the battery, the OSD and the camera once, at power-on.** Plug in the battery before its USB cable, or it reports faults that are not there.

**[Read the full reference](ORIGINAL_SYSTEM.md)** for every pin, the Dan protocol with its unusual checksum, and the VTX commands, with a note on how sure each fact is.

## What we built on top of it

| Part | DRL's original | This project |
|---|---|---|
| Radio link | DRL's own LoRa protocol | ExpressLRS 4.x, written for this chip from the ExpressLRS source code |
| Sticks | SBUS | the same SBUS, CRSF as an option |
| EC link | Dan | Dan, rebuilt: status, telemetry, ping, and commands for the LEDs and the pilot mode. A kill is never sent |
| Video channels | 8 fixed frequencies | bands A, B, E, F and Raceband, or any frequency from 5645 to 5945 MHz |
| Video power | always the same level | P1, P2 and P3 |
| Video control | only by DRL's own system | from an EdgeTX radio, with an answer from the VTX for every change |
| After a power cycle | | channel, power, and on or off are saved in the receiver and sent again |
| Updates | | with DRL Pit Crew, or over the air |

A change on the radio takes this way, and the button only turns green when the VTX has confirmed it:

```mermaid
flowchart LR
    LUA["DRL Race Deck<br>on the radio"] <-- "CRSF" --> MOD["ELRS transmitter<br>(unmodified)"]
    MOD <-- "ELRS, 915 MHz" --> RX["RX with<br>this firmware"]
    RX <-- "set_freq, rd_ld, ..." --> VTX["VTX"]
```
