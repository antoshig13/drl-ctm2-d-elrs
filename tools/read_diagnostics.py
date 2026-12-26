"""pyOCD script that shows what the running receiver hears. It changes nothing on the chip.

    pyocd commander -t k22f -M attach --script tools/read_diagnostics.py -c receiver

Press Bind on the radio while it runs.
"""
import struct
import time

from pyocd.core import exceptions

RAM_START, SEARCHED_RAM = 0x1FFF0000, 0x4000
MAGIC = b"DIAG" + b"CRX4"
DURATION_S = 40

# diagnostics_t in source/diagnostics.c
FIELDS = (
    "magic_1 magic_2 version reset_cause uptime_ms has_crystal is_crystal_ticking has_radio radio_errors "
    "rssi strongest_rssi preambles link_state is_binding rate_index "
    "packets valid_packets bind_packets sync_packets telemetry_packets lost_connections clock_error_ppm last_rssi last_packet "
    "interrupts_seen handled_events polled_events radio_settings radio_status "
    "pins_a pins_b pins_c pins_d pins_e sent_packets telemetry_ratio uplink_quality reference_clock"
).split()
LAYOUT = "<9I2i4I6I2i8s14I"
RATES = ("250 Hz", "200 Hz Full", "100 Hz", "50 Hz", "25 Hz")
STATES = ("searching", "syncing", "CONNECTED")
REFERENCE_CLOCK_STATES = ("not found", "searching", "found, used to correct the internal clock")
RESET_CAUSES = {
    0x0001: "wake-up", 0x0002: "low voltage", 0x0004: "loss of clock", 0x0008: "loss of lock",
    0x0020: "watchdog", 0x0040: "reset pin", 0x0080: "power on",
    0x0200: "crash", 0x0400: "software", 0x0800: "debugger",
}
STRONG_SIGNAL_DBM = -70


def find_diagnostics(memory):
    ram = bytes(memory.read_memory_block8(RAM_START, SEARCHED_RAM))
    offset = ram.find(MAGIC)
    if offset < 0:
        raise exceptions.TargetError("no diagnostics found: is firmware 1.0.6 or later running?")
    return RAM_START + offset


def read_diagnostics(memory, address):
    values = struct.unpack(LAYOUT, bytes(memory.read_memory_block8(address, struct.calcsize(LAYOUT))))
    return dict(zip(FIELDS, values))


def describe_reset(cause):
    return ", ".join(name for bit, name in RESET_CAUSES.items() if cause & bit) or f"0x{cause:04X}"


def describe_line(state):
    mode = "binding" if state["is_binding"] else f"{STATES[state['link_state']]} at {RATES[state['rate_index']]}"
    return (
        f"{state['uptime_ms'] / 1000:7.1f} s  {mode:<22} signal {state['rssi']:4} dBm (max {state['strongest_rssi']:4})  "
        f"preambles {state['preambles']:<6} packets {state['packets']:<5} valid {state['valid_packets']:<5} "
        f"sync {state['sync_packets']:<4} bind {state['bind_packets']:<3} answers {state['sent_packets']:<4} "
        f"quality {state['uplink_quality']} %"
    )


def describe_pins(state):
    return [f"PT{port}{pin}" for port in "ABCDE" for pin in range(32) if state[f"pins_{port.lower()}"] >> pin & 1]


def describe_interrupt_pin(state):
    if state["handled_events"]:
        return "works"
    if state["polled_events"]:
        return f"DOES NOT WORK, pins that follow it: {', '.join(describe_pins(state)) or 'none'}"
    return "no event yet"


def describe_reference_clock(state):
    return "not needed" if state["has_crystal"] else REFERENCE_CLOCK_STATES[state["reference_clock"]]


def conclude_connected(state):
    if state["lost_connections"]:
        return f"Connected now, but the receiver has lost the transmitter {state['lost_connections']} times."
    if state["telemetry_ratio"] == 1:
        return "Connected, but Telem Ratio is Off on the radio, so the radio shows '-'. Set it to Std."
    if state["sent_packets"] < state["telemetry_packets"] // 2:
        return "Connected, but the SX1262 does not send the receiver's answers."
    return ("Connected, and the SX1262 sends the receiver's answers. If the radio shows '-', they get lost behind it: "
            "antenna switch, antenna, or the receiving side of the transmitter.")


def conclude(first, last, has_restarted):
    if has_restarted:
        return f"The receiver restarted while it was watched. Last cause: {describe_reset(last['reset_cause'])}."
    if not last["has_radio"]:
        return "The receiver does not find its SX1262."
    if last["link_state"] == 2:
        return conclude_connected(last)
    if last["bind_packets"]:
        return "The receiver heard the bind and knows the transmitter, but the link does not hold."
    if last["valid_packets"] > first["valid_packets"]:
        return "The receiver understands packets, but got no bind packet."
    if last["packets"] > first["packets"]:
        return "The receiver gets packets, but their checksum is wrong: different ELRS version or noise."
    if last["strongest_rssi"] > STRONG_SIGNAL_DBM:
        return "Something strong transmits on the channel, but it is no packet for this receiver."
    return "The receiver hears nothing: the transmitter does not send, or one of the two antenna paths does not work."


def print_summary(first, last, seconds, has_restarted):
    print()
    version = last["version"]
    print(f"firmware {version >> 16}.{version >> 8 & 0xFF}.{version & 0xFF}, last reset: {describe_reset(last['reset_cause'])}")
    print(f"radio found: {bool(last['has_radio'])}, radio errors: 0x{last['radio_errors']:04X}")
    print(f"radio interrupts seen: 0x{last['interrupts_seen']:04X}, status: 0x{last['radio_status']:02X}, "
          f"settings: {last['radio_settings']:08X}")
    print(f"events: {last['handled_events']} by interrupt, {last['polled_events']} by polling. "
          f"Interrupt pin: {describe_interrupt_pin(last)}")
    print(f"answers to the radio: {last['telemetry_packets']} started, {last['sent_packets']} sent, "
          f"1 in {last['telemetry_ratio']} packets")
    print(f"connections lost: {last['lost_connections']}, last packet from the radio at {last['last_rssi']} dBm")
    print(f"32 MHz clock at PTA18: {describe_reference_clock(last)}")
    if not has_restarted:
        speed = (last["uptime_ms"] - first["uptime_ms"]) / 1000 / seconds
        print(f"clock compared with this computer: {(speed - 1) * 100:+.2f} %, measured by the receiver: "
              f"{last['clock_error_ppm'] / 10000:+.2f} %")
    print(f"last packet: {last['last_packet'].hex(' ')} at {last['last_rssi']} dBm")
    print(f"\nRESULT: {conclude(first, last, has_restarted)}")


@command("receiver", help="Watch what the receiver hears.")  # noqa: F821, provided by pyOCD
def receiver():
    memory = target.aps[0]  # noqa: F821, provided by pyOCD
    address = find_diagnostics(memory)
    print(f"Watching for {DURATION_S} seconds. PRESS BIND ON THE RADIO NOW.\n")

    first = last = read_diagnostics(memory, address)
    started_at = last_at = time.monotonic()
    has_restarted = False
    while last_at - started_at < DURATION_S:
        time.sleep(1)
        try:
            state = read_diagnostics(memory, address)
        except exceptions.TransferError:
            continue  # the chip may be restarting
        if state["magic_1"].to_bytes(4, "little") != MAGIC[:4]:
            continue
        has_restarted |= state["uptime_ms"] < last["uptime_ms"]
        last, last_at = state, time.monotonic()
        print(describe_line(last))
    print_summary(first, last, last_at - started_at, has_restarted)
