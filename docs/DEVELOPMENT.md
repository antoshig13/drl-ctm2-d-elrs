# Building and changing the firmware

To only flash the receiver, see the [flashing guide](../README.md).

Firmware that turns the receiver board (NXP MK22FN512CAP12 + Semtech SX1262) into
an ExpressLRS 4.x receiver. It speaks CRSF or SBUS to the flight controller and can
be updated over the radio link.

The official ELRS code only runs on ESP chips, so this is a rewrite for this chip that follows
the ExpressLRS source code. It is not an official ExpressLRS release.

**Status:** works on a real board with an ELRS 4.x transmitter at 100 Hz, sending SBUS to the
flight controller. The other rates, CRSF and updates over the air have only been tested on an
emulated chip with a simulated transmitter. Test on the bench, without propellers, first.

## Which packet rates work

| Packet rate | SX127x TX modules (most 900 MHz modules) | LR1121 / LR2021 TX modules |
|---|---|---|
| 25, 50, 100 Hz | yes | yes |
| 250 Hz, 200 Hz Full | not offered by these modules | yes |
| 200 Hz, 100 Hz Full, D50 | **no** | **no** |
| K1000 Full (FSK), dual band, 2.4 GHz | no | no |

The rates in the "no" row use LoRa spreading factor 6. The SX1262 cannot receive SF6
from an SX127x, by design of the chip, and the LR1121 modules imitate the SX127x at
SF6. No receiver firmware can change this. **Set the transmitter to 100 Hz or lower**,
otherwise the receiver keeps searching.

The transmitter needs **ELRS 4.x**. ELRS 3.x uses a different packet format.

## Build and flash with MCUXpresso IDE

1. Install an SDK that contains the MK22FN512xxx12, for example *FRDM-K22F*
   (drag it into the "Installed SDKs" view). The code does not use the SDK drivers,
   but the IDE needs the SDK to know the chip and to program its flash.
2. *File > Import > General > Existing Projects into Workspace*, select this folder
   (or the zip file) and finish.
3. Edit `config/user_config.h` if you want a binding phrase or other defaults.
4. *Project > Build*. The files appear in `Debug/`:
   - `elrs-rx-mk22.axf`, `.hex`, `.bin`: the complete firmware, for SWD
   - `elrs-rx-mk22_ota.bin`: only for updates over the air
5. Connect the SWD probe (SWDIO, SWCLK, GND), power the board from the drone battery
   with the propellers off, and press *Debug*. The IDE finds the probe, programs the flash and starts the firmware.

If the project shows an SDK version warning, accept the version you have installed.

### Flash without the IDE

    pyocd flash --target k22f elrs-rx-mk22.hex

or with J-Link Commander: `connect` (device `MK22FN512xxx12`, SWD), then
`loadfile elrs-rx-mk22.hex`. The `.bin` goes to address 0x00000000.

The flash configuration field keeps the chip unlocked. If the chip holds old firmware
that is locked, do a mass erase first (`pyocd erase --chip --target k22f`).

`firmware/` keeps released versions under their own names. After a change, raise the
number in `config/firmware_version.h`, build, and run `python tools/release.py Debug`
(or `Release`, or nothing after `make`) to add your build.

| Version | What changed |
|---|---|
| 1.2.0 | New, only tested on a computer so far. The LEDs and the pilot mode from the radio's script and the debug console, through the EC. The rest is the same as in 1.1.2. |
| 1.1.2 | Corrects the power levels and off, and the radio's script shows the current frequency when it opens. The receiver no longer waits for an answer to the power command that the VTX never gives, and off also stops the synthesizer. |
| 1.1.1 | Not kept as a file. **VTX and channel changes from the radio work on the real board**, power and off do not. Drives PTC2 and PTD5 like the original firmware. In 1.1.0 they were floating and the VTX stayed off. |
| 1.1.0 | Not kept as a file, the VTX stays off on the real board. Controls the VTX, talks to the EC with DRL's Dan protocol, commands on the debug console. See [VTX_AND_EC.md](VTX_AND_EC.md). Going back to 1.0.6 may need a new binding. |
| 1.0.6 | **Baseline, works on the real board.** Corrects the internal clock with the radio's 32 MHz clock at PTA18, connects faster. |
| 1.0.5 | Starts 2 seconds faster. Holds the link without the crystal at 25 Hz too. The red light no longer blinks. |
| 1.0.4 | **Earlier baseline, works on the real board.** SBUS to the flight controller instead of CRSF. Diagnostics of the answers to the radio. |
| 1.0.3 | No more restart every 2 seconds. Receives packets even if the radio's interrupt pin does not work. |
| 1.0.2 | Works without the crystal, diagnostics over SWD. Restarts every 2 seconds. |
| 1.0.1 | LED colors corrected, safe update image. Not kept as a file. Restarts every 2 seconds. |
| 1.0.0 | First version. Restarts every 2 seconds. |

Never flash a file named `_ota.bin` or `over-the-air-only.bin` over SWD. It is only for updates over the air and
does not start from address 0.

If pyOCD says *No cores were discovered*, *secure state* or *mass erase failed*, the chip
probably keeps resetting. This erases everything, the binding included, and flashes again:

    pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py firmware/elrs-rx-mk22-v1.0.6.hex

