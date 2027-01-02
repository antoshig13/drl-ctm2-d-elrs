# Install by hand

[DRL Pit Crew](INSTALL.md) does all of this for you on Windows. These steps are for Mac and Linux, for when the program does not work, and to rescue a receiver.

> [!CAUTION]
> Read [First: put the arm switch on channel 5](INSTALL.md#first-put-the-arm-switch-on-channel-5-aux1) before you start.

> ⚠️ **Take the propellers off** and leave them off until you have finished every test. Flashing erases the original DRL firmware, and this project does not include a copy of it.

## What you need

- The receiver, transmitter, radio and drone battery from [Install](INSTALL.md#what-you-need).
- **Debug probe:** an SWD probe that pyOCD supports, such as a CMSIS-DAP probe, ST-Link or J-Link.
- **Computer:** Python 3 and this whole project (**Code > Download ZIP**), unpacked.

The firmware is **[elrs-rx-mk22-v1.4.0.hex](../firmware/elrs-rx-mk22-v1.4.0.hex)**. Its SHA-256:

```
2bad24e675f213165a40f3df4da7ce81e160922f3871d7be98b4b90fffee1143  elrs-rx-mk22-v1.4.0.hex
```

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

![SWD pads on the edge of the DRL CTM2-D, from VTref at the top to nReset at the bottom](images/swd-pinout.jpg)

| Pad, counted from the top | Connect to the probe's |
| --- | --- |
| 2: SWDIO | SWDIO |
| 3: GND | GND |
| 4: SWCLK | SWCLK |

Some probes, such as J-Link, also need **VTref** (pad 1) to sense the board's voltage.

Then plug in the drone battery and leave it plugged in until flashing has finished. The video transmitter can get hot, so don't leave the drone powered longer than you need.

## 3. Save the original firmware

If DRL's firmware is still on the chip and you may want it back, read it out first:

```
pyocd commander -t k22f -O auto_unlock=false -c "savemem 0x0 0x80000 original-rx.bin"
```

Keep `auto_unlock=false`. Without it, pyOCD **erases** a locked chip to get in. If the command fails because the chip is locked, the firmware cannot be read out this way. Keep the file to yourself, because it is DRL's software and can contain serial numbers of your board.

To put it back later, run `pyocd flash -t k22f original-rx.bin`. This has not been tried on a real board yet.

## 4. Flash the firmware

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

Then go on with [Bind](INSTALL.md#4-bind-it-to-your-transmitter), or copy the scripts first.

## 5. Copy the scripts to the radio

Everything is ready in `radio-sd-card.zip` of the [latest release](https://github.com/antoshig13/drl-ctm2-d-elrs/releases/latest).

1. Connect the radio with **USB Storage (SD)**, or put its SD card into the computer.
2. Unzip `radio-sd-card.zip` and copy its `SCRIPTS` folder onto the SD card, so that it joins the `SCRIPTS` folder there. The pilots have to end up in `/SCRIPTS/RACEDECK/`.
3. **Replacing an older copy?** Delete `racedeck.luac` and `pitstop.luac` in `/SCRIPTS/TOOLS/`. The radio makes these files itself, and can keep starting the old scripts from them.
4. **Coming from an older version?** Also delete `ctmvtx.lua`, `ctmvtx.luac`, `ctmupd.lua` and `ctmupd.luac` there, and the folder `/SCRIPTS/CTMVTX/`.
5. Eject the drive, then unplug the radio.
