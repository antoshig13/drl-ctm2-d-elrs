# DRL Race Deck: video, LEDs and pilots

[Back to the start page](../README.md)

The script on your radio. [Install](INSTALL.md) puts it there.

- [Change channel, power, and on or off](#change-channel-power-and-on-or-off)
- [Choose your pilot and change the LEDs](#choose-your-pilot-and-change-the-leds)
- [Add a season or a pilot](#add-a-season-or-a-pilot)
- [Pattern guide](#pattern-guide)

## Change channel, power, and on or off

Switch the drone and the radio on, wait for the steady green LED, and open **SYS > Tools > DRL Race Deck** on the radio. After a few seconds, the top line shows the current frequency of the VTX.

**Disarm first.** While the drone is armed, every change is refused.

<p align="center"><img src="images/vtx-table.png" alt="DRL Race Deck with the channel table, P1 to P3, and the VTX button" width="480"></p>

| To | Do this |
|---|---|
| choose a channel | Tap it, or turn to it with the wheel and press. **PAGE** jumps to the next row |
| type a frequency | **Type MHz**, enter 5645 to 5945, then **OK** |
| change the power | **P1** is the lowest, **P3** is DRL's level |
| switch the video off or on | Press the **VTX** button. It shows the state, and green means on. To switch it off, press again within 5 seconds |
| choose a pilot, change the LEDs | **[LEDs](#choose-your-pilot-and-change-the-leds)** |
| leave | **RTN** |

> ⚠️ Fit the antenna of the VTX before you power the drone, and don't let the VTX run hot on the bench. Check which frequencies you may use where you fly. Many of the channels are outside the licence-free 5725 to 5875 MHz.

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

**Optional, a switch for six channels:** in the radio's **Mixes**, assign a 6-position switch to **channel 12**. Its positions are R1, R2, F2, F4, R7 and R8.

**Without a radio:** the receiver's debug console (3.3 V, 115200 baud, PTC4 out, PTC3 in) takes `vtx R1`, `vtx 5800`, `vtx power 1`, `vtx off`, `vtx on` and `help`.

## Choose your pilot and change the LEDs

Press **LEDs**, choose a season and a pilot, and the drone's LEDs get the pilot's color. Changes are refused while the drone is armed, like all others.

<p align="center">
<img src="images/led-page.png" alt="The LED page with the seasons on the left and the buttons on the right" width="400">
<img src="images/pilot-page.png" alt="A season: the drone in the pilot's colors on the left, the pilots on the right" width="400">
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

<p align="center"><img src="images/color-page.png" alt="A drone from above in the chosen colors, and all 71 colors in a grid" width="480"></p>

Turn the wheel or tap a field, and the drone on the screen shows the colors and the pattern. Its patterns are slower than the real ones. Press the wheel, tap the field again, or press **Set color** to send it. The button and the field turn green when the drone has it.

The drone keeps the color, or that the LEDs are off, after a power cycle.

The drone's EC confirms that it took a command, but the LEDs themselves never answer. If they did not change, press again.

## Add a season or a pilot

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

## Pattern guide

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

<p align="center"><img src="images/patterns.png" alt="All 71 patterns with their numbers and names, each as a drone from above" width="840"></p>

**Pilot mode** is on or off, not a number per pilot, and it does not choose a pattern. With it on, the EC takes "armed" from Betaflight, hides its start-up warnings, and goes to the next LED color each time **channel 6** goes up while the drone is disarmed. [More about it](VTX_AND_EC.md#leds-and-pilot-mode).
