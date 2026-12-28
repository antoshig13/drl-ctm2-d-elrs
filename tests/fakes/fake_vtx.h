/*
 * The DRL video transmitter at the other end of UART2, as far as its firmware
 * (DRL_FA_VTX_REV3) has been understood. It has not been compared with a real one.
 */
#ifndef TESTS_FAKE_VTX_H
#define TESTS_FAKE_VTX_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    /* What the test may change. */
    bool is_connected;
    bool refuses_frequencies;
    bool never_locks;
    int answers_to_lose;

    /* What the test may look at. */
    unsigned frequency_mhz;
    unsigned stored_power_code;  /* waits for the next frequency */
    unsigned active_power_code;
    char unit_type[4];
    bool is_transmitting; /* its transmit switches */
    unsigned tune_count;
    unsigned command_count;
    unsigned transmitting_mhz; /* what goggles nearby receive. 0 only while the synthesizer is stopped */
    unsigned stored_synthesizer; /* register 6, waits for the next frequency */
    unsigned active_synthesizer;
    unsigned stored_control; /* register 4, the same */
    unsigned active_control;
} fake_vtx_t;

extern fake_vtx_t fake_vtx;

#define FAKE_VTX_PIN_CHANNEL 6U
#define FAKE_VTX_PIN_FREQUENCY 5665U

void fake_vtx_power_on(void);
void fake_vtx_run(uint32_t now_ms);
bool is_vtx_power_cut(void);

#endif
