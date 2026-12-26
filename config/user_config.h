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

/* Name shown in the "Other Devices" page of the radio's ELRS Lua script. */
#define USER_DEVICE_NAME "CTM 915 RX"

#endif
