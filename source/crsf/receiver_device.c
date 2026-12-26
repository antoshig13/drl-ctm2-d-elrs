#include "crsf/receiver_device.h"

#include <string.h>

#include "config/firmware_version.h"
#include "config/user_config.h"
#include "crsf/crsf_frame.h"

/* ------------------------------------------------------- parameter tables */

typedef enum
{
    FIELD_SELECTION = 9,
    FIELD_FOLDER = 11,
    FIELD_INFO = 12,
    FIELD_COMMAND = 13,
} field_type_t;

typedef enum
{
    COMMAND_IDLE = 0,
    COMMAND_CLICK = 1,
    COMMAND_EXECUTING = 2,
    COMMAND_CONFIRMED = 4,
    COMMAND_QUERY = 6,
} command_step_t;

typedef struct
{
    const char *name;
    field_type_t type;
    const char *text; /* the options of a selection, the value of an info field */
    const char *unit;
    uint8_t (*get_selection)(void);
    void (*set_selection)(uint8_t selection);
} parameter_t;

static uint8_t get_protocol_selection(void);
static void set_protocol_selection(uint8_t selection);
static uint8_t get_power_selection(void);
static void set_power_selection(uint8_t selection);

/* The index in this table is the parameter id minus one; id 0 is the root folder. */
static const parameter_t PARAMETERS[] = {
    {"Protocol", FIELD_SELECTION, "CRSF;Inverted CRSF;SBUS;Inverted SBUS", "", get_protocol_selection,
     set_protocol_selection},
    {"Tlm Power", FIELD_SELECTION, "10;25;50;100;160", "mW", get_power_selection, set_power_selection},
    {"Enter Bind Mode", FIELD_COMMAND, "", "", NULL, NULL},
    {"Rates (Hz)", FIELD_INFO, "25 50 100 200F 250", "", NULL, NULL},
    {"Firmware", FIELD_INFO, FIRMWARE_VERSION_TEXT, "", NULL, NULL},
};

#define PARAMETER_COUNT (sizeof(PARAMETERS) / sizeof(PARAMETERS[0]))
#define ROOT_FOLDER_ID 0U
#define END_OF_FOLDER 0xFFU

/* Powers offered by "Tlm Power", in the order of its options. */
static const int8_t POWER_OPTIONS_DBM[] = {10, 14, 17, 20, 22};
#define POWER_OPTION_COUNT (sizeof(POWER_OPTIONS_DBM) / sizeof(POWER_OPTIONS_DBM[0]))

static const device_actions_t *device_actions;

static uint8_t get_protocol_selection(void)
{
    return device_actions->get_state().fc_protocol;
}

static void set_protocol_selection(uint8_t selection)
{
    device_actions->set_fc_protocol(selection);
}

static uint8_t get_power_selection(void)
{
    const int8_t power_dbm = device_actions->get_state().telemetry_power_dbm;
    uint8_t selection = 0;

    while (selection < POWER_OPTION_COUNT - 1U && POWER_OPTIONS_DBM[selection] < power_dbm)
    {
        selection++;
    }
    return selection;
}

static void set_power_selection(uint8_t selection)
{
    device_actions->set_telemetry_power(POWER_OPTIONS_DBM[selection]);
}

/* ------------------------------------------------- writing parameter entries */

/* Large enough for the longest entry: the header, a name, all options and the numbers. */
#define ENTRY_CAPACITY 128U
#define CHUNK_HEADER_SIZE 2U /* parameter id and number of chunks that follow */
#define CHUNK_CAPACITY (CRSF_MAX_EXTENDED_PAYLOAD - CHUNK_HEADER_SIZE)
#define COMMAND_POLL_INTERVAL_10MS 200U

typedef struct
{
    uint8_t bytes[ENTRY_CAPACITY];
    uint8_t length;
} entry_t;

static void append_byte(entry_t *entry, uint8_t byte)
{
    if (entry->length < ENTRY_CAPACITY)
    {
        entry->bytes[entry->length++] = byte;
    }
}

static void append_text(entry_t *entry, const char *text)
{
    do
    {
        append_byte(entry, (uint8_t)*text);
    } while (*text++ != '\0');
}

