/*
 * The settings you are most likely to change. Edit, rebuild, flash.
 *
 * Everything here is only a default. Binding, the FC protocol, the telemetry
 * power and the model id can also be changed from the radio's ELRS Lua script,
 * and those changes are remembered in flash.
 */
#ifndef USER_CONFIG_H
#define USER_CONFIG_H

/*
 * ELRS binding phrase. Must be the phrase your TX module was built with.
 * Leave it empty ("") to bind the traditional way instead: power the receiver
 * on and off three times, then press "Bind" in the radio's ELRS Lua script.
 */
#define USER_BINDING_PHRASE ""

/*
 * Regulatory domain. It must match the domain of the TX module.
 *   RF_DOMAIN_FCC915  903.5 - 926.9 MHz, 40 channels (USA, Canada)
 *   RF_DOMAIN_AU915   915.5 - 926.9 MHz, 20 channels (Australia, NZ)
 */
#define USER_RF_DOMAIN RF_DOMAIN_FCC915

/*
 * Protocol on the flight controller port.
 *   FC_PROTOCOL_CRSF           CRSF 420000 baud with telemetry (recommended if the FC supports it)
 *   FC_PROTOCOL_INVERTED_CRSF  the same with the opposite signal polarity
 *   FC_PROTOCOL_SBUS           standard (inverted) SBUS, no telemetry
 *   FC_PROTOCOL_INVERTED_SBUS  SBUS with the opposite signal polarity
 *
 * A new value here replaces the stored one once, when it is flashed.
 */
#define USER_FC_PROTOCOL FC_PROTOCOL_SBUS

/* Power of the telemetry the receiver sends back: 10, 14, 17, 20 or 22 dBm. */
#define USER_TELEMETRY_POWER_DBM 14

/*
 * The link to the EC on the flight controller board ("Dan" protocol). It works with the SBUS
 * settings above; with CRSF the same UART listens to the flight controller instead.
 * The channel is the race channel that the EC is told, 1 to 8. It has nothing to do with the
 * video channel.
 */
#define USER_EC_LINK_ENABLED 1
#define USER_EC_CHANNEL 1

/* Video frequencies that the receiver accepts, in MHz. The named channels are in vtx_channels.h. */
#define USER_VTX_MIN_MHZ 5645
#define USER_VTX_MAX_MHZ 5945

/*
 * Highest VTX power level that can be selected, 1 to 4. The VTX comes with level 3. Level 4 is
 * more than DRL used, so measure the heat and the output before you allow it.
 */
#define USER_VTX_MAX_POWER_LEVEL 3

/*
 * Video channel by a switch: the radio channel to watch (6 to 12, or 0 for none) and one video
 * channel per position, 2 to 8 of them, from the lowest value of the radio channel to the highest.
 * Only moving the switch while connected and disarmed changes the video channel. An unused radio
 * channel never moves, so this does nothing until you assign a switch to it.
 */
#define USER_VTX_SWITCH_CHANNEL 12
#define USER_VTX_SWITCH_MHZ {5658, 5695, 5760, 5800, 5880, 5917} /* R1 R2 F2 F4 R7 R8 */

/*
 * Which of the LED controller's numbered colors the pilots and "LEDs off" of the radio's script
 * overwrite. The others stay as DRL made them.
 */
#define USER_LED_LOOK_COLOR 1

/* Name shown in the "Other Devices" page of the radio's ELRS Lua script. */
#define USER_DEVICE_NAME "CTM 915 RX"

#endif