It needs the probe's reset wire on nRESET. Without one, connect nRESET to GND by hand and
remove that wire when the script says so.

`make` builds the same firmware on the command line with `arm-none-eabi-gcc`.

## Bind

Choose one of these:

- **Without a phrase:** a new receiver starts in binding mode, the blue LED flashes.
  Press *Bind* in the ELRS script of your radio. To bind again later, switch the power
  on three times, each time for less than two seconds.
- **With a phrase:** put it into `USER_BINDING_PHRASE` in `config/user_config.h` and
  flash. It must be the phrase of your transmitter.
- **From Betaflight:** the bind button in the Receiver tab also works.

| LED | Meaning |
|---|---|
| Green steady | connected |
| Green blinking | searching for the transmitter |
| Blue flashing | binding mode |
| Orange flashing | receiving an update |
| Red steady | the SX1262 does not answer |

The processor runs from its internal clock, which is up to 2 % off. The receiver measures that
error against the radio's 32 MHz oscillator, which also reaches PTA18 (ball H2). The radio switches
that oscillator on and off, so nothing runs from it: without it the receiver measures its clock
against the transmitter's packets. `read_diagnostics.py` below shows whether PTA18 is used.

The debug console (PTC4, 115200 8N1) prints the same in words. It takes commands on PTC3, try `help`.

If it does not bind, watch what the receiver hears over SWD and press *Bind* meanwhile:

    pyocd commander -t k22f -M attach --script tools/read_diagnostics.py -c receiver

## Connect the flight controller

The receiver sends **SBUS** (`USER_FC_PROTOCOL` in `config/user_config.h`). Connect its
serial output and GND to the SBUS pad of the flight controller, or on an F7 or H7 to any
UART RX pad. The inverter on the board produces the polarity that SBUS needs.

Betaflight: *Serial RX* on in the Ports tab for that UART, then *Serial-based receiver*
and *SBUS*. Leave `serialrx_inverted` off. SBUS carries no telemetry to the radio.

For **CRSF**, change *Protocol* on the receiver's page in the radio's ELRS script (*Other
Devices*), or `USER_FC_PROTOCOL`, and select *CRSF* with telemetry on in Betaflight. The
firmware compensates for the inverter, so `serialrx_inverted` stays off here too. For the
opposite direction it tries both polarities until it understands the telemetry. The EC link
needs the same UART and only works with SBUS.

If you bypass the inverter, set `FC_TX_HAS_INVERTER` to 0 in `board/board_pins.h`.

When the link is lost the receiver stops sending channels, which triggers the
failsafe of the flight controller. Set up and test that failsafe.

## Update over the air

Official ELRS receivers update over WiFi. This board has no WiFi, so the update
travels over the ELRS link itself, through an unmodified transmitter. The first
flash has to be over SWD.

**With an EdgeTX radio**

1. Copy `tools/edgetx/ctmupd.lua` and your `elrs-rx-mk22_ota.bin`, renamed to
   `ctm_rx.bin`, to `/SCRIPTS/TOOLS/` on the SD card.
2. Connect to the receiver, disarm, keep both close together.
3. Start *CTM RX update* from the Tools page.

**With a computer,** if the USB port of your transmitter module accepts CRSF:

    python tools/usb_update.py COM5 elrs-rx-mk22_ota.bin

An update takes about 3 minutes at 100 Hz and 6 minutes at 50 Hz. The receiver stores
the new firmware next to the running one, checks it, restarts and installs it. If the
power fails during the installation, it starts again at the next power-on. There is no
way back from a firmware that installs correctly but does not work; flash over SWD in
that case.

## Where things are

| Folder | Contents |
|---|---|
| `config/` | what you may want to change: user settings, version, flash layout |
| `board/` | pins and LEDs, the only place with board-specific wiring |
| `boot/` | the first 16 KB: installs updates, starts the application |
| `source/elrs/` | ELRS protocol: packets, hopping, checksums, data transfer |
| `source/link/` | connection logic: search, timing, telemetry, binding |
| `source/crsf/` | CRSF frames, routing, the pages in the radio's ELRS script |
| `source/fc/` | the flight controller port |
| `source/ec/` | the link to the EC, DRL's Dan protocol, LEDs and pilot mode |
| `source/vtx/` | VTX control and where its commands come from |
| `source/drivers/` | SX1262 and MK22 hardware |
| `source/storage/`, `source/update/` | settings, over-the-air updates |
| `source/receiver_app.c` | connects all of the above |
| `tests/` | tests that run on a computer |

Not implemented: antenna diversity, Gemini, MAVLink, PWM outputs.

## Tests

    make test                                  # needs only gcc
    make -C tests ELRS=<ExpressLRS clone>      # compares with the original code
    make -C tests uploaders                    # needs: pip install lupa
    make -C tests vtx-script                   # needs: pip install lupa
    make -C tests emulator ELRS=<clone>        # needs: pip install unicorn; run `make` first

## Licence

GPL-3.0, like ExpressLRS, see [`LICENSE`](../LICENSE). `device/` is from NXP (BSD-3-Clause),
`CMSIS/` from Arm (Apache-2.0).