static uint8_t last_option(const char *options)
{
    uint8_t separators = 0;

    for (; *options != '\0'; options++)
    {
        separators += *options == ';' ? 1U : 0U;
    }
    return separators;
}

static void append_selection(entry_t *entry, const parameter_t *parameter)
{
    append_text(entry, parameter->text);
    append_byte(entry, parameter->get_selection());
    append_byte(entry, 0); /* minimum */
    append_byte(entry, last_option(parameter->text));
    append_byte(entry, 0); /* default */
    append_text(entry, parameter->unit);
}

static void append_command(entry_t *entry, command_step_t step, const char *info)
{
    append_byte(entry, (uint8_t)step);
    append_byte(entry, COMMAND_POLL_INTERVAL_10MS);
    append_text(entry, info);
}

static entry_t make_root_folder_entry(void)
{
    entry_t entry = {.length = 0};

    append_byte(&entry, ROOT_FOLDER_ID);
    append_byte(&entry, FIELD_FOLDER);
    append_text(&entry, "");
    for (uint8_t id = 1; id <= PARAMETER_COUNT; id++)
    {
        append_byte(&entry, id);
    }
    append_byte(&entry, END_OF_FOLDER);
    return entry;
}

static entry_t make_parameter_entry(const parameter_t *parameter, command_step_t step, const char *info)
{
    entry_t entry = {.length = 0};

    append_byte(&entry, ROOT_FOLDER_ID);
    append_byte(&entry, (uint8_t)parameter->type);
    append_text(&entry, parameter->name);
    switch (parameter->type)
    {
    case FIELD_SELECTION:
        append_selection(&entry, parameter);
        break;
    case FIELD_COMMAND:
        append_command(&entry, step, info);
        break;
    default:
        append_text(&entry, parameter->text);
        break;
    }
    return entry;
}

static void send_entry_chunk(const entry_t *entry, uint8_t id, uint8_t chunk, uint8_t destination, crsf_send_t reply)
{
    const uint8_t chunk_count = (uint8_t)((entry->length + CHUNK_CAPACITY - 1U) / CHUNK_CAPACITY);
    uint8_t payload[CRSF_MAX_EXTENDED_PAYLOAD];
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    if (chunk >= chunk_count)
    {
        return;
    }

    const uint8_t offset = (uint8_t)(chunk * CHUNK_CAPACITY);
    const uint8_t remaining = entry->length - offset;
    const uint8_t length = remaining < CHUNK_CAPACITY ? remaining : CHUNK_CAPACITY;

    payload[0] = id;
    payload[1] = chunk_count - chunk - 1U;
    memcpy(&payload[CHUNK_HEADER_SIZE], &entry->bytes[offset], length);
    crsf_frame_build_extended(frame, CRSF_TYPE_PARAMETER_ENTRY, destination, CRSF_ADDRESS_RECEIVER, payload,
                              length + CHUNK_HEADER_SIZE);
    reply(frame);
}

/* --------------------------------------------------------- device requests */

