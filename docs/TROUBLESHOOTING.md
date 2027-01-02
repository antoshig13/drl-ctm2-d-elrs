# If something does not work

[Back to the start page](../README.md)

| LED | Meaning |
| --- | --- |
| Blue, flashing fast | Waiting to bind |
| Green, blinking | Searching for the transmitter |
| Green, steady | Connected |
| Orange, flashing | Receiving an update |
| Red, steady | The radio chip was not found |

| Problem | Try this |
|---|---|
| DRL Pit Crew doesn't find the probe | Unplug it and plug it in again. An ST-Link needs ST's driver, a J-Link needs SEGGER's software |
| DRL Pit Crew says *No answer yet* | Plug in the drone's battery, then check SWDIO, SWCLK and GND |
| DRL Pit Crew doesn't find the radio | Choose **USB Storage (SD)** on the radio's screen. Some USB cables only charge, so try another one |
| It won't bind | Run the command below, press **Bind** while it counts, and read the `RESULT` line at the end |
| Bound, but the green LED keeps blinking | Set the packet rate to 100Hz |
| The script stays at *Reading the VTX* | Set **Telem Ratio** to anything but Off. The bottom line of the script says where the connection ends |
| The script still looks like the old version | Connect the radio to DRL Pit Crew, which deletes the old version. By hand: delete `racedeck.luac` in `/SCRIPTS/TOOLS/` on the SD card |
| *The VTX does not answer* | Check that the LED of the VTX is on |
| *No answer. Does the receiver have firmware 1.4.0?* | Flash the current firmware |
| *The EC does not answer* | The receiver has to be set to SBUS, and the battery plugged in |
| *Refused: disarm first* or *Armed: no changes* | Disarm. If the drone is disarmed, something else is on channel 5, which has to be [the arm switch](INSTALL.md#first-put-the-arm-switch-on-channel-5-aux1) |
| Video changes are accepted while armed | **Don't fly.** The arm switch is [not on channel 5](INSTALL.md#first-put-the-arm-switch-on-channel-5-aux1) |
| The EC reports `VBAT FAULT`, `OSD COM FAIL` or `CAM NO CON` | Unplug everything, then plug in the battery **before** the EC's USB cable |

The command needs a debug probe, and [pyOCD and this project](MANUAL_INSTALL.md#what-you-need) on the computer:

```
pyocd commander -t k22f -M attach --script tools/read_diagnostics.py -c receiver
```
