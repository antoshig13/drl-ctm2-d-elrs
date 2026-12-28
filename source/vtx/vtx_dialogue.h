/*
 * What to say to the VTX and what its answers mean. The commands were read from its
 * original firmware, DRL_FA_VTX_REV3. A setup is sent in the order of the steps below.
 */
#ifndef VTX_VTX_DIALOGUE_H
#define VTX_VTX_DIALOGUE_H

#include <stdbool.h>
#include <stdint.h>

#include "vtx/vtx_control.h"

#define VTX_COMMAND_CAPACITY 40U

typedef enum
{
    VTX_STEP_SET_POWER,
    VTX_STEP_READ_POWER,
    VTX_STEP_LEARN_SYNTHESIZER,
    VTX_STEP_SET_SYNTHESIZER,
    VTX_STEP_READ_SYNTHESIZER,
    VTX_STEP_SET_OUTPUT,
    VTX_STEP_READ_OUTPUT,
    VTX_STEP_SET_FREQUENCY,
    VTX_STEP_SET_TYPE,
    VTX_STEP_READ_TYPE,
    VTX_STEP_CLEAR_SWITCHES,
    VTX_STEP_READ_LOCK,
    VTX_STEP_READ_PINS,
    VTX_STEP_READ_CHANNEL,
    VTX_STEP_DONE,
} vtx_step_t;

typedef enum
{
    VTX_ANSWER_NONE, /* not an answer to this step */
    VTX_ANSWER_GOOD,
    VTX_ANSWER_BAD,
    VTX_ANSWER_NOT_YET, /* may become good, ask again */
} vtx_answer_t;

typedef struct
{
    char text[VTX_COMMAND_CAPACITY];
    uint8_t length;
} vtx_command_t;

typedef struct
{
    bool is_transmitting; /* the state of its transmit switches */
    uint8_t channel;      /* 0 to 15, which it uses until it gets a frequency */
} vtx_pins_t;

/* What the VTX has said about itself. Some commands need it. */
typedef struct
{
    vtx_pins_t pins;
    uint32_t synthesizer_control; /* register 4 of the synthesizer, once it was learned */
} vtx_facts_t;

/* The first step from the given one on that this setup needs. */
vtx_step_t vtx_dialogue_next_step(vtx_step_t step, const vtx_setup_t *setup);

vtx_command_t vtx_dialogue_command(vtx_step_t step, const vtx_setup_t *setup, const vtx_facts_t *facts);

/* The VTX carries out one of the commands without a word. */
bool vtx_dialogue_has_answer(vtx_step_t step);

/* The line comes without its end. */
vtx_answer_t vtx_dialogue_judge(vtx_step_t step, const vtx_setup_t *setup, const vtx_facts_t *facts, const char *line);

/* These read the answers to VTX_STEP_READ_PINS, _LEARN_SYNTHESIZER and _READ_CHANNEL. False when the line is something else. */
bool vtx_dialogue_read_pins(const char *line, vtx_pins_t *pins);
bool vtx_dialogue_read_synthesizer(const char *line, uint32_t *control);
bool vtx_dialogue_read_channel(const char *line, uint16_t *frequency_mhz);

/* Whether the line is the greeting that the VTX sends when it has started. */
bool vtx_dialogue_is_greeting(const char *line);

#endif
