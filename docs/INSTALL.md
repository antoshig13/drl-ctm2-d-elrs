# Install and update

[Back to the start page](../README.md)

**DRL Pit Crew** for Windows installs the firmware on the receiver, and then the scripts on the radio. You can skip either one.

> [!WARNING]
> DRL Pit Crew is new. It has only been tested with a simulated receiver, probe and radio, **not with real ones yet**. The [steps by hand](MANUAL_INSTALL.md) have been used on a real drone. They are also the way for **Mac and Linux**.

## First: put the arm switch on channel 5 (AUX1)

> [!CAUTION]
> **This is the most important setting.** The receiver, the video lock and the drone's EC all read "armed" from channel 5, and from nowhere else: high is armed, low is disarmed.
>
> - **Arm switch on another channel:** the drone can fly while the receiver thinks it is disarmed. Then nothing stops you from switching the video off or changing its channel **in flight**, and the EC is told the wrong state.
> - **Something else on channel 5:** the receiver takes that switch for the arm switch. While it is up, video and LED changes are refused, even on the bench.
>
> Set it in both places: channel 5 in the radio's **Mixes**, and **AUX 1** for **ARM** in Betaflight's **Modes** tab, with the high end of the range as armed. [Check it](#6-test-before-you-fly) before you fly.

## What you need

- **Receiver:** the DRL CTM2-D board (from the DRL Racer4) with an NXP **MK22FN512CAP12** chip and a Semtech **SX1262** radio. Don't flash any other board, because the wiring will differ.
- **Transmitter:** a 900 MHz module with **ELRS 4.x**, set to **FCC915**. ELRS 3.x and 2.4 GHz modules won't connect. Only transmit on 915 MHz where it is allowed.
- **Radio:** any EdgeTX radio for flying. The scripts need a color screen and EdgeTX 2.6 or newer. They fit themselves to the size of the screen, also an upright one. Only the RadioMaster TX16S with 480 x 272 pixels has been tested for real, other sizes only on a computer.
- **Debug probe:** a CMSIS-DAP probe, an ST-Link or a J-Link, for the first flash of the receiver. An ST-Link needs ST's driver (STSW-LINK009), and a J-Link needs SEGGER's software.
- **Drone battery:** the board is powered from the drone while you flash it.
- **Computer:** Windows, and a USB cable for the radio that also carries data.

## 1. Open DRL Pit Crew

Download **DRL-Pit-Crew-windows.exe** from the [latest release](https://github.com/antoshig13/drl-ctm2-d-elrs/releases/latest) and open it. There is nothing to install. Windows may warn about an unknown publisher: choose **More info > Run anyway**.

**The program comes with the next release.** Release 1.4.0 does not have it yet, and its scripts only fit screens of 480 x 272. Until then, follow the [steps by hand](MANUAL_INSTALL.md) or [build it yourself](DEVELOPMENT.md#drl-pit-crew).

## 2. Flash the receiver

> ⚠️ The whole drone is live while the battery is plugged in. **Take the propellers off** and leave them off until you have finished every test. Fit all antennas, including the video transmitter's. Don't connect the probe's 3.3 V or 5 V output to the board.

1. With the battery unplugged, connect the probe's **SWDIO**, **SWCLK** and **GND** to the pads on the edge of the board. The program shows this picture too. Some probes, such as J-Link, also need **VTref**.

   <img src="images/swd-pinout.jpg" alt="SWD pads on the edge of the DRL CTM2-D, from VTref at the top to nReset at the bottom" width="360">

2. Plug the probe into the computer and the battery into the drone. The program finds both and shows which firmware is on the receiver.
3. Press **Back up and flash**. The old firmware is saved in `Documents\DRL Receiver Backups` first. Keep that file to yourself, because DRL's firmware is DRL's software and can contain serial numbers of your board.
4. When it says **Your receiver is ready**, unplug the battery, remove the wires, and plug the battery in again. The **blue LED flashes fast**, which means it is ready to bind. After an update from an older version of this project, the binding is kept and the green LED blinks instead.

- **Want DRL's firmware back?** Connect the receiver again and choose **Put an earlier firmware back**. This can take many minutes.
- **The chip is locked?** Then its firmware can't be saved. The program only erases it after you confirm that.
- **Flashing was interrupted?** Connect it again and flash once more.

## 3. Copy the scripts to the radio

1. In the program, go to **2 Radio**.
2. Switch the radio on, plug it into the computer, and choose **USB Storage (SD)** on its screen. The rest happens by itself.
3. When it says **Your radio is ready**, with the name of your radio, unplug it. If it asks you to eject the drive first, do that.

It copies **DRL Race Deck**, **DRL OTA Pit Stop** and the pilots to the right folders, and deletes older versions of the scripts. Pilots that you added and other scripts stay. If the SD card has no room for the pictures of the pilots, it leaves them out, and Race Deck shows the colors instead.

## 4. Bind it to your transmitter

1. Put the receiver 2 to 3 metres from the transmitter, and use low power.
2. On an EdgeTX radio, open **SYS > Tools > ExpressLRS**.
3. Set **Packet Rate** to **100Hz**. Don't choose 200Hz or 100Hz Full, because they won't connect.
4. Set **Telem Ratio** to anything but **Off**. The video script needs it. **1:8** makes it answer faster.
5. Press **Bind**.

A **steady green LED** means it is connected. To bind again later, switch the receiver on three times, each time for less than two seconds.

## 5. Set up Betaflight

In the drone, the receiver is already wired to the flight controller. In Betaflight:

1. In **Ports**, turn on **Serial RX** for the UART with the SBUS input.
2. In **Receiver**, choose **Serial (via UART)** (older versions: *Serial-based receiver*) and **SBUS**.
3. Leave `serialrx_inverted` off.
4. In **Modes**, set **ARM** to **AUX 1** (channel 5), with the range at the high end. **[This has to be channel 5](#first-put-the-arm-switch-on-channel-5-aux1).**

## 6. Test before you fly

- **The arm switch, with the propellers off:** in Betaflight's **Receiver** tab, AUX 1 has to move with it. Then arm the drone and press a channel in the [video script](RACE_DECK.md#change-channel-power-and-on-or-off): it has to say *Refused: disarm first*. If the channel changes instead, the arm switch is not on channel 5.
- Every stick and switch moves the right channel.
- Switching the transmitter off triggers the flight controller's failsafe.
- The green LED stays on during a range test at low power.
- The [bench test](VTX_AND_EC.md#first-bench-test) of the video and the FC board.

## Update

Open DRL Pit Crew again. It finds the latest release by itself.

- **Radio:** go to **2 Radio** and connect it as before.
- **Receiver, with the probe:** connect it as before and press **Back up and flash**. The binding is kept.
- **Receiver, without the probe:** update the radio first, then follow [the next part](#update-the-receiver-from-your-radio).

### Update the receiver from your radio

**DRL OTA Pit Stop** updates the receiver's firmware over the ELRS link, once this firmware is on it. OTA means over the air.

<p align="center"><img src="images/update-halfway.png" alt="A drone on its way through colorful gates to a checkered hexagon" width="480"></p>

1. Take the propellers off, and plug in the drone's battery.
2. Have the radio [up to date](#update). DRL Pit Crew copies the script and the new firmware to it.
3. In the radio's **ELRS** script, set **Telem Ratio** to **1:2** to make it faster.
4. Disarm, keep the radio close, start **SYS > Tools > DRL OTA Pit Stop**, and press **ENTER**.

The drone on the screen flies through the gates while the firmware is sent. When it is in the checkered gate, the receiver restarts and installs it. This takes about 6.5 minutes at 100 Hz. Afterwards set **Telem Ratio** back. The binding is kept. To stop an update, press **RTN** twice within 3 seconds.

**Just want to see the flight?** Before you press ENTER, tap the checkered gate three times quickly. This plays a demo of 15 seconds that sends nothing. It needs no drone and no `ctm_rx.bin`.

> `ctm_rx.bin` is only for updates over the air. Never flash it with a debug probe.
