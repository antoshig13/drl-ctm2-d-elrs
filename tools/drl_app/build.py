#!/usr/bin/env python3
"""Builds DRL Pit Crew for Windows, macOS and Linux into dist/. Needs Go, and runs on any computer.

usage: build.py radio-sd-card.zip 1.4.0

The zip and the .hex of firmware/ are built in, for computers without internet. With internet, the program takes those of the
latest release on GitHub instead, so a new release doesn't need a new program.
"""
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
NAME = "DRL-Pit-Crew"
CPU_X86_64, CPU_ARM64 = (0x01000007, 3), (0x0100000C, 0)
PAGE = 1 << 14


def compile_for(system, processor, target):
    flags = "-s -w" + (" -H=windowsgui" if system == "windows" else "")  # without a black window behind the page
    subprocess.run(["go", "build", "-trimpath", f"-ldflags={flags}", "-o", str(target), "."], cwd=HERE, check=True,
                   env={**os.environ, "GOOS": system, "GOARCH": processor, "CGO_ENABLED": "0"})
    return target


def universal(programs):
    """One Mac program for both kinds of processors, as `lipo` makes it."""
    header, body, offset = struct.pack(">II", 0xCAFEBABE, len(programs)), b"", PAGE
    for (cpu, subtype), content in programs:
        header += struct.pack(">IIIII", cpu, subtype, offset, len(content), 14)
        padded = content + bytes(-len(content) % PAGE)
        body += padded
        offset += len(padded)
    return header.ljust(PAGE, b"\0") + body


def main():
    if len(sys.argv) != 3 or not re.fullmatch(r"\d+\.\d+\.\d+", sys.argv[2]):
        sys.exit(__doc__)
    (HERE / "package").mkdir(exist_ok=True)
    shutil.copyfile(sys.argv[1], HERE / "package" / "radio-sd-card.zip")
    project = HERE.parent.parent
    shutil.copyfile(project / "docs" / "images" / "swd-pinout.jpg", HERE / "package" / "swd-pinout.jpg")
    firmware = max((project / "firmware").glob("elrs-rx-mk22-v*.hex"), key=lambda file: [int(n) for n in re.findall(r"\d+", file.stem)])
    shutil.copyfile(firmware, HERE / "package" / "firmware.hex")
    (HERE / "package" / "version.txt").write_text(sys.argv[2])
    subprocess.run(["go", "vet", "./..."], cwd=HERE, check=True)
    subprocess.run(["go", "test", "./..."], cwd=HERE, check=True)

    dist = HERE / "dist"
    shutil.rmtree(dist, ignore_errors=True)
    dist.mkdir()
    compile_for("windows", "amd64", dist / f"{NAME}-windows.exe")
    compile_for("linux", "amd64", dist / f"{NAME}-linux")
    parts = []
    for cpu, processor in ((CPU_X86_64, "amd64"), (CPU_ARM64, "arm64")):
        part = compile_for("darwin", processor, dist / processor)
        parts.append((cpu, part.read_bytes()))
        part.unlink()
    entry = zipfile.ZipInfo("DRL Pit Crew.command", (2026, 1, 1, 0, 0, 0))  # Finder opens it in Terminal
    entry.create_system, entry.external_attr = 3, 0o100755 << 16
    entry.compress_type = zipfile.ZIP_DEFLATED
    with zipfile.ZipFile(dist / f"{NAME}-mac.zip", "w") as archive:
        archive.writestr(entry, universal(parts))
    for file in sorted(dist.iterdir()):
        print(f"{file.stat().st_size / 1e6:5.1f} MB  {file.relative_to(HERE)}")


if __name__ == "__main__":
    main()
