# Building and changing the firmware

To only flash the receiver, see [Install](INSTALL.md).

Firmware that turns the receiver board (NXP MK22FN512CAP12 + Semtech SX1262) into
an ExpressLRS 4.x receiver. It speaks CRSF or SBUS to the flight controller and can
be updated over the radio link.

The official ELRS code only runs on ESP chips, so this is a rewrite for this chip that follows
the ExpressLRS source code. It is not an official ExpressLRS release.

**Status:** works on a real board with an ELRS 4.x transmitter at 100 Hz, sending SBUS to the
flight controller. An update over the air from an EdgeTX radio also works on the real board, in 6.5 minutes.
The other rates and CRSF have only been tested on an emulated chip with a simulated transmitter. Test on the bench, without propellers, first.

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

`firmware/` holds the current version. After a change, raise the
number in `config/firmware_version.h`, build, and run `python tools/release.py Debug`
(or `Release`, or nothing after `make`) to add your build,
delete the old file, and rename the one that ends in `over-the-air-only.bin` to `ctm_rx.bin`.

| Version | What changed |
|---|---|
| 1.4.0 | Only DRL's built-in LED colors, because custom ones could take too much power. The VTX stays off after a power cycle. One on/off button each for the VTX and the LEDs, and the pilots are on the LED page. |
| 1.3.2 | Only takes LED numbers that the LED controller knows, and never one that keeps the LEDs dark. |
| 1.3.1 | The pilots, LEDs off and the brightness send only the custom color. 1.3.0 used slot 1, which the LED controller refuses. |
| 1.3.0 | VTX off stops the synthesizer, which works on the real drone, and a second OFF cuts the power of the VTX. Pilots with their LED colors, by season, and LEDs off. |

Only the current version is kept here. Older ones are in the git history.

Never flash a file named `_ota.bin`, `over-the-air-only.bin` or `ctm_rx.bin` over SWD. It is only for updates over the air and
does not start from address 0.

If pyOCD says *No cores were discovered*, *secure state* or *mass erase failed*, the chip
probably keeps resetting. This erases everything, the binding included, and flashes again:

    pyocd flash -t k22f -f 1M -M attach --script tools/recover_swd.py firmware/elrs-rx-mk22-v1.4.0.hex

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

1. Copy `tools/edgetx/pitstop.lua` and your `elrs-rx-mk22_ota.bin`, renamed to
   `ctm_rx.bin`, to `/SCRIPTS/TOOLS/` on the SD card.
2. Connect to the receiver, disarm, keep both close together.
3. Start *DRL OTA Pit Stop* from the Tools page, and press ENTER.

**With a computer,** if the USB port of your transmitter module accepts CRSF:

    python tools/usb_update.py COM5 elrs-rx-mk22_ota.bin

An update takes about 6 minutes at 100 Hz with *Telem Ratio* at 1:2, and longer with a slower ratio or rate. The receiver stores
the new firmware next to the running one, checks it, restarts and installs it. If the
power fails during the installation, it starts again at the next power-on. There is no
way back from a firmware that installs correctly but does not work; flash over SWD in
that case.

## Change the channels or the limits

Edit [`config/vtx_channels.h`](../config/vtx_channels.h) and [`config/user_config.h`](../config/user_config.h), and the top of [`racedeck.lua`](../tools/edgetx/racedeck.lua).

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
    make -C tests uploaders                    # needs: pip install lupa pillow
    make -C tests race-deck                   # needs: pip install lupa
    make -C tests emulator ELRS=<clone>        # needs: pip install unicorn; run `make` first

## DRL Pit Crew

The program for the computer is in `tools/drl_app/`, in Go and without other libraries. Its window is a page that it serves to the same computer only, and shows with Edge or Chrome.

| Part | What it does |
|---|---|
| `radio/` | finds the radio's SD card, copies the package, and deletes older versions |
| `rxflash/` | talks to the debug probe, backs up and flashes the receiver |
| `main.go`, `*_job.go`, `page.html` | the window |

Build it for a release with `python tools/drl_app/build.py radio-sd-card.zip 1.4.0`, which also runs the tests. The zip and the newest `.hex` of `firmware/` are built in, for computers without internet.

**For each release on GitHub**, attach `radio-sd-card.zip`, `elrs-rx-mk22-vX.Y.Z.hex` and `DRL-Pit-Crew-windows.exe` under these names. Programs that people have already then find the new release by themselves, as long as its tag has a higher number, such as `v1.5.0`. For the first release with the program, also update the download table in the [README](../README.md) and step 1 of [Install](INSTALL.md#1-open-drl-pit-crew).

To see all the screens without hardware, run it with `-simulate drl` (or `reborn`, `locked`, `unknown`, `"no chip"`) and `-look-in <folder>`, where each folder inside stands for an SD card.

## Licence

GPL-3.0, like ExpressLRS, see [`LICENSE`](../LICENSE). `device/` is from NXP (BSD-3-Clause),
`CMSIS/` from Arm (Apache-2.0).
