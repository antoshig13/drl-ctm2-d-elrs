#!/usr/bin/env python3
"""Installs updates with the real boot stage, cutting the power at every kind of moment.

usage: test_boot.py firmware.bin
"""
import random
import struct
import sys
import zlib

from mk22_emulator import Mk22, PowerFailure

APPLICATION, STAGING, REQUEST = 0x4000, 0x40000, 0x7C000
REQUEST_MAGIC = 0x54534E49
MARKER = 0x20000100


def make_application(size, number):
    """A tiny program that writes its number to RAM and stops."""
    vectors = struct.pack("<II", 0x20010000, (APPLICATION + 0x200) | 1)
    # ldr r0,[pc,#4] ; ldr r1,[pc,#4] ; str r1,[r0] ; b .
    program = struct.pack("<HHHH", 0x4801, 0x4902, 0x6001, 0xE7FE) + struct.pack("<II", MARKER, number)
    image = bytearray(random.Random(number).randbytes(size))
    image[0:8] = vectors
    image[0x200 : 0x200 + len(program)] = program
    return bytes(image)


def request_for(image, crc=None):
    crc = zlib.crc32(image) if crc is None else crc
    return struct.pack("<IIII", REQUEST_MAGIC, len(image), crc, ~len(image) & 0xFFFFFFFF)


def device_with_update(firmware, old, new, crc=None):
    device = Mk22(firmware[:APPLICATION] + old)
    device.flash[STAGING : STAGING + len(new)] = new
    device.flash[REQUEST : REQUEST + 16] = request_for(new, crc)
    device.reset()
    return device


def running_number(device):
    device.run_us(20_000_000, until=lambda: marker(device) in (1, 2))
    return marker(device)


def marker(device):
    return struct.unpack("<I", device.cpu.mem_read(MARKER, 4))[0]


def test_installs(firmware, old, new):
    device = device_with_update(firmware, old, new)
    assert running_number(device) == 2
    assert device.flash[APPLICATION : APPLICATION + len(new)] == new
    assert device.flash[REQUEST : REQUEST + 16] == b"\xff" * 16
    assert device.watchdog_unlock[:2] == [0xC520, 0xD928]
    device.reset()
    before = device.flash_command_count
    assert running_number(device) == 2
    assert device.flash_command_count == before, "the update was installed twice"


def test_ignores_bad_requests(firmware, old, new):
    device = device_with_update(firmware, old, new, crc=1234)
    assert running_number(device) == 1
    assert device.flash_command_count == 0


def test_survives_power_failures(firmware, old, new):
    total = device_with_update(firmware, old, new)
    running_number(total)
    moments = [0, 1, 2, 3, total.flash_command_count - 1]
    moments += random.Random(1).sample(range(total.flash_command_count), 12)
    for moment in moments:
        device = device_with_update(firmware, old, new)
        for failure in (moment, moment // 2, None):
            device.flash_commands_until_failure = failure
            try:
                number = running_number(device)
            except PowerFailure:
                device.reset()
        assert number == 2, f"no recovery after a power failure at flash command {moment}"
        assert device.flash[APPLICATION : APPLICATION + len(new)] == new


def main():
    with open(sys.argv[1], "rb") as file:
        firmware = file.read()
    old = make_application(9000 // 4 * 4, 1)
    new = make_application(7000 // 4 * 4, 2)
    for test in (test_installs, test_ignores_bad_requests, test_survives_power_failures):
        test(firmware, old, new)
        print("ok", test.__name__)


if __name__ == "__main__":
    main()
