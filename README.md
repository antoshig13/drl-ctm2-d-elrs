# ExpressLRS for the DRL CTM2-D

Firmware 1.0.6 turns the DRL CTM2-D receiver board into a 915 MHz ExpressLRS (ELRS) 4.x receiver that sends SBUS to your flight controller. It is an unofficial community project, not affiliated with DRL or the ExpressLRS team, and has been tested on one real board so far. Use it at your own risk.

<p align="center">
  <a href="https://youtube.com/shorts/cYCLn4EP-Qk"><img src="https://i.ytimg.com/vi/cYCLn4EP-Qk/hqdefault.jpg" alt="Demo of the receiver working" width="480"></a><br>
  <a href="https://youtube.com/shorts/cYCLn4EP-Qk"><img src="docs/images/watch-demo.svg" alt="Watch the demo on YouTube" width="480"></a>
</p>

> 🚧 **VTX support is a work in progress.** Version 1.0.6 does not control the video transmitter. The source code here is version 1.1.2, which does. Changing channels from the radio works on the real board since 1.1.1. The corrected power levels and off have not been tested there yet. For a bench test, use [`elrs-rx-mk22-v1.1.2-untested.hex`](firmware/elrs-rx-mk22-v1.1.2-untested.hex) and follow [docs/VTX_AND_EC.md](docs/VTX_AND_EC.md).

This page explains how to flash it. To change or build the code in MCUXpresso IDE, see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

> ⚠️ **Take the propellers off** and leave them off until you have finished step 6. Flashing erases the original DRL firmware, and this project has no copy of it.

## Download

**[⬇️ Download the firmware: elrs-rx-mk22-v1.0.6.hex](https://github.com/antoshig13/drl-ctm2-d-elrs/releases/download/v1.0.6/elrs-rx-mk22-v1.0.6.hex)** ([release 1.0.6](https://github.com/antoshig13/drl-ctm2-d-elrs/releases/tag/v1.0.6))

The hex is also in the [`firmware`](firmware) folder, together with a [zip](https://github.com/antoshig13/drl-ctm2-d-elrs/raw/main/firmware/elrs-rx-mk22-v1.0.6.zip) that adds the recovery and diagnostic tools.

## Check your parts first

- **Receiver:** the DRL CTM2-D board (from the DRL Racer4) with an NXP **MK22FN512CAP12** chip and a Semtech **SX1262** radio. Don't flash any other board, because the wiring will differ.
- **Transmitter:** a 900 MHz module with **ELRS 4.x**, set to **FCC915**. ELRS 3.x and 2.4 GHz modules won't connect. Only transmit on 915 MHz where it is allowed.
- **Debug probe:** an SWD probe that pyOCD supports, such as a CMSIS-DAP probe, ST-Link or J-Link.
- **Drone battery:** the board is powered from the drone while you flash it.
- **Computer:** Python 3 and the [firmware download](#download) or this whole project (**Code > Download ZIP**), unpacked.

## 1. Install pyOCD

```
python -m pip install pyocd
```

## 2. Connect the probe

**The board needs its own power while you flash it, because the probe doesn't supply any.** Leave the receiver installed in the drone and power it from the drone battery.

> ⚠️ The whole drone is live while the battery is plugged in. Before you plug it in:
> - Take the propellers off.
> - Fit all antennas, including the video transmitter's.
> - Don't connect the probe's 3.3 V or 5 V output to the board.

You only need three wires: **SWDIO**, **SWCLK** and **GND**. With the battery unplugged, connect them to the pads on the edge of the board:

![SWD pads on the edge of the DRL CTM2-D, from VTref at the top to nReset at the bottom](docs/images/swd-pinout.jpg)

| Pad, counted from the top | Connect to the probe's |
| --- | --- |
| 2: SWDIO | SWDIO |
| 3: GND | GND |
| 4: SWCLK | SWCLK |

Some probes, such as J-Link, also need **VTref** (pad 1) to sense the board's voltage.

Then plug in the drone battery and leave it plugged in until flashing has finished. The video transmitter can get hot, so don't leave the drone powered longer than you need.

## 3. Flash the firmware

Open a terminal in the unpacked project folder and run this:

```
pyocd flash -t k22f firmware/elrs-rx-mk22-v1.0.6.hex
```

If you only downloaded the hex or the zip, open the terminal in the folder with the hex and leave out `firmware/` and `tools/` in the commands. The recovery and diagnostic commands below need the zip or the whole project.

If the chip is locked, pyOCD erases it first. When it has finished, unplug the battery and plug it in again. The **blue LED flashes fast**, which means it is ready to bind.

If you get *No cores were discovered*, *secure state* or *mass erase failed*, run this instead. It erases the whole chip and flashes it again:

```
pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py firmware/elrs-rx-mk22-v1.0.6.hex
```

Only this recovery also needs the reset pad, **nReset** (the bottom pad in the photo). Connect it to the probe's RESET, or hold it to GND with a wire and remove that wire when the script tells you to.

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
