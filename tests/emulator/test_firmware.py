#!/usr/bin/env python3
"""Runs the complete firmware with a simulated ELRS transmitter: bind, fly, update over the air.

usage: test_firmware.py firmware.bin firmware_ota.bin libelrs_upstream.so fly|poll|update
"""
import struct
import sys
import zlib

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
    image = ota_image.replace(b"firmware 1.0.6", b"firmware 9.9.9")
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


FLIGHT_TESTS = (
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
