/*
 * Controls the DRL frequency agile video transmitter over its text console on UART2.
 *
 * A change goes out as a few commands, each of which has to be acknowledged. Then the
 * VTX is asked for its lock and for its transmit switches, and only their answers make a
 * change count as confirmed. Nothing here waits.
 *
 * The VTX is never told to store anything, because a wrong value there would outlast a
 * power cycle. So it forgets everything when it restarts, and the receiver sends it again.
 */
#ifndef VTX_VTX_CONTROL_H
#define VTX_VTX_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#define VTX_FREQUENCY_UNKNOWN 0U /* in a setup: the VTX uses the channel that its own pins select */
#define VTX_POWER_UNCHANGED 0U   /* the VTX uses the power it has stored, which is level 3 */

/*
 * Power levels 1 to 4 are the output of the synthesizer chip in steps of 3 dB, from
 * -4 to +5 dBm. The power at the antenna has not been measured.
 */
#define VTX_HIGHEST_POWER_LEVEL 4U

typedef struct
{
    uint16_t frequency_mhz;
    uint8_t power_level;
    bool is_on;
} vtx_setup_t;

typedef struct
{
    bool has_frequency;
    bool has_power;
    bool has_on;
    vtx_setup_t values;
    bool cuts_power; /* instead of everything else, see vtx_control_request() */
} vtx_change_t;

/* The numbers are part of the protocol with the radio's script. */
typedef enum
{
    VTX_RESULT_OK = 0,
    VTX_RESULT_ARMED = 1,
    VTX_RESULT_OUT_OF_RANGE = 2,
    VTX_RESULT_NO_ANSWER = 3,
    VTX_RESULT_REFUSED = 4,       /* the VTX answered NAK or read back something else */
    VTX_RESULT_NOT_CONFIRMED = 5, /* no lock, or its transmit switches are in the wrong position */
    VTX_RESULT_NO_FREQUENCY = 6,  /* the power only applies together with a frequency */
    VTX_RESULT_POWER_CUT = 7,     /* its power is cut, so switch it on first */
} vtx_result_t;

typedef struct
{
    bool is_busy;
    bool is_answering;
    bool is_confirmed; /* the VTX has confirmed everything in setup */
    bool is_power_cut;
    bool is_transmitting; /* the state of its transmit switches when last asked */
    vtx_setup_t setup;
    uint16_t frequency_mhz; /* on which the VTX is, also when it chose that by itself */
    vtx_result_t result; /* of the last change that was asked for */
} vtx_status_t;

/* The setup is sent as soon as the VTX answers. */
void vtx_control_init(const vtx_setup_t *setup, uint32_t now_ms);

/*
 * Asks for a change. It is refused while armed, so that nobody loses the picture in
 * flight. OK only means that it was accepted; watch the status for the outcome.
 *
 * Off stops the synthesizer, and the VTX keeps listening. Cutting its power is the harder way,
 * with the line that DRL's firmware used for it. Then the VTX hears nothing until it is
 * switched on, and the OSD chip may lose its power too.
 */
vtx_result_t vtx_control_request(const vtx_change_t *change, bool is_armed);

/* Call about once per millisecond. */
void vtx_control_poll(bool is_armed, uint32_t now_ms);

vtx_status_t vtx_control_status(void);

/* True once after a requested change was confirmed. */
bool vtx_control_take_confirmed_change(vtx_setup_t *setup);

#endif
