# ExpressLRS and VTX control for the DRL CTM2-D

New firmware for the receiver of the **DRL Racer4** drone. It turns DRL's closed 915 MHz receiver into an [ExpressLRS](https://www.expresslrs.org) (ELRS) 4.x receiver, and it keeps the rest of the drone working: sticks to Betaflight, DRL's own link to the flight controller board, and the video transmitter, which you can now control from your radio.

<p align="center">
  <a href="https://youtube.com/shorts/cYCLn4EP-Qk"><img src="https://i.ytimg.com/vi/cYCLn4EP-Qk/hqdefault.jpg" alt="Demo of the receiver working" width="480"></a><br>
  <a href="https://youtube.com/shorts/cYCLn4EP-Qk"><img src="docs/images/watch-demo.svg" alt="Watch the demo on YouTube" width="480"></a>
</p>

It is an unofficial community project, not affiliated with DRL or ExpressLRS, and has been developed on one drone so far. Use it at your own risk.

**On this page**

- [What it does](#what-it-does)
- [How the original system works](#how-the-original-system-works)
- [What we built on top of it](#what-we-built-on-top-of-it)
- [Set up the receiver](#set-up-the-receiver)
- [Set up video control on the radio](#set-up-video-control-on-the-radio)
- [Change channel, power, and on or off](#change-channel-power-and-on-or-off)
- [Change the LEDs and the pilot mode](#change-the-leds-and-the-pilot-mode)
- [If something does not work](#if-something-does-not-work)
- [More documentation](#more-documentation)

## What it does

- **Radio link:** ELRS 4.x at 915 MHz, up to 100 Hz, with normal ELRS binding and failsafe.
- **Sticks:** SBUS to Betaflight, on the wiring that is already in the drone.
- **Video:** choose one of 40 channels of the usual 5.8 GHz bands or type a frequency, set the power, and switch the VTX on or off. From an EdgeTX script, a switch, or the receiver's console.
- **Current frequency:** the script shows what the VTX is on when you open it.
- **FC board:** speaks DRL's *Dan* protocol with the second processor there, so status and battery voltage still work.
- **LEDs and pilot mode:** the same script changes them through the drone's own electronics.
- **Safety:** nothing about the video or the LEDs can be changed while the drone is armed.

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

**[Read the full reference](docs/ORIGINAL_SYSTEM.md)** for every pin, the Dan protocol with its unusual checksum, and the VTX commands, with a note on how sure each fact is.

## What we built on top of it

| Part | DRL's original | This project |
|---|---|---|
| Radio link | DRL's own LoRa protocol | ExpressLRS 4.x, written for this chip from the ExpressLRS source code |
| Sticks | SBUS | the same SBUS, CRSF as an option |
| EC link | Dan | Dan, rebuilt: status, telemetry, ping, and commands for the LEDs and the pilot mode. A kill is never sent |
| Video channels | 8 fixed frequencies | bands A, B, E, F and Raceband, or any frequency from 5645 to 5945 MHz |
| Video power | always the same level | P1, P2 and P3 |
| Video control | only by DRL's own system | from an EdgeTX radio, with an answer from the VTX for every change |
| After a power cycle | | channel and power are saved in the receiver and sent again |
| Updates | | over SWD, or over the air |

A change on the radio takes this way, and the button only turns green when the VTX has confirmed it:

```mermaid
flowchart LR
    LUA["CTM VTX script<br>on the radio"] <-- "CRSF" --> MOD["ELRS transmitter<br>(unmodified)"]
    MOD <-- "ELRS, 915 MHz" --> RX["RX with<br>this firmware"]
    RX <-- "set_freq, rd_ld, ..." --> VTX["VTX"]
```

## Set up the receiver

### First: put the arm switch on channel 5 (AUX1)

> [!CAUTION]
> **This is the most important setting.** The receiver, the video lock and the drone's EC all read "armed" from channel 5, and from nowhere else: high is armed, low is disarmed.
>
> - **Arm switch on another channel:** the drone can fly while the receiver thinks it is disarmed. Then nothing stops you from switching the video off or changing its channel **in flight**, and the EC is told the wrong state.
> - **Something else on channel 5:** the receiver takes that switch for the arm switch. While it is up, video and LED changes are refused, even on the bench.
>
> Set it in both places: channel 5 in the radio's **Mixes**, and **AUX 1** for **ARM** in Betaflight's **Modes** tab, with the high end of the range as armed. [Check it](#7-test-before-you-fly) before you fly.

> ⚠️ **Take the propellers off** and leave them off until you have finished every test. Flashing erases the original DRL firmware, and this project does not include a copy of it.

### What you need

- **Receiver:** the DRL CTM2-D board (from the DRL Racer4) with an NXP **MK22FN512CAP12** chip and a Semtech **SX1262** radio. Don't flash any other board, because the wiring will differ.
- **Transmitter:** a 900 MHz module with **ELRS 4.x**, set to **FCC915**. ELRS 3.x and 2.4 GHz modules won't connect. Only transmit on 915 MHz where it is allowed.
- **Radio:** any EdgeTX radio for flying. The video script needs a color screen of 480 x 272 and EdgeTX 2.6 or newer, like the RadioMaster TX16S.
- **Debug probe:** an SWD probe that pyOCD supports, such as a CMSIS-DAP probe, ST-Link or J-Link.
- **Drone battery:** the board is powered from the drone while you flash it.
- **Computer:** Python 3 and this whole project (**Code > Download ZIP**), unpacked.

The firmware is **[elrs-rx-mk22-v1.3.2.hex](firmware/elrs-rx-mk22-v1.3.2.hex)**.

> **Still to be tried on the real drone in 1.3.2:** the pilots, *LEDs OFF*, *Brightness*, *Pattern* and *Speed*. The LED command behind the
> first four works there when it is typed on the EC's own console.

### 1. Install pyOCD

```
python -m pip install pyocd
```

### 2. Connect the probe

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

### 3. Save the original firmware

If DRL's firmware is still on the chip and you may want it back, read it out first:

```
pyocd commander -t k22f -O auto_unlock=false -c "savemem 0x0 0x80000 original-rx.bin"
```

Keep `auto_unlock=false`. Without it, pyOCD **erases** a locked chip to get in. If the command fails because the chip is locked, the firmware cannot be read out this way. Keep the file to yourself, because it is DRL's software and can contain serial numbers of your board.

### 4. Flash the firmware

Open a terminal in the unpacked project folder and run this:

```
pyocd flash -t k22f firmware/elrs-rx-mk22-v1.3.2.hex
```

If the chip is locked, pyOCD erases it first. When it has finished, unplug the battery and plug it in again. The **blue LED flashes fast**, which means it is ready to bind. If you updated from an older version of this project, the binding is kept and the green LED blinks instead.

If you get *No cores were discovered*, *secure state* or *mass erase failed*, run this instead. It erases the whole chip and flashes it again:

```
pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py firmware/elrs-rx-mk22-v1.3.2.hex
```

Only this recovery also needs the reset pad, **nReset** (the bottom pad in the photo). Connect it to the probe's RESET, or hold it to GND with a wire and remove that wire when the script tells you to.

### 5. Bind it to your transmitter

1. Put the receiver 2 to 3 metres from the transmitter, and use low power.
2. On an EdgeTX radio, open **SYS > Tools > ExpressLRS**.
3. Set **Packet Rate** to **100Hz**. Don't choose 200Hz or 100Hz Full, because they won't connect.
4. Set **Telem Ratio** to anything but **Off**. The video script needs it. **1:8** makes it answer faster.
5. Press **Bind**.

A **steady green LED** means it is connected. To bind again later, switch the receiver on three times, each time for less than two seconds.

### 6. Set up Betaflight

In the drone, the receiver is already wired to the flight controller. In Betaflight:

1. In **Ports**, turn on **Serial RX** for the UART with the SBUS input.
2. In **Receiver**, choose **Serial (via UART)** (older versions: *Serial-based receiver*) and **SBUS**.
3. Leave `serialrx_inverted` off.
4. In **Modes**, set **ARM** to **AUX 1** (channel 5), with the range at the high end. **[This has to be channel 5](#first-put-the-arm-switch-on-channel-5-aux1).**

### 7. Test before you fly

- **The arm switch, with the propellers off:** in Betaflight's **Receiver** tab, AUX 1 has to move with it. Then arm the drone and press a channel in the [video script](#set-up-video-control-on-the-radio): it has to say *Refused: disarm first*. If the channel changes instead, the arm switch is not on channel 5.
- Every stick and switch moves the right channel.
- Switching the transmitter off triggers the flight controller's failsafe.
- The green LED stays on during a range test at low power.
- The [bench test](docs/VTX_AND_EC.md#first-bench-test) of the video and the FC board.

## Set up video control on the radio

1. Copy [`tools/edgetx/ctmvtx.lua`](tools/edgetx/ctmvtx.lua) to the folder `/SCRIPTS/TOOLS/` on the radio's SD card. Replace an older copy: the script and the firmware belong together.
2. Switch the drone and the radio on, and wait for the steady green LED.
3. On the radio, open **SYS > Tools > CTM VTX**.

After a few seconds, the top line shows the current frequency of the VTX.

**Optional, a switch for six channels:** in the radio's **Mixes**, assign a 6-position switch to **channel 12**. Its positions are R1, R2, F2, F4, R7 and R8.

> ⚠️ Fit the antenna of the VTX before you power the drone, and don't let the VTX run hot on the bench. Check which frequencies you may use where you fly. Many of the channels are outside the licence-free 5725 to 5875 MHz.

## Change channel, power, and on or off

**Disarm first.** While the drone is armed, every change is refused.

<p align="center"><img src="docs/images/vtx-table.png" alt="The CTM VTX script with the channel table, P1 to P3, ON and OFF" width="480"></p>

| To | Do this |
|---|---|
| choose a channel | Tap it, or turn to it with the wheel and press. **PAGE** jumps to the next row |
| type a frequency | **Type MHz**, enter 5645 to 5945, then **OK** |
| change the power | **P1** is the lowest, **P3** is DRL's level |
| switch the video off | **OFF**. It is on again after the next power cycle. [If a picture is left](#if-a-picture-is-left-after-off), press it again |
| choose a pilot, change the LEDs | **[Pilots](#choose-your-pilot)**, **[LEDs](#change-the-leds-and-the-pilot-mode)** |
| leave | **RTN** |

**Yellow** means that the change is on its way, and **green** that the VTX has confirmed it. That takes a few seconds. The channel and the power are saved and come back after a power cycle.

| Band | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| A (Boscam A) | 5865 | 5845 | 5825 | 5805 | 5785 | 5765 | 5745 | 5725 |
| B (Boscam B) | 5733 | 5752 | 5771 | 5790 | 5809 | 5828 | 5847 | 5866 |
| E (Boscam E) | 5705 | 5685 | 5665 | 5645 | 5885 | 5905 | 5925 | 5945 |
| F (FatShark) | 5740 | 5760 | 5780 | 5800 | 5820 | 5840 | 5860 | 5880 |
| R (Raceband) | 5658 | 5695 | 5732 | 5769 | 5806 | 5843 | 5880 | 5917 |

**Power:** each level is about 3 dB more at the synthesizer chip. The power at the antenna has not been measured, so there are no milliwatts here. Up close, the picture looks the same at every level. The difference shows in the range.

**Without a radio:** the receiver's debug console (3.3 V, 115200 baud, PTC4 out, PTC3 in) takes `vtx R1`, `vtx 5800`, `vtx power 1`, `vtx off`, `vtx cut`, `vtx on` and `help`.

### If a picture is left after OFF

**OFF** stops the synthesizer of the VTX. If you still see a picture, press **OFF** again: this cuts the power of the VTX with DRL's own
off line. **ON** brings it back after a few seconds.

> ⚠️ The second OFF may also take the power from the OSD chip. Then the OSD text can be missing afterwards, or the EC can hang.
> If that happens, unplug the battery and plug it in again.

## Choose your pilot

Press **Pilots**, choose a pilot, and the drone's LEDs get the pilot's colors.

<p align="center"><img src="docs/images/pilot-page.png" alt="The pilot page with one pilot in the middle, the neighbors beside it, and the colors of the arms and the body" width="480"></p>

| To | Do this |
|---|---|
| see the next pilot | Swipe left or right, turn the wheel, or tap the one beside it |
| choose this pilot | Tap the picture, or press the wheel. The frame turns yellow, then green |
| change the season | **PAGE**, once there is more than one |
| leave | **RTN** |

The pilots are grouped by season. The script comes with the 2025 selection.

**Pictures** are not included, because they are not ours to publish. Without one, the script shows a card with the name and the colors. To add
your own, save each as a PNG of **176 x 189 pixels**, named after the pilot in small letters, in the season's folder on the SD card:

```
/SCRIPTS/CTMVTX/2025/amari.png
```

**To add a season or change a color,** edit `SEASONS` at the top of `ctmvtx.lua`. A season is a name and a list of pilots, with
red, green and blue from 0 to 255 for the arms and the body:

```lua
{ name = "2026",
  { "Amari", arms = { 255, 255, 255 }, body = { 0, 110, 255 } },
},
```

## Change the LEDs and the pilot mode

In the script, press **LEDs**. Changes are refused while the drone is armed, like all others.

<p align="center"><img src="docs/images/led-page.png" alt="The LED page with color, brightness, pattern, speed, LEDs off and pilot mode" width="480"></p>

| Button | What it does |
|---|---|
| **-**, **+** | change the number on the screen. Nothing is sent yet |
| **Set** at Color | shows one of the LED controller's own colors, 3 to 74. [The list](docs/VTX_AND_EC.md#built-in-colors-and-patterns) |
| **Set** at Brightness or Pattern | sends the colors of the chosen pilot again, with that brightness and pattern |
| **Set** at Speed | sets the speed of the patterns. 100 is DRL's own, lower is slower |
| **Next color** | goes one color further |
| **LEDs OFF** | makes all LEDs dark. Choose a pilot or a color to bring them back |
| **Mode ON**, **Mode OFF** | sets DRL's pilot mode. It is saved, and the EC restarts |

The drone's EC confirms that it took a command. The LEDs themselves never answer, so the page cannot show what is set now.

**After a power cycle** the drone shows its last built-in color again. The colors of a pilot are not kept, so choose the pilot again.

**If the LEDs stay dark and take no changes,** press **Set** at Speed. If that does not help, unplug the battery and plug it in again.

**Pilot mode** is on or off, not a number per pilot, and it does not choose a pattern. With it on, the EC takes "armed" from Betaflight, hides its start-up warnings, and goes to the next LED color each time **channel 6** goes up while the drone is disarmed. [More about it](docs/VTX_AND_EC.md#leds-and-pilot-mode).

## If something does not work

| LED | Meaning |
| --- | --- |
| Blue, flashing fast | Waiting to bind |
| Green, blinking | Searching for the transmitter |
| Green, steady | Connected |
| Orange, flashing | Receiving an update |
| Red, steady | The radio chip was not found |

| Problem | Try this |
|---|---|
| It won't bind | Run the command below, press **Bind** while it counts, and read the `RESULT` line at the end |
| Bound, but the green LED keeps blinking | Set the packet rate to 100Hz |
| The script stays at *Reading the VTX* | Set **Telem Ratio** to anything but Off. The bottom line of the script says where the connection ends |
| *The VTX does not answer* | Check that the LED of the VTX is on |
| *No answer. Does the receiver have firmware 1.3.1?* | Flash the current firmware |
| *Switch the video on first* | The power of the VTX is cut. Press **ON**, then try again |
| *The EC does not answer* | The receiver has to be set to SBUS, and the battery plugged in |
| *Refused: disarm first* or *Armed: no changes* | Disarm. If the drone is disarmed, something else is on channel 5, which has to be [the arm switch](#first-put-the-arm-switch-on-channel-5-aux1) |
| Video changes are accepted while armed | **Don't fly.** The arm switch is [not on channel 5](#first-put-the-arm-switch-on-channel-5-aux1) |
| The EC reports `VBAT FAULT`, `OSD COM FAIL` or `CAM NO CON` | Unplug everything, then plug in the battery **before** the EC's USB cable |

```
pyocd commander -t k22f -M attach --script tools/read_diagnostics.py -c receiver
```

## More documentation

| Page | What is in it |
|---|---|
| [docs/ORIGINAL_SYSTEM.md](docs/ORIGINAL_SYSTEM.md) | how DRL's receiver, FC board and VTX work: pins, protocols, commands |
| [docs/VTX_AND_EC.md](docs/VTX_AND_EC.md) | video control, LEDs, pilot mode and the EC link of this firmware, with the bench test |
| [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | build and change the code in MCUXpresso IDE or with `make`, tests |

To change the channel table, the switch or the limits, edit [`config/vtx_channels.h`](config/vtx_channels.h) and [`config/user_config.h`](config/user_config.h), and the top of the script.

## Licence and source code

This firmware is free software under the **GPL-3.0**, like [ExpressLRS](https://github.com/ExpressLRS/ExpressLRS), whose code it follows. It comes without any warranty. If you pass it on, include the licence and the source code. Both are in this repository. `device/` is from NXP (BSD-3-Clause) and `CMSIS/` is from Arm (Apache-2.0). DRL's original firmware is not included.

SHA-256 of the firmware file:

```
311f13a1242faa40f56e38944e12c8f7da4259008241d7ba6496dbaca3c5dc0f  elrs-rx-mk22-v1.3.2.hex
```
