# ExpressLRS for the DRL CTM2-D

Firmware 1.0.6 turns the DRL CTM2-D receiver board into a 915 MHz ExpressLRS (ELRS) 4.x receiver that sends SBUS to your flight controller. It is an unofficial community project, not affiliated with DRL or the ExpressLRS team, and has been tested on one real board so far. Use it at your own risk.

> 🚧 **VTX support is a work in progress.** Version 1.0.6 does not control the video transmitter yet, so set its channel and power another way.

This page explains how to flash it. To change or build the code in MCUXpresso IDE, see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

> ⚠️ **Take the propellers off** and leave them off until you have finished step 6. Flashing erases the original DRL firmware, and this project has no copy of it.

## Check your parts first

- **Receiver:** the DRL CTM2-D board (from the DRL Racer4) with an NXP **MK22FN512CAP12** chip and a Semtech **SX1262** radio. Don't flash any other board, because the wiring will differ.
- **Transmitter:** a 900 MHz module with **ELRS 4.x**, set to **FCC915**. ELRS 3.x and 2.4 GHz modules won't connect. Only transmit on 915 MHz where it is allowed.
- **Debug probe:** an SWD probe that pyOCD supports, such as a CMSIS-DAP probe, ST-Link or J-Link.
- **Computer:** Python 3 and this project: **Code > Download ZIP**, then unpack it.

## 1. Install pyOCD

```
python -m pip install pyocd
```

## 2. Connect the probe

With the power off, connect the probe to the SWD pads on the edge of the board. Hold the board as in the photo, with the mounting hole between the fifth and sixth pad:

![SWD pads on the edge of the DRL CTM2-D, from VTref at the top to nReset at the bottom](docs/images/swd-pinout.jpg)

| Pad, top to bottom | Signal | Connect to the probe's |
| --- | --- | --- |
| 1 | VTref | VTref |
| 2 | SWDIO / TMS | SWDIO |
| 3 | GND | GND |
| 4 | SWCLK / TCK | SWCLK |
| 5 | GND | not needed |
| | *hole* | |
| 6 | SWO / TDO | not needed |
| 7 | NC | not connected |
| 8 | NC / TDI | not needed |
| 9 | GNDDetect | not needed |
| 10 | nReset | RESET (recommended) |

Fit the antenna, then power the receiver the way it is normally powered. Don't power it from the probe.

## 3. Flash the firmware

Open a terminal in the unpacked project folder and run:

```
pyocd flash -t k22f firmware/elrs-rx-mk22-v1.0.6.hex
```

If the chip is locked, pyOCD erases it first. When it has finished, switch the receiver off and on. The **blue LED flashes fast**, which means it is ready to bind.

If you get *No cores were discovered*, *secure state* or *mass erase failed*, run this instead. It erases the whole chip and flashes it again:

```
pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py firmware/elrs-rx-mk22-v1.0.6.hex
```

If your probe has no reset wire, connect nRESET to GND by hand and remove that wire when the script tells you to.

## 4. Bind it to your transmitter

1. Put the receiver 2 to 3 metres from the transmitter, and use low power.
2. On an EdgeTX radio, open **SYS > Tools > ExpressLRS**.
3. Set **Packet Rate** to **100Hz**. Don't choose 200Hz or 100Hz Full, because they won't connect.
4. Press **Bind**.

A **steady green LED** means it is connected. To bind again later, switch the receiver on three times, each time for less than two seconds.

## 5. Connect the flight controller

Connect the receiver's serial output and GND to the flight controller's **SBUS** input. In Betaflight:

1. In **Ports**, turn on **Serial RX** for that UART.
2. In **Receiver**, choose **Serial (via UART)** (older versions: *Serial-based receiver*) and **SBUS**.
3. Leave `serialrx_inverted` off.

## 6. Test before you fly

- Every stick and switch moves the right channel. Put your arm switch on channel 5 (AUX1).
- Switching the transmitter off triggers the flight controller's failsafe.
- The green LED stays on during a range test at low power.

## What the LEDs mean

| LED | Meaning |
| --- | --- |
| Blue, flashing fast | Waiting to bind |
| Green, blinking | Searching for the transmitter |
| Green, steady | Connected |
| Orange, flashing | Receiving an update |
| Red, steady | The radio chip was not found |

If it won't bind, run this, press **Bind** while it counts, and read the `RESULT` line at the end:

```
pyocd commander -t k22f -M attach --script tools/read_diagnostics.py -c receiver
```

## Licence and source code

This firmware is free software under the **GPL-3.0**, like [ExpressLRS](https://github.com/ExpressLRS/ExpressLRS), whose code it follows. It comes without any warranty. If you pass it on, include the licence and the source code. Both are in this repository. `device/` is from NXP (BSD-3-Clause) and `CMSIS/` is from Arm (Apache-2.0).

SHA-256 of `firmware/elrs-rx-mk22-v1.0.6.hex`:

```
f1239fb2894d2a0e23b205170ea5606e823a173ab6cfc51b6592ea5933a5d3c6
```
