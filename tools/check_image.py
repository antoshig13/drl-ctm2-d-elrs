#!/usr/bin/env python3
"""Checks built firmware images before they are flashed.

usage: check_image.py firmware.bin [firmware_ota.bin]
"""
import struct
import sys

BOOT_SIZE = 0x4000
INFO_OFFSET = 0x400
INFO_MAGIC = 0x4D545243
PRODUCT_ID = 0x43544D31
RAM_RANGE = range(0x1FFF0000, 0x20010000 + 1)


def fail(message):
    sys.exit(f"check_image: {message}")


def check_vectors(image, base, first, last):
    stack, entry = struct.unpack_from("<II", image, base)
    if stack not in RAM_RANGE or stack % 8:
        fail(f"bad stack pointer 0x{stack:08X}")
    if not entry & 1 or not first <= entry < last:
        fail(f"bad reset vector 0x{entry:08X}")


def check_application(application):
    magic, product, protection, security, version, size = struct.unpack_from("<IIIIII", application, INFO_OFFSET)
    if magic != INFO_MAGIC or product != PRODUCT_ID:
        fail("firmware info is missing")
    if (protection, security) != (0xFFFFFFFF, 0xFFFFFFFE):
        fail("the update image would lock the chip if it were flashed to address 0")
    if size != len(application):
        fail(f"image size is {len(application)}, but the firmware info says {size}")
    check_vectors(application, 0, BOOT_SIZE, BOOT_SIZE + size)
    return version


def main():
    with open(sys.argv[1], "rb") as file:
        full = file.read()
    if full[0x400:0x410] != b"\xff" * 12 + b"\xfe\xff\xff\xff":
        fail("the flash configuration field would lock the chip")
    check_vectors(full, 0, 0x410, BOOT_SIZE)
    version = check_application(full[BOOT_SIZE:])

    if len(sys.argv) > 2:
        with open(sys.argv[2], "rb") as file:
            if file.read() != full[BOOT_SIZE:]:
                fail("the update image differs from the application")
    print(f"images are fine, version {version >> 16}.{version >> 8 & 0xFF}.{version & 0xFF}")


if __name__ == "__main__":
    main()
