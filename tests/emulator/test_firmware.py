#!/usr/bin/env python3
"""Runs the complete firmware with a simulated ELRS transmitter: bind, fly, update over the air.

usage: test_firmware.py firmware.bin firmware_ota.bin libelrs_upstream.so fly|hybrid|poll|reference|update
"""
import pathlib
import re
import struct
import sys
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))

from dan_frames import dan_frame, split_dan_frames
from mk22_emulator import Mk22
from sx1262_model import Sx1262
from transmitter import RATE_50HZ, RATE_100HZ, Transmitter

SECOND = 1_000_000
UID = [0, 0, 0x12, 0x34, 0x56, 0x78]
TYPE_LINK_STATISTICS, TYPE_CHANNELS, TYPE_BATTERY, TYPE_UPDATE = 0x14, 0x16, 0x08, 0x7E
TYPE_PARAMETER_WRITE, PARAMETER_PROTOCOL, PROTOCOL_CRSF = 0x2D, 1, 0
LPUART0_BAUD, LPUART0_CTRL = 0x4002A000, 0x4002A008
CORE_HZ = 71_991_296


def crc8(data):
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc << 1 ^ 0xD5 if crc & 0x80 else crc << 1) & 0xFF
    return crc


def crsf_frame(frame_type, payload):
    body = bytes([frame_type]) + bytes(payload)
    return bytes([0xC8, len(body) + 1]) + body + bytes([crc8(body)])


def split_frames(stream):
    """Every byte that the flight controller gets must belong to a valid frame."""
    frames = []
    position = 0
    while position + 2 <= len(stream):
        size = stream[position + 1] + 2
        frame = bytes(stream[position : position + size])
        if len(frame) < size:
            break
        assert frame[0] == 0xC8 and crc8(frame[2:-1]) == frame[-1], f"bad frame {frame.hex()}"
        frames.append(frame)
        position += size
    del stream[:position]
    return frames


def unpack_channels(packed):
    bits = int.from_bytes(packed, "little")
    return [bits >> (11 * i) & 0x7FF for i in range(16)]


CHANNELS = [200, 500, 1000, 1500, 1792, 191, 992, 1792, 191, 992, 1792, 992, 0, 0, 0, 0]


class Bench:
    def __init__(self, firmware, library, is_dio1_connected=True, has_crystal=True):
        self.radio = Sx1262(is_dio1_connected)
        self.device = Mk22(firmware, self.radio, has_crystal)
        self.library = library
        self.transmitter = None

    def connect_transmitter(self, rate, telemetry_ratio=4):
        self.transmitter = Transmitter(self.library, self.radio, UID, rate, telemetry_ratio)

    def run_us(self, duration_us, until=lambda: False):
        end = self.device.now_us + duration_us
        while self.device.now_us < end and not until() and not self.device.is_reset_requested:
            if self.transmitter is None:
                self.device.run_us(1000, until)
                continue
            self.device.external_deadline_us = self.transmitter.next_event_us()
            self.device.run_us(1000, until=lambda: self.device.now_us >= self.transmitter.next_event_us())
            self.transmitter.update(self.device.now_us)

    def console(self):
        return self.device.console.decode()


def power_cycle(bench):
    bench.device.reset()
    bench.radio.__init__(bench.radio.is_dio1_connected)


