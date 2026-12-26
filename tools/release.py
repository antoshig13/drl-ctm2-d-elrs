#!/usr/bin/env python3
"""Keeps a copy of the built firmware with its version in the name.

usage: release.py [build folder]

Copies the .hex and the update image to firmware/. Refuses to replace a different
file of the same version: raise the number in config/firmware_version.h first.
"""
import struct
import sys
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
NAME = "elrs-rx-mk22"
VERSION_OFFSET = 0x410  # firmware_info_t.version in the update image


def keep(source, target):
    content = source.read_bytes()
    if target.exists() and target.read_bytes() != content:
        sys.exit(f"{target.name} exists already and is different, raise the version first")
    target.write_bytes(content)
    print(target)


def main():
    build = Path(sys.argv[1]) if len(sys.argv) > 1 else PROJECT / "build"
    update_image = build / f"{NAME}_ota.bin"
    number = struct.unpack_from("<I", update_image.read_bytes(), VERSION_OFFSET)[0]
    version = f"v{number >> 16}.{number >> 8 & 0xFF}.{number & 0xFF}"

    folder = PROJECT / "firmware"
    folder.mkdir(exist_ok=True)
    keep(build / f"{NAME}.hex", folder / f"{NAME}-{version}.hex")
    keep(update_image, folder / f"{NAME}-{version}-over-the-air-only.bin")


if __name__ == "__main__":
    main()
