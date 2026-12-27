# VTX control and the EC link

Version 1.1 adds two things to the working 1.0.6 receiver: it controls DRL's video transmitter
(VTX), and it talks to the EC on the flight controller board like the original receiver did. The
radio settings, binding and SBUS are the same as in 1.0.6.

> ⚠️ **1.1.2 has not run on a real board yet.** With 1.1.1, the VTX and its channel changes from the radio work on the
> real board, but the power levels and off did not. 1.1.2 corrects both. It was tested on an emulated receiver chip with a
> simulated transmitter, VTX and EC. The commands and frames come from reading the original firmware.
> Do the [bench test](#first-bench-test) before anything else.

## First bench test

Take the **propellers off**. Put a **dummy load** on the VTX antenna connector, or at least its antenna.
Keep the VTX cool, for example with a fan.

1. **With everything unplugged,** check two wires with a continuity meter: receiver ball C6 (PTD3) to
   pin RB10 of the VTX's dsPIC, and ball A6 (PTD2) to RB11. The firmware assumes them, nobody has measured them.
2. Flash 1.1.2 as described in the [README](../README.md). The binding is kept, unless the chip was locked and had to be erased.
3. Plug in the battery. The LED of the VTX has to come on. The green LED of the receiver has to become steady, and all sticks and the failsafe have to work as before.
   **If they don't, stop here and flash 1.0.6 again.**
4. On the receiver's debug console (PTC4 is its output, PTC3 its input, 3.3 V, 115200 8N1) type `vtx`.
   It should not say `no answer`.
5. Type `vtx R1`. After about 3 seconds it should say `5658 MHz R1, confirmed, output on`, and goggles
   on R1 should show a picture. Try `vtx power 1`, `vtx off` and `vtx on`.
6. Do the same from the radio with the script below. Then arm without propellers and check that a change
   is refused.
7. On the EC's USB console type `dan_ping 10`. `PING RESPONSE` means that the Dan link works in both directions.
8. Switch the radio off while armed. SBUS has to stop and the motors with it.

## Controlling the VTX

A change is only accepted **while disarmed**, and only from 5645 to 5945 MHz. It counts as confirmed when
the VTX has acknowledged every command, reports a lock, and reports its output switches in the right position.

The frequency and the power are saved in the receiver and sent again whenever the VTX restarts, also in flight.
"Off" switches off the RF output of the synthesizer and the amplifiers. It is not saved: after the drone was unplugged, the VTX is on again. It always transmits for a few
seconds on the channel of its own pins before the receiver can reach it.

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
- PTC2 of the receiver (ball C2) is held low, because high switches the VTX off. PTD5 (ball A7) is held high, so that
  the chip in the SBUS line inverts. The original firmware does both.
- Plug in the battery **before** the USB cable of the EC. The EC checks the battery, the OSD chip and the camera only once,
  when it starts. On USB power alone it reports `VBAT FAULT`, and can report `OSD COM FAIL` and `CAM NO CON`.
- If the OSD chip has no power, the EC can also hang while it starts, and then its USB console prints nothing. This was found by
  running the EC's original firmware on a computer.