def test_drives_the_control_pins(bench):
    bench.run_us(SECOND // 20)
    assert bench.device.driven_level(2, 2) == 0, "PTC2 low lets the VTX run"
    assert bench.device.driven_level(3, 5) == 1, "PTD5 high makes the chip in the SBUS line invert"


def test_starts_and_binds(bench):
    bench.run_us(SECOND // 4, until=lambda: bench.radio.state == "receiving")
    assert bench.radio.state == "receiving", bench.console()
    bench.run_us(SECOND // 20)
    assert bench.radio.power_dbm == 14
    assert bench.radio.modulation == (8, 6, 3, 0), "binding uses 50 Hz: SF8, 500 kHz, 4/7"

    bench.connect_transmitter(RATE_50HZ)
    bench.transmitter.is_binding = True
    bench.transmitter.switch_on(bench.device.now_us)
    bench.transmitter.send([0x09] + UID[2:])
    bench.run_us(3 * SECOND, until=lambda: "bound" in bench.console())
    assert "bound" in bench.console(), bench.console()


def test_connects_after_restart(bench):
    bench.transmitter = None
    power_cycle(bench)
    bench.device.console.clear()
    bench.connect_transmitter(RATE_100HZ)
    bench.transmitter.switch_on(bench.device.now_us)
    bench.run_us(25 * SECOND, until=lambda: "connected" in bench.console())
    bench.run_us(SECOND // 10)  # the console prints slowly
    assert "connected, 100 Hz, -70 dBm" in bench.console(), bench.console()


def test_sbus_reaches_the_flight_controller(bench):
    baud, control = (bench.device.registers[address] for address in (LPUART0_BAUD, LPUART0_CTRL))
    rate = CORE_HZ / ((baud >> 24 & 0x1F) + 1) / (baud & 0x1FFF)
    assert abs(rate / 100_000 - 1) < 0.005, f"{rate} baud"
    assert baud & 1 << 13 and control & 0x13 == 0x12, "two stop bits, 9 bits with even parity"
    assert not control & 1 << 28, "idle high at the pin, the inverter on the board turns it into SBUS"

    bench.transmitter.channels = CHANNELS
    bench.run_us(SECOND)
    bench.device.fc_output.clear()
    bench.run_us(2 * SECOND)
    stream = bytes(bench.device.fc_output)
    start = stream.index(b"\x00\x00\x0f") + 2 if stream[0] != 0x0F else 0
    frames = [stream[i : i + 25] for i in range(start, len(stream) - 24, 25)]
    assert 145 <= len(frames) <= 152, f"{len(frames)} frames in 2 s at 100 Hz with 1:4 telemetry"
    assert all(frame[0] == 0x0F and frame[23:] == b"\x00\x00" for frame in frames)
    for expected, received in zip(CHANNELS[:12], unpack_channels(frames[-1][1:23])):
        assert abs(expected - received) <= 13


def test_reports_to_the_ec(bench):
    register = bench.device.registers
    divider = (register[0x4006A000] & 0x1F) << 8 | register[0x4006A001]
    baud = CORE_HZ / 16 / (divider + (register[0x4006A00A] & 0x1F) / 32)
    assert abs(baud / 115200 - 1) < 0.005, f"{baud} baud"

    for arm_channel, flags in ((191, 0x04C1), (1792, 0x04C3), (191, 0x04C1)):
        bench.transmitter.channels = CHANNELS[:4] + [arm_channel] + CHANNELS[5:]
        bench.run_us(SECOND // 2)
        split_dan_frames(bench.device.ec_output)
        bench.device.ec_output.clear()
        bench.run_us(3 * SECOND)
        frames = split_dan_frames(bench.device.ec_output)
        assert 3 <= len(frames) <= 4, f"{len(frames)} reports in 3 s"
        for opcode, destination, source, payload in frames:
            assert (opcode, destination, source) == (0x21, 0x40, 0x10)
            assert struct.unpack("<HBBb", payload) == (flags, 0, payload[3], -70) and payload[3] >= 99, payload.hex()
    assert not bench.device.gpio[1] >> 19 & 1, "PTB19 is low when nothing is sent"

    bench.device.ec_output.clear()
    bench.device.fc_input += dan_frame(0xC4, 0x10, 0x40, [0xDA])  # dan_ping
    bench.run_us(SECOND // 10)
    assert (0xC5, 0x40, 0x10, b"\xda") in split_dan_frames(bench.device.ec_output)


def test_battery_voltage_of_the_ec_reaches_the_radio(bench):
    telemetry = bytes([4, 1]) + bytes(8) + struct.pack("<HhhhhB", 168, 0, 0, 0, 0, 30)
    bench.transmitter.messages.clear()
    for _ in range(50):
        bench.device.fc_input += dan_frame(0x22, 0x10, 0x40, telemetry)
        bench.run_us(60_000)
    battery = crsf_frame(TYPE_BATTERY, [0, 168, 0, 0, 0, 0, 0, 0])
    assert any(message.startswith(battery) for message in bench.transmitter.messages)


class EcConsole:
    """The EC takes lines for its console and acknowledges them, but does not say what came out of them."""

    LINE, ACKNOWLEDGE = 0xCE, 0x01

    def __init__(self, device):
        self.device = device
        self.lines = []
        self.answered_count = len(split_dan_frames(device.ec_output))

    def answer(self):
        frames = split_dan_frames(self.device.ec_output)
        for opcode, _, source, payload in frames[self.answered_count :]:
            if opcode == self.LINE:
                self.lines.append(payload[2:-1].decode())
                self.device.fc_input += dan_frame(self.ACKNOWLEDGE, source, 0x40, [0, source, opcode])
        self.answered_count = len(frames)

    def run_until(self, bench, condition):
        for _ in range(500):
            bench.run_us(SECOND // 50)
            self.answer()
            if condition():
                return
        raise AssertionError(f"{bench.console()} {self.lines}")


def test_leds_and_pilot_mode(bench):
    def run_until(condition):
        ec.run_until(bench, condition)

    ec = EcConsole(bench.device)
    for command, line in ((b"led color 6\r", "led color 6"), (b"led off\r", "led color 67"),
                          (b"led on\r", "led color 6"), (b"pilot on\r", "set pilot_mode 1"),
                          (b"pilot off\r", "set pilot_mode 0")):
        bench.device.console.clear()
        bench.device.console_input += command
        run_until(lambda: "ec: the EC took it" in bench.console())
        assert ec.lines == [line]
        if command.startswith(b"led"):
            run_until(lambda: len(ec.lines) == 2)
            assert ec.lines[1] == f"led parameters {line.split()[-1]} 2 200 100"
            bench.run_us(SECOND // 10)  # for the EC's answer to arrive
        ec.lines.clear()
    for command, answer in ((b"led color 256\r", "led on"), (b"pilot\r", "led on"),
                            (b"led color 75\r", "out of range")):
        bench.device.console.clear()
        bench.device.console_input += command
        run_until(lambda: answer in bench.console())

    bench.transmitter.messages.clear()
    bench.transmitter.send(update_request(struct.pack("<4B", 0x12, 7, 2, 5)))
    result = crsf_frame(TYPE_UPDATE, [0xEF, 0xEC, 0x91, 7, 0, 5, 1])
    run_until(lambda: any(message.startswith(result) for message in bench.transmitter.messages))
    assert ec.lines == ["led color 5"]


def test_leds_are_remembered(bench):
    for command, line in ((b"led off\r", "led color 67"), (b"led on\r", "led color 5")):
        power_cycle(bench)
        bench.device.ec_output.clear()
        ec = EcConsole(bench.device)
        bench.run_us(2 * SECOND)
        assert not ec.lines, "the LED controller remembers its color by itself"
        bench.device.console_input += command
        ec.run_until(bench, lambda: line in ec.lines)
        bench.run_us(SECOND // 2)


class Vtx:
    """The few answers of the VTX that a change needs."""

    def __init__(self, device):
        self.device = device
        self.commands = []
        self.type = b"vTX"
        self.synthesizer = {b"4": b"0x2A280184", b"6": b"0x35000076"}  # the registers
        self.power = b"3900.000 6100.000 2"

    def answer(self):
        assert self.device.driven_level(2, 2) == 0, "PTC2 has to stay low, or the VTX is off"
        *lines, rest = bytes(self.device.vtx_output).split(b"\r\n")
        self.device.vtx_output[:] = rest
        for line in lines:
            self.commands.append(line.decode())
            word, _, argument = line.partition(b" ")
            if word == b"wr_ut":
                self.type = argument
            elif word == b"wr_synth":
                register, _, value = argument.partition(b" ")
                self.synthesizer[register] = value
            elif word == b"wr_pwr_lvl_tbl":
                self.power = b"3900.000 6100.000 " + argument[-1:]
                continue  # the only one without an answer
            answers = {b"rd_ut": self.type, b"rd_ld": b"2", b"rd_gpio": b"0xDC36" if self.type == b"vTX" else b"0x1C36",
                       b"rd_synth": self.synthesizer.get(argument), b"rd_pwr_lvl_tbl": self.power, b"rd_freq": b"5665.000000 1.234000"}
            self.device.vtx_input += answers.get(word, b"ACK") + b"\n"


def wait_for_vtx(bench, vtx, text, limit_s=10):
    for _ in range(limit_s * 50):
        bench.run_us(SECOND // 50)
        vtx.answer()
        if text in bench.console():
            return
    raise AssertionError(f"{bench.console()} {vtx.commands}")


def test_vtx_control(bench):
    vtx = Vtx(bench.device)
    bench.device.console.clear()
    bench.device.console_input += b"vtx R1\r"
    wait_for_vtx(bench, vtx, "vtx: on, 5658 MHz R1, confirmed, output on")
    assert "set_freq 5658" in vtx.commands

    bench.device.console.clear()
    bench.transmitter.messages.clear()
    bench.transmitter.send(update_request(struct.pack("<BBBHBB", 0x11, 1, 1, 5800, 0, 0)))
    wait_for_vtx(bench, vtx, "vtx: on, 5800 MHz F4, confirmed, output on")
    bench.run_us(3 * SECOND)
    status = crsf_frame(TYPE_UPDATE, [0xEF, 0xEC, 0x90, 1, 0, 2 | 4 | 8 | 16, 5800 & 0xFF, 5800 >> 8, 0x30])
    assert any(message.startswith(status) for message in bench.transmitter.messages), "the radio gets to know"

    vtx.commands.clear()
    bench.device.console.clear()
    for value in (191, 1792):  # the 6-position switch
        bench.transmitter.channels = CHANNELS[:4] + [191] + CHANNELS[5:11] + [value] + CHANNELS[12:]
        bench.run_us(2 * SECOND)
    wait_for_vtx(bench, vtx, "vtx: on, 5917 MHz R8, confirmed")

    vtx.commands.clear()
    bench.transmitter.channels[4] = 1792  # armed
    bench.run_us(SECOND)
    bench.device.console_input += b"vtx off\r"
    wait_for_vtx(bench, vtx, "refused, disarm first")
    bench.transmitter.channels[4] = 191
    bench.run_us(SECOND)
    assert not any(command.startswith(("set", "wr")) for command in vtx.commands), vtx.commands


def test_vtx_setup_survives_a_restart(bench):
    bench.transmitter = None
    bench.device.console.clear()
    power_cycle(bench)
    bench.device.vtx_output.clear()
    vtx = Vtx(bench.device)
    wait_for_vtx(bench, vtx, "5917 MHz R8, confirmed")
    assert "set_freq 5917" in vtx.commands

    bench.device.console_input += b"vtx off\r"
    wait_for_vtx(bench, vtx, "vtx: off, 5917 MHz R8, confirmed")
    bench.run_us(SECOND)
    bench.device.console.clear()
    power_cycle(bench)
    bench.device.vtx_output.clear()
    vtx = Vtx(bench.device)
    wait_for_vtx(bench, vtx, "vtx: off, 5917 MHz R8, confirmed")
    assert "wr_synth 4 0x2A2801C4" in vtx.commands, "it stays off"


def test_lost_link_while_armed(bench):
    """SBUS stops, which is the failsafe, and the EC does not hear "armed" any more."""
    bench.connect_transmitter(RATE_100HZ)
    bench.transmitter.switch_on(bench.device.now_us)
    bench.run_us(25 * SECOND, until=lambda: "connected" in bench.console())
    bench.transmitter.channels = CHANNELS
    bench.run_us(2 * SECOND)
    bench.transmitter = None
    bench.run_us(6 * SECOND)
    bench.device.fc_output.clear()
    bench.device.ec_output.clear()
    bench.run_us(3 * SECOND)
    assert not bench.device.fc_output, "channels without a link"
    frames = split_dan_frames(bench.device.ec_output)
    assert frames and all(payload[:2] == b"\x48\x00" for *_, payload in frames), frames


def test_red_led_is_off(bench):
    for _ in range(20):
        bench.run_us(SECOND // 10)
        assert not bench.device.is_led_on(1, 16)


def test_radio_changes_the_protocol(bench):
    bench.transmitter.send(crsf_frame(TYPE_PARAMETER_WRITE, [0xEC, 0xEF, PARAMETER_PROTOCOL, PROTOCOL_CRSF]))
    bench.run_us(5 * SECOND, until=lambda: not bench.transmitter.is_sending())
    bench.run_us(SECOND // 2)
    bench.device.fc_output.clear()


def test_channels_reach_the_flight_controller(bench):
    bench.transmitter.channels = CHANNELS
    bench.run_us(SECOND)
    split_frames(bench.device.fc_output)
    bench.run_us(2 * SECOND)
    frames = split_frames(bench.device.fc_output)
    channels = [unpack_channels(frame[3:25]) for frame in frames if frame[2] == TYPE_CHANNELS]
    statistics = [frame for frame in frames if frame[2] == TYPE_LINK_STATISTICS]
    assert 145 <= len(channels) <= 152, f"{len(channels)} channel frames in 2 s at 100 Hz with 1:4 telemetry"
    for expected, received in zip(bench.transmitter.channels[:12], channels[-1]):
        assert abs(expected - received) <= 13, f"{channels[-1]}"
    assert 18 <= len(statistics) <= 21
    assert statistics[-1][3] == 70 and statistics[-1][5] == 100


def test_telemetry_reaches_the_transmitter(bench):
    battery = crsf_frame(TYPE_BATTERY, [0, 168, 0, 10, 0, 1, 44, 99])
    bench.transmitter.telemetry_expected = bench.transmitter.telemetry_received = 0
    bench.transmitter.messages.clear()
    for _ in range(30):
        bench.device.fc_input += battery
        bench.run_us(SECOND // 10)
    assert bench.transmitter.telemetry_received >= bench.transmitter.telemetry_expected - 1
    assert bench.transmitter.link_stats.rssi == 70
    assert bench.transmitter.link_stats.link_quality >= 99
    assert any(message.startswith(battery) for message in bench.transmitter.messages)


def update_request(payload):
    return crsf_frame(TYPE_UPDATE, bytes([0xEC, 0xEF]) + payload)


def test_update_over_the_air(bench, ota_image):
    """Sends a changed image, waits for the restart and finds the new version running."""
    image = re.sub(rb"firmware \d\.\d\.\d", b"firmware 9.9.9", ota_image)
    assert image != ota_image
    bench.transmitter.telemetry_ratio = 2
    bench.transmitter.channels[4] = 191  # disarmed
    bench.run_us(3 * SECOND)
    started_us = bench.device.now_us

    blocks = [image[i : i + 48] for i in range(0, len(image), 48)]
    requests = [update_request(struct.pack("<BII", 1, len(image), zlib.crc32(image)))]
    requests += [update_request(struct.pack("<BH", 2, i) + block) for i, block in enumerate(blocks)]
    requests.append(update_request(b"\x03"))
    for request in requests:
        bench.transmitter.send(request)
        bench.run_us(20 * SECOND, until=lambda: not bench.transmitter.is_sending())
        assert not bench.transmitter.is_sending()
    print(f"   {len(image)} bytes took {(bench.device.now_us - started_us) / SECOND:.0f} s at 100 Hz")

    bench.run_us(5 * SECOND)
    assert bench.device.is_reset_requested, bench.console()
    bench.device.console.clear()
    power_cycle(bench)
    bench.run_us(40 * SECOND, until=lambda: "connected" in bench.console())
    assert "firmware 9.9.9" in bench.console(), bench.console()
    assert "connected" in bench.console(), bench.console()
    assert bytes(bench.device.flash[0x4000 : 0x4000 + len(image)]) == image


def test_reports_a_missing_radio(firmware):
    device = Mk22(firmware)
    device.run_us(3 * SECOND)
    assert "SX1262 not found" in device.console.decode()
    assert device.is_led_on(1, 16), "the red LED"


HYBRID_TESTS = (
    test_drives_the_control_pins,
    test_starts_and_binds,
    test_connects_after_restart,
    test_reports_to_the_ec,
    test_battery_voltage_of_the_ec_reaches_the_radio,
    test_leds_and_pilot_mode,
    test_leds_are_remembered,
    test_vtx_control,
    test_vtx_setup_survives_a_restart,
    test_lost_link_while_armed,
)

FLIGHT_TESTS = (
    test_drives_the_control_pins,
    test_starts_and_binds,
    test_connects_after_restart,
    test_sbus_reaches_the_flight_controller,
    test_red_led_is_off,
    test_radio_changes_the_protocol,
    test_channels_reach_the_flight_controller,
    test_telemetry_reaches_the_transmitter,
)


def run(bench, *tests):
    for test in tests:
        test(bench)
        print("ok", test.__name__, flush=True)


def main():
    with open(sys.argv[1], "rb") as file:
        firmware = file.read()
    with open(sys.argv[2], "rb") as file:
        ota_image = file.read()
    bench = Bench(firmware, sys.argv[3])

    if sys.argv[4] == "fly":
        run(firmware, test_reports_a_missing_radio)
        run(bench, *FLIGHT_TESTS)
    elif sys.argv[4] == "hybrid":
        run(bench, *HYBRID_TESTS)
    elif sys.argv[4] == "poll":
        run(Bench(firmware, sys.argv[3], is_dio1_connected=False, has_crystal=False), *FLIGHT_TESTS)
    elif sys.argv[4] == "reference":
        for reference_input in ("logic", "sine"):
            bench = Bench(firmware, sys.argv[3], is_dio1_connected=False, has_crystal=False)
            bench.device.reference_input = reference_input
            run(bench, *FLIGHT_TESTS)
    else:
        run(bench, test_starts_and_binds, test_connects_after_restart)
        test_update_over_the_air(bench, ota_image)
        print("ok test_update_over_the_air")


if __name__ == "__main__":
    main()
