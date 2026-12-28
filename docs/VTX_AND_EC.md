# VTX control and the EC link

Beside being a receiver, this firmware does two things: it controls DRL's video transmitter
(VTX), and it talks to the EC on the flight controller board like the original receiver did.

How the original parts work is described in [ORIGINAL_SYSTEM.md](ORIGINAL_SYSTEM.md), and the setup in the
[README](../README.md).

> ⚠️ Do the [bench test](#first-bench-test) before you fly.

## First bench test

Take the **propellers off**. Put a **dummy load** on the VTX antenna connector, or at least its antenna.
Keep the VTX cool, for example with a fan.

1. If the VTX never answers, unplug everything and check two wires with a continuity meter: receiver ball C6 (PTD3) to
   pin RB10 of the VTX's dsPIC, and ball A6 (PTD2) to RB11.
2. Flash the firmware as described in the [README](../README.md). The binding is kept, unless the chip was locked and had to be erased.
3. Plug in the battery. The LED of the VTX has to come on. The green LED of the receiver has to become steady, and all sticks and the failsafe have to work as before.
   **If they don't, stop here and don't fly.**
4. On the receiver's debug console (PTC4 is its output, PTC3 its input, 3.3 V, 115200 8N1) type `vtx`.
   It should not say `no answer`.
5. Type `vtx R1`. After about 3 seconds it should say `5658 MHz R1, confirmed, output on`, and goggles
   on R1 should show a picture. Try `vtx power 1`, `vtx off` and `vtx on`. After `vtx off` the picture has to stay away. If it
   does not, try `vtx cut`, and check the OSD after `vtx on`.
6. Do the same from the radio with the script below. Then arm without propellers and check that a change
   is refused.
7. On the EC's USB console type `dan_ping 10`. `PING RESPONSE` means that the Dan link works in both directions.
8. Press *Next color* on the LED page. The LEDs should change. Press *Mode ON*: the EC restarts, and `info` on its
   USB console should then show `Pilot Mode: 1`. *Mode OFF* undoes it.
   Then choose a pilot on the pilot page, and try *LEDs OFF*.
9. Switch the radio off while armed. SBUS has to stop and the motors with it.

## Controlling the VTX

> [!CAUTION]
> "Armed" always means channel 5 (AUX1) high. With the arm switch on another channel, this lock does not work in flight.
> See the [README](../README.md#first-put-the-arm-switch-on-channel-5-aux1).

A change is only accepted **while disarmed**, and only from 5645 to 5945 MHz. It counts as confirmed when
the VTX has acknowledged every command, reports a lock, and reports its output switches in the right position.

The frequency and the power are saved in the receiver and sent again whenever the VTX restarts, also in flight.
"Off" is not saved: after the drone was unplugged, the VTX is on again. It always transmits for a few seconds on the channel of
its own pins before the receiver can reach it.

There are two steps of off:

1. **Off** clears the transmit switches, the RF output of the synthesizer, and stops the synthesizer itself (its power-down bit). Up to
   1.2.0 the synthesizer kept running. On the real drone the picture then came back after a moment of snow. The VTX still answers.
2. **Power cut**, with OFF pressed again or `vtx cut`, drives PTC2 high. That is DRL's own off line. The VTX does not answer until it
   is switched on again, and changes are refused with "switch the video on first".

It is not known what else hangs on that line. The OSD chip may lose its power too. The EC waits for that chip without a limit, so it may hang, and
it surely needs the chip when it restarts. So the script does not change the pilot mode while the power is cut.

![The script with the channel table](images/vtx-table.png)
![Typing a frequency](images/vtx-keypad.png)

**From the radio:** copy `tools/edgetx/ctmvtx.lua` to `/SCRIPTS/TOOLS/` on the SD card and start *CTM VTX* from
the Tools page. It needs a color screen of 480 x 272, like the TX16S, and EdgeTX 2.6 or newer. Yellow is on
its way, green is confirmed by the VTX. *Telem Ratio* in the ELRS script must not be off. An answer takes a few
seconds, because telemetry is slow at 100 Hz; a ratio like 1:8 makes it faster.

When it opens, the script asks for the VTX's current frequency and shows it at the top. The VTX has no command that
reports it, so the receiver answers with the last frequency that the VTX has accepted. If it never got one, the
receiver reads which channel the VTX's own pins select.

**With a switch:** assign a 6-position switch to channel 12 in the radio's mixer. Its positions are R1, R2, F2,
F4, R7 and R8. Only moving it changes the channel; its position at power-on, and moves while armed, do nothing.

**On the console:** `help` lists the commands.

**To change** the table, the limits, the switch and its channels, edit `config/vtx_channels.h` and
`config/user_config.h`, and the top of `ctmvtx.lua`. Check which frequencies you may use where you fly: many of the
channels are outside the licence-free 5725 to 5875 MHz.

### Power levels

P1 to P3 set the output of the synthesizer chip (ADF4355-3) to -4, -1 and +2 dBm. That is **not** the power at the
antenna, which has not been measured, so there are no milliwatts here. P3 is what DRL used. P4 (+5 dBm) is locked
until you raise `USER_VTX_MAX_POWER_LEVEL`; measure the output and the heat first.

Each level is about 3 dB more, and the picture does not change while the signal is strong. To see a difference, keep the
VTX on one channel and walk away until the picture breaks up. If the amplifier follows in full, P1 breaks up at about half the
distance of P3. An RF power meter behind an attenuator shows it directly.

### Why a script of its own

The standard ELRS *VTX Admin* sends band and channel numbers without an answer, so the radio cannot know what the VTX
did, and it has no free frequency. The receiver's page in the ELRS script can only show lists. The new script sends
its own frames, repeats them until the receiver answers, and shows what the VTX has confirmed. It works through an
unmodified ELRS transmitter.

## LEDs and pilot mode

The LEDs belong to an LED controller on the flight controller board, and only the EC talks to it. The
receiver sends the EC a line for its console over Dan (opcode 0xCE), the same as typing it on the EC's USB port:

| In the script | On the receiver's console | Line for the EC |
|---|---|---|
| Next color | `led next` | `led advance` |
| Color | `led color 3` | `led color 3` |
| Pilot, Brightness, Pattern | `led look 1 255 0 0 0 0 255` | `led custom_color 0 1 255 255 0 0 0 0 255`: color to overwrite, pattern, brightness, RGB of the arms, RGB of the body |
| LEDs OFF | `led off` | the same with six zeros |
| Speed | `led pattern 3 2 255 30` | `led parameters 3 2 255 30`: color, pattern, brightness, frames per second |
| Mode ON, OFF | `pilot on`, `pilot off` | `set pilot_mode 1`, `set pilot_mode 0` |

![The pilot page](images/pilot-page.png)
![The LED page](images/led-page.png)

- The console of the EC can do much more, for example kill the drone. So the receiver only sends the lines in this
  table, with numbers up to 255, and never text from the radio.
- The EC acknowledges that it took a line. It passes LED commands on without an answer, so "Done" does not prove that the
  LEDs changed.
- Which colors and patterns exist, and whether they are kept after a power cycle, is decided by the LED controller. Its
  firmware is not known, so what each number for the pattern does has to be tried out.
- `led custom_color` shows on the LEDs at once: the line in the table made the arms red and the body blue on the real drone. Nothing
  may follow it. 1.3.0 sent `led color` right after it, and the colors never showed.
- `led brightness` of the EC did nothing on the real drone. So the script makes the red, green and blue smaller instead.
- `led parameters` with pattern 0 made the LEDs dark, and they took no more changes. The receiver refuses a 0 for the pattern, the
  brightness and the speed.
- The pilots use the LED controller's color 0 (`USER_LED_LOOK_COLOR`).
- The LED controller answers `led color` with an `ACK/NACK` on the EC's USB console, and `led custom_color` with nothing, although it works.
- Changes are refused while armed, and in particular the pilot mode, because it restarts the EC.

**What the pilot mode does**, read from the EC's original firmware: it is a switch, on or off. Setting it also sets three
others, saves all four, and restarts the EC.

| With the pilot mode on | EC setting |
|---|---|
| "Armed" and "failsafe" come from Betaflight instead of the receiver | poll for FC arm |
| While disarmed, radio channel 6 going above its middle moves the LEDs to the next color. It has to go below the middle again before the next step | `poll_rc_color_toggle` |
| The OSD shows no warnings from the start-up checks | `diagnostics_override` |
| The OSD title says "(Pilot)" | |

It does not choose an LED pattern. *Mode OFF* switches all of these off, also if they were set one by one before.

## The EC link

It runs with the SBUS settings, on UART0 (PTD7 to PB13 of the EC, PTD6 from PB12). With CRSF, the same UART listens to
the flight controller instead and the EC hears nothing.

| Situation | What the EC is told |
|---|---|
| Connected, disarmed | link, paired, race ready |
| Connected, armed | the same and armed |
| No link, or a different model | nothing but the race channel |
| Link lost while armed | the same and failsafe, until the link is back |

A kill is **never** sent. The original receiver killed the drone after a long loss of the link; here the flight
controller's own failsafe does that job.

Good to know:

- After a failsafe while armed, the EC stops its telemetry and infrared until you unplug the drone. That is how DRL made it.
- An EC that was killed with the original firmware remembers it for that race channel. The receiver's console then says so.
  Type `revive` on the EC's USB console, or change `USER_EC_CHANNEL`.
- The battery voltage from the EC appears on the radio as `RxBt`. `ec` on the receiver's console shows the other values.
- PTB19 goes high while the receiver sends to the EC, as in the original. What it switches is not known.
- PTC2 of the receiver (ball C2) is held low, because high switches the VTX off. Only the power cut drives it high. PTD5 (ball A7) is held high, so that
  the chip in the SBUS line inverts. The original firmware does both.
- Plug in the battery **before** the USB cable of the EC. The EC checks the battery, the OSD chip and the camera only once,
  when it starts. On USB power alone it reports `VBAT FAULT`, and can report `OSD COM FAIL` and `CAM NO CON`.
- If the OSD chip has no power, the EC can also hang while it starts, and then its USB console prints nothing. This was found by
  running the EC's original firmware on a computer.