static void write_u32_be(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

static void send_device_info(uint8_t destination, crsf_send_t reply)
{
    static const char NAME[] = USER_DEVICE_NAME;
    static const uint32_t ELRS_SERIAL_NUMBER = 0x454C5253U; /* "ELRS", which the Lua script looks for */
    enum
    {
        NUMBERS_LENGTH = 14
    };
    uint8_t payload[sizeof(NAME) + NUMBERS_LENGTH];
    uint8_t frame[CRSF_MAX_FRAME_SIZE];
    uint8_t *numbers = &payload[sizeof(NAME)];

    _Static_assert(sizeof(payload) <= CRSF_MAX_EXTENDED_PAYLOAD, "USER_DEVICE_NAME is too long");
    memcpy(payload, NAME, sizeof(NAME));
    write_u32_be(&numbers[0], ELRS_SERIAL_NUMBER);
    write_u32_be(&numbers[4], 0); /* hardware version */
    write_u32_be(&numbers[8], ELRS_COMPATIBLE_VERSION_NUMBER);
    numbers[12] = PARAMETER_COUNT;
    numbers[13] = 0; /* parameter protocol version */
    crsf_frame_build_extended(frame, CRSF_TYPE_DEVICE_INFO, destination, CRSF_ADDRESS_RECEIVER, payload,
                              sizeof(payload));
    reply(frame);
}

static const parameter_t *find_parameter(uint8_t id)
{
    return id >= 1U && id <= PARAMETER_COUNT ? &PARAMETERS[id - 1U] : NULL;
}

static void handle_parameter_read(uint8_t id, uint8_t chunk, uint8_t destination, crsf_send_t reply)
{
    const parameter_t *parameter = find_parameter(id);

    if (id == ROOT_FOLDER_ID)
    {
        const entry_t entry = make_root_folder_entry();
        send_entry_chunk(&entry, id, chunk, destination, reply);
    }
    else if (parameter != NULL)
    {
        const entry_t entry = make_parameter_entry(parameter, COMMAND_IDLE, "");
        send_entry_chunk(&entry, id, chunk, destination, reply);
    }
}

/* The only command is "Enter Bind Mode". It starts when the radio asks for progress. */
static void handle_command_write(const parameter_t *parameter, uint8_t id, uint8_t step, uint8_t destination,
                                 crsf_send_t reply)
{
    const bool is_starting = step == COMMAND_CLICK || step == COMMAND_CONFIRMED;
    const entry_t entry = make_parameter_entry(parameter, is_starting ? COMMAND_EXECUTING : COMMAND_IDLE,
                                               is_starting ? "Entering..." : "");

    send_entry_chunk(&entry, id, 0, destination, reply);
    if (step == COMMAND_QUERY)
    {
        device_actions->start_binding();
    }
}

static void handle_parameter_write(uint8_t id, uint8_t value, uint8_t destination, crsf_send_t reply)
{
    const parameter_t *parameter = find_parameter(id);

    if (parameter == NULL)
    {
        return;
    }
    if (parameter->type == FIELD_SELECTION && value <= last_option(parameter->text))
    {
        parameter->set_selection(value);
    }
    else if (parameter->type == FIELD_COMMAND)
    {
        handle_command_write(parameter, id, value, destination, reply);
    }
}

/* ----------------------------------------------------- configuration commands */

#define COMMAND_RECEIVER 0x10U
#define COMMAND_RECEIVER_BIND 0x01U
#define SETUP_COMMAND_LENGTH 2U

#define MSP_HEADER 0x30U
#define MSP_HEADER_SIZE 3U /* header, payload size, function */
#define MSP_ELRS_CONFIG 0x2DU
#define MSP_CONFIG_UID 0x00U
#define MSP_CONFIG_BINDING_PHRASE 0x01U
#define MSP_CONFIG_MODEL_ID 0x0AU

static void handle_command(const uint8_t *payload, uint8_t length)
{
    if (length >= 2U && payload[0] == COMMAND_RECEIVER && payload[1] == COMMAND_RECEIVER_BIND)
    {
        device_actions->start_binding();
    }
}

static bool is_elrs_config(const uint8_t *payload, uint8_t length)
{
    return length > MSP_HEADER_SIZE && payload[2] == MSP_ELRS_CONFIG;
}

static uint8_t xor_checksum(const uint8_t *data, uint8_t length)
{
    uint8_t checksum = 0;

    for (uint8_t i = 0; i < length; i++)
    {
        checksum ^= data[i];
    }
    return checksum;
}

static void send_uid(uint8_t destination, crsf_send_t reply)
{
    const elrs_uid_t uid = device_actions->get_state().uid;
    uint8_t payload[MSP_HEADER_SIZE + 1U + UID_LENGTH + 1U];
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    payload[0] = MSP_HEADER;
    payload[1] = 1U + UID_LENGTH;
    payload[2] = MSP_ELRS_CONFIG;
    payload[3] = MSP_CONFIG_UID;
    memcpy(&payload[4], uid.bytes, UID_LENGTH);
    payload[4U + UID_LENGTH] = xor_checksum(&payload[1], 3U + UID_LENGTH);
    crsf_frame_build_extended(frame, CRSF_TYPE_MSP_RESPONSE, destination, CRSF_ADDRESS_RECEIVER, payload,
                              sizeof(payload));
    reply(frame);
}

static void set_uid_from_phrase(const uint8_t *phrase, uint8_t length)
{
    elrs_uid_t uid = {{0}};

    if (length > 0U) /* an empty phrase clears the binding */
    {
        uid = uid_from_binding_phrase((const char *)phrase, length);
    }
    device_actions->set_uid(&uid);
}

static void handle_config_write(const uint8_t *payload, uint8_t length)
{
    const uint8_t received = length - MSP_HEADER_SIZE - 1U;
    const uint8_t value_length = payload[1] - 1U; /* without the setting id */
    const uint8_t *value = &payload[MSP_HEADER_SIZE + 1U];

    if (payload[1] == 0U || value_length > received)
    {
        return;
    }

    switch (payload[MSP_HEADER_SIZE])
    {
    case MSP_CONFIG_UID:
        if (value_length >= UID_LENGTH)
        {
            elrs_uid_t uid;
            memcpy(uid.bytes, value, UID_LENGTH);
            device_actions->set_uid(&uid);
        }
        break;
    case MSP_CONFIG_BINDING_PHRASE:
        set_uid_from_phrase(value, value_length);
        break;
    case MSP_CONFIG_MODEL_ID:
        if (value_length >= 1U)
        {
            device_actions->set_model_id(value[0]);
        }
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------- public functions */

void receiver_device_init(const device_actions_t *actions)
{
    device_actions = actions;
}

void receiver_device_handle(const uint8_t *frame, crsf_send_t reply)
{
    const uint8_t origin = frame[CRSF_OFFSET_ORIGIN];
    const uint8_t *payload = &frame[CRSF_OFFSET_EXTENDED_PAYLOAD];
    const uint8_t length = crsf_frame_extended_payload_length(frame);

    switch (frame[CRSF_OFFSET_TYPE])
    {
    case CRSF_TYPE_DEVICE_PING:
        send_device_info(origin, reply);
        break;
    case CRSF_TYPE_PARAMETER_READ:
        if (length >= 2U)
        {
            handle_parameter_read(payload[0], payload[1], origin, reply);
        }
        break;
    case CRSF_TYPE_PARAMETER_WRITE:
        if (length >= 2U)
        {
            handle_parameter_write(payload[0], payload[1], origin, reply);
        }
        break;
    case CRSF_TYPE_COMMAND:
        handle_command(payload, length);
        break;
    case CRSF_TYPE_MSP_REQUEST:
        if (is_elrs_config(payload, length) && payload[MSP_HEADER_SIZE] == MSP_CONFIG_UID)
        {
            send_uid(origin, reply);
        }
        break;
    case CRSF_TYPE_MSP_WRITE:
        if (is_elrs_config(payload, length))
        {
            handle_config_write(payload, length);
        }
        break;
    default:
        break;
    }
}

static bool is_setup_command(const uint8_t *frame)
{
    return frame[0] == CRSF_ADDRESS_RECEIVER && frame[CRSF_OFFSET_TYPE] == CRSF_TYPE_COMMAND &&
           crsf_frame_size(frame) >= CRSF_FRAME_OVERHEAD + SETUP_COMMAND_LENGTH;
}

bool receiver_device_handle_setup_command(const uint8_t *frame)
{
    const uint8_t *command = &frame[CRSF_OFFSET_PAYLOAD];

    if (!is_setup_command(frame))
    {
        return false;
    }

    const bool has_argument = crsf_frame_size(frame) > CRSF_FRAME_OVERHEAD + SETUP_COMMAND_LENGTH;
    const bool is_bind = memcmp(command, "bd", SETUP_COMMAND_LENGTH) == 0;
    const bool is_model_id = memcmp(command, "mm", SETUP_COMMAND_LENGTH) == 0 && has_argument;
    const bool is_allowed = !device_actions->get_state().has_radio_link;

    if (is_bind && is_allowed)
    {
        device_actions->start_binding();
    }
    else if (is_model_id && is_allowed)
    {
        device_actions->set_model_id(command[SETUP_COMMAND_LENGTH]);
    }
    return is_bind || is_model_id;
}
