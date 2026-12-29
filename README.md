# DRL Racer4 Reborn

**ExpressLRS (ELRS), video and LED control for the DRL CTM2-D receiver**

New firmware for the receiver of the **DRL Racer4** drone. It turns DRL's closed 915 MHz receiver into an [ExpressLRS](https://www.expresslrs.org) (ELRS) 4.x receiver, and it keeps the rest of the drone working: sticks to Betaflight, DRL's own link to the flight controller board, and the video transmitter, which you can now control from your radio.

<p align="center">
  <a href="https://youtube.com/shorts/cYCLn4EP-Qk"><img src="https://i.ytimg.com/vi/cYCLn4EP-Qk/hqdefault.jpg" alt="Demo of the receiver working" width="480"></a><br>
  <a href="https://youtube.com/shorts/cYCLn4EP-Qk"><img src="docs/images/watch-demo.svg" alt="Watch the demo on YouTube" width="480"></a>
</p>

**This is an unofficial community project. It is not made by, or affiliated with, the Drone Racing League (DRL) or ExpressLRS.** It has been developed on one drone so far. Use it at your own risk.

**On this page**

- [What it does](#what-it-does)
- [How the original system works](#how-the-original-system-works)
- [What we built on top of it](#what-we-built-on-top-of-it)
- [The easy way: DRL Pit Crew](#the-easy-way-drl-pit-crew)
- [Set up the receiver](#set-up-the-receiver)
- [Set up video control on the radio](#set-up-video-control-on-the-radio)
- [Change channel, power, and on or off](#change-channel-power-and-on-or-off)
- [Choose your pilot and change the LEDs](#choose-your-pilot-and-change-the-leds)
  - [Add a season or a pilot](#add-a-season-or-a-pilot)
  - [Pattern guide](#pattern-guide)
- [Update the receiver from your radio](#update-the-receiver-from-your-radio)
- [If something does not work](#if-something-does-not-work)
- [More documentation](#more-documentation)

## What it does

- **Radio link:** ELRS 4.x at 915 MHz, up to 100 Hz, with normal ELRS binding and failsafe.
- **Sticks:** SBUS to Betaflight, on the wiring that is already in the drone.
- **Video:** choose one of 40 channels of the usual 5.8 GHz bands or type a frequency, set the power, and switch the VTX on or off. From **DRL Race Deck**, a script for EdgeTX radios, a switch, or the receiver's console.
- **Current frequency:** the script shows what the VTX is on when you open it.
- **FC board:** speaks DRL's *Dan* protocol with the second processor there, so status and battery voltage still work.
- **LEDs and pilot mode:** choose your pilot or any of DRL's 71 built-in colors in the same script.
- **Updates over the air:** with **DRL OTA Pit Stop**, a second script for the radio.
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
| After a power cycle | | channel, power, and on or off are saved in the receiver and sent again |
| Updates | | over SWD, or over the air |

A change on the radio takes this way, and the button only turns green when the VTX has confirmed it:

```mermaid
flowchart LR
    LUA["DRL Race Deck<br>on the radio"] <-- "CRSF" --> MOD["ELRS transmitter<br>(unmodified)"]
    MOD <-- "ELRS, 915 MHz" --> RX["RX with<br>this firmware"]
    RX <-- "set_freq, rd_ld, ..." --> VTX["VTX"]
```

## The easy way: DRL Pit Crew

**DRL Pit Crew** is a Windows program that sets up both ends: first the receiver, then the radio. Each step can be skipped. It gets the latest release from this page, and shows it next to the version that you have.

<p align="center"><img src="docs/images/pit-crew.png" alt="DRL Pit Crew has found the receiver and offers to back up and flash it" width="600"></p>

> [!WARNING]
> It is new, and **has not been tried with a real debug probe or a real radio yet**, only with simulated ones. The steps by hand below are proven.

1. Read [First: put the arm switch on channel 5](#first-put-the-arm-switch-on-channel-5-aux1) and [What you need](#what-you-need). Python and pyOCD are not needed.
2. Download **DRL-Pit-Crew-windows.exe** from the [latest release](https://github.com/antoshig13/drl-ctm2-d-elrs/releases/latest) and open it. Windows may warn about an unknown publisher: choose **More info > Run anyway**.
3. **Receiver:** connect a CMSIS-DAP probe, an ST-Link or a J-Link as the program shows. It checks the chip, saves the old firmware in `Documents\DRL Receiver Backups`, and only then flashes the new one. It can also put a saved firmware back.
4. **Radio:** plug it in and choose **USB Storage (SD)** on its screen. The program copies the scripts and the pilots, and deletes older versions of the scripts. Your own pilots and other scripts stay. When the SD card has no room for the pictures of the pilots, it leaves them out.
5. Go on with [Bind](#5-bind-it-to-your-transmitter) and [Set up Betaflight](#6-set-up-betaflight).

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
- **Radio:** any EdgeTX radio for flying. The video script needs a color screen and EdgeTX 2.6 or newer. It fits itself to the size of the screen, also an upright one. Only the RadioMaster TX16S with 480 x 272 pixels has been tested for real, other sizes only on a computer.
- **Debug probe:** an SWD probe that pyOCD supports, such as a CMSIS-DAP probe, ST-Link or J-Link.
- **Drone battery:** the board is powered from the drone while you flash it.
- **Computer:** Python 3 and this whole project (**Code > Download ZIP**), unpacked.

The firmware is **[elrs-rx-mk22-v1.4.0.hex](firmware/elrs-rx-mk22-v1.4.0.hex)**.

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
pyocd flash -t k22f firmware/elrs-rx-mk22-v1.4.0.hex
```

If the chip is locked, pyOCD erases it first. When it has finished, unplug the battery and plug it in again. The **blue LED flashes fast**, which means it is ready to bind. If you updated from an older version of this project, the binding is kept and the green LED blinks instead.

If you get *No cores were discovered*, *secure state* or *mass erase failed*, run this instead. It erases the whole chip and flashes it again:

```
pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py firmware/elrs-rx-mk22-v1.4.0.hex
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

1. Copy [`tools/edgetx/racedeck.lua`](tools/edgetx/racedeck.lua) to the folder `/SCRIPTS/TOOLS/` on the radio's SD card.
   - **Replacing an older copy?** Also delete `racedeck.luac` there. The radio makes that file itself, and can keep starting the old script from it.
   - **Coming from an older version?** Delete `ctmvtx.lua`, `ctmvtx.luac`, `ctmupd.lua` and `ctmupd.luac`, and rename the folder `/SCRIPTS/CTMVTX/` to `/SCRIPTS/RACEDECK/`.
2. Create the folder `/SCRIPTS/RACEDECK/` and copy [`tools/edgetx/drone.png`](tools/edgetx/drone.png) into it. This is the drone on the page with all colors.
3. Switch the drone and the radio on, and wait for the steady green LED.
4. On the radio, open **SYS > Tools > DRL Race Deck**.

After a few seconds, the top line shows the current frequency of the VTX.

**Optional, a switch for six channels:** in the radio's **Mixes**, assign a 6-position switch to **channel 12**. Its positions are R1, R2, F2, F4, R7 and R8.

> ⚠️ Fit the antenna of the VTX before you power the drone, and don't let the VTX run hot on the bench. Check which frequencies you may use where you fly. Many of the channels are outside the licence-free 5725 to 5875 MHz.

## Change channel, power, and on or off

**Disarm first.** While the drone is armed, every change is refused.

<p align="center"><img src="docs/images/vtx-table.png" alt="DRL Race Deck with the channel table, P1 to P3, and the VTX button" width="480"></p>

| To | Do this |
|---|---|
| choose a channel | Tap it, or turn to it with the wheel and press. **PAGE** jumps to the next row |
| type a frequency | **Type MHz**, enter 5645 to 5945, then **OK** |
| change the power | **P1** is the lowest, **P3** is DRL's level |
| switch the video off or on | Press the **VTX** button. It shows the state, and green means on |
| choose a pilot, change the LEDs | **[LEDs](#choose-your-pilot-and-change-the-leds)** |
| leave | **RTN** |

**Yellow** means that the change is on its way, and **green** that the VTX has confirmed it. That takes a few seconds. The channel, the power, and on or off are saved and come back after a power cycle.

> **No picture after you plugged in the drone?** The VTX may still be switched off from the last time. The script shows it. When it starts,
> the VTX always transmits for a few seconds, also when it was switched off, until the receiver can reach it.

| Band | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| A (Boscam A) | 5865 | 5845 | 5825 | 5805 | 5785 | 5765 | 5745 | 5725 |
| B (Boscam B) | 5733 | 5752 | 5771 | 5790 | 5809 | 5828 | 5847 | 5866 |
| E (Boscam E) | 5705 | 5685 | 5665 | 5645 | 5885 | 5905 | 5925 | 5945 |
| F (FatShark) | 5740 | 5760 | 5780 | 5800 | 5820 | 5840 | 5860 | 5880 |
| R (Raceband) | 5658 | 5695 | 5732 | 5769 | 5806 | 5843 | 5880 | 5917 |

**Power:** each level is about 3 dB more at the synthesizer chip. The power at the antenna has not been measured, so there are no milliwatts here. Up close, the picture looks the same at every level. The difference shows in the range.

**Without a radio:** the receiver's debug console (3.3 V, 115200 baud, PTC4 out, PTC3 in) takes `vtx R1`, `vtx 5800`, `vtx power 1`, `vtx off`, `vtx on` and `help`.

## Choose your pilot and change the LEDs

Press **LEDs**, choose a season and a pilot, and the drone's LEDs get the pilot's color. Changes are refused while the drone is armed, like all others.

<p align="center">
<img src="docs/images/led-page.png" alt="The LED page with the seasons on the left and the buttons on the right" width="400">
<img src="docs/images/pilot-page.png" alt="A season: the drone in the pilot's colors on the left, the pilots on the right" width="400">
</p>

| To | Do this |
|---|---|
| choose a season | Tap it, or turn to it with the wheel and press |
| see a pilot's colors | Tap the pilot, or turn the wheel. The drone on the left shows them |
| see more pilots | Swipe up or down, or keep turning the wheel |
| choose this pilot | Tap the pilot again, press the wheel, or press **Set color**. The frame turns yellow, then green |
| switch the LEDs off or on | Press **LEDs ON** or **LEDs OFF**, which shows the state. They come back with their last color |
| choose from all colors | **All colors**, see below |
| set DRL's pilot mode | **Pilot mode ON** or **OFF**. It is saved, and the EC restarts |
| leave | **Back** or **RTN** |

**All colors** shows the 71 colors that DRL built into the drone, each with its own brightness and pattern. [The pattern guide](#pattern-guide) shows them all.

<p align="center"><img src="docs/images/color-page.png" alt="A drone from above in the chosen colors, and all 71 colors in a grid" width="480"></p>

Turn the wheel or tap a field, and the drone on the screen shows the colors and the pattern. Its patterns are slower than the real ones. Press the wheel, tap the field again, or press **Set color** to send it. The button and the field turn green when the drone has it.

The drone keeps the color, or that the LEDs are off, after a power cycle.

The drone's EC confirms that it took a command, but the LEDs themselves never answer. If they did not change, press again.

### Add a season or a pilot

You only add folders and pictures on the SD card. The script finds them when it starts:

```
/SCRIPTS/RACEDECK/
    2026/                                 the season
        54 Red-Blue Half-Arm (...)/       the LED pattern: its number, then any text
            AlexFPV.png                   the pilot: the name, and the picture
```

1. Copy the folder **`New season`** from `radio-sd-card.zip` of the release to `/SCRIPTS/RACEDECK/`, and rename it to the year. It has a folder for every pattern.
2. Drop each pilot's picture into the folder of the pattern. The name of the file is the name on the screen.
3. Start the script. The newest season comes first, and the pilots are in alphabetical order.

To give a pilot another pattern, move the picture to another folder.

- **Only the number of the folder counts.** The text behind it is for you, and says what the LEDs do. A folder without a number from the [pattern guide](#pattern-guide) is left out. Folders without pictures don't matter.
- **Pictures** are best as PNG with **176 x 189 pixels**. Others are made to fit, but the radio's memory is small: large ones do not open, and the script then shows the colors instead.

The pictures of the pilots are not in this repository. To make the zip yourself, run `python tools/edgetx/make_sd_card.py radio-sd-card.zip`, with your folder of seasons behind it if you have one.

### Pattern guide

Every pattern has a number, a color or two, and one of these movements:

| Movement | What the LEDs do | Numbers |
|---|---|---|
| Steady | Everything stays on | 3, 6, 8, 10, 12, 14, 18, 20, 22, 25, 27, 29, 33, 35, 38, 41, 43, 45, 47, 50, 68, 69 |
| Blinking | The arms stay on, the body blinks | 4, 9, 11, 13, 15, 17, 19, 21, 23, 26, 28, 30, 31, 36, 39, 42, 44, 46, 48, 51 |
| Half-Arm, one color | The body with the inner arms, and the outer arms, take turns | 5, 7, 16, 24, 32, 37, 40, 49 |
| Half-Arm, two colors | The body with the inner arms, and the outer arms, swap colors | 34, 54, 58, 70 to 74 |
| Alternating | The arms and the body swap colors | 52, 53 |
| X | The body with two arms, and the other two arms, swap colors | 55, 56, 57, 59, 60, 61 |
| Disco | The arms flash, the body sparkles | 62 to 65 |
| Starlight | Everything sparkles | 66 |

Two drones side by side are the two steps of the same pattern. These are the pictures of the script, not photos. The guide is in the zip too, as `Pattern guide.png`.

<p align="center"><img src="docs/images/patterns.png" alt="All 71 patterns with their numbers and names, each as a drone from above" width="840"></p>

**Pilot mode** is on or off, not a number per pilot, and it does not choose a pattern. With it on, the EC takes "armed" from Betaflight, hides its start-up warnings, and goes to the next LED color each time **channel 6** goes up while the drone is disarmed. [More about it](docs/VTX_AND_EC.md#leds-and-pilot-mode).

## Update the receiver from your radio

**DRL OTA Pit Stop** updates the receiver's firmware over the ELRS link, once this firmware is on it. OTA means over the air.

<p align="center"><img src="docs/images/update-halfway.png" alt="A drone on its way through colorful gates to a checkered hexagon" width="480"></p>

1. Take the propellers off, and plug in the drone's battery.
2. Copy [`tools/edgetx/pitstop.lua`](tools/edgetx/pitstop.lua) and [`firmware/ctm_rx.bin`](firmware/ctm_rx.bin) to `/SCRIPTS/TOOLS/` on the SD card. Delete an old `pitstop.luac` there.
3. In the radio's **ELRS** script, set **Telem Ratio** to **1:2** to make it faster.
4. Disarm, keep the radio close, start **SYS > Tools > DRL OTA Pit Stop**, and press **ENTER**.

The drone on the screen flies through the gates while the firmware is sent. When it is in the checkered gate, the receiver restarts and installs it. This takes about 6.5 minutes at 100 Hz. Afterwards set **Telem Ratio** back. The binding is kept.

**Just want to see the flight?** Before you press ENTER, tap the checkered gate three times quickly. This plays a demo of 15 seconds that sends nothing. It needs no drone and no `ctm_rx.bin`.

> `ctm_rx.bin` is only for updates over the air. Never flash it with a debug probe.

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
| The script still looks like the old version | Delete `racedeck.luac` in `/SCRIPTS/TOOLS/` on the SD card, then start the script again |
| *The VTX does not answer* | Check that the LED of the VTX is on |
| *No answer. Does the receiver have firmware 1.4.0?* | Flash the current firmware |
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
2bad24e675f213165a40f3df4da7ce81e160922f3871d7be98b4b90fffee1143  elrs-rx-mk22-v1.4.0.hex
```
