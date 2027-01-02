# DRL Racer4 Reborn

Fly the **DRL Racer4** drone with your own ExpressLRS (ELRS) transmitter, and change its video channel and LEDs from your radio.

## Download

| What | Where |
|---|---|
| **DRL Pit Crew**, the app for Windows that installs everything | **Comes with the next release.** Release 1.4.0 does not have it yet |
| Firmware and scripts, to [install by hand](docs/MANUAL_INSTALL.md) on Windows, Mac or Linux | **[Latest release](https://github.com/antoshig13/drl-ctm2-d-elrs/releases/latest)** |

The source code of the app is in [`tools/drl_app`](tools/drl_app).

<p align="center"><img src="docs/images/pit-crew.png" alt="DRL Pit Crew has found the receiver and offers to back up and flash it" width="560"></p>

## Get started

> [!CAUTION]
> Take the propellers off. Put the **arm switch on channel 5 (AUX1)**, and nothing else there. [Why this matters](docs/INSTALL.md#first-put-the-arm-switch-on-channel-5-aux1)

1. Open DRL Pit Crew.
2. **Receiver:** connect it with a debug probe, and press **Back up and flash**.
3. **Radio:** connect it over USB, and choose **USB Storage (SD)** on its screen.
4. Bind, set up Betaflight, and test.

**[Full instructions, and what you need](docs/INSTALL.md)**

The app has only been tested with simulated devices so far. The steps by hand have been used on a real drone.

## Guides

| I want to | Page |
|---|---|
| install or update | [Install and update](docs/INSTALL.md) |
| change the video channel, the LEDs or the pilot | [DRL Race Deck](docs/RACE_DECK.md) |
| add my own pilots | [Add a season or a pilot](docs/RACE_DECK.md#add-a-season-or-a-pilot) |
| fix a problem | [If something does not work](docs/TROUBLESHOOTING.md) |
| know how the drone and this firmware work | [How it works](docs/HOW_IT_WORKS.md), [DRL's original system](docs/ORIGINAL_SYSTEM.md), [video and EC link](docs/VTX_AND_EC.md) |
| build or change the code | [Development](docs/DEVELOPMENT.md) |

[Watch the demo on YouTube](https://youtube.com/shorts/cYCLn4EP-Qk)

**This is an unofficial community project.** It is not made by, or affiliated with, the Drone Racing League (DRL) or ExpressLRS. It has been developed on one drone so far. Use it at your own risk.

## Licence and source code

This firmware is free software under the **GPL-3.0**, like [ExpressLRS](https://github.com/ExpressLRS/ExpressLRS), whose code it follows. It comes without any warranty. If you pass it on, include the licence and the source code. Both are in this repository. `device/` is from NXP (BSD-3-Clause) and `CMSIS/` is from Arm (Apache-2.0). DRL's original firmware is not included.
