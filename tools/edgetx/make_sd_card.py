#!/usr/bin/env python3
"""Packs what the radio needs into a zip, ready to copy to its SD card.

usage: make_sd_card.py radio-sd-card.zip [folder with seasons]

SCRIPTS/ goes to the SD card. "New season/" is a season without pilots, with a folder for every color
of DRL Race Deck: copy it to SCRIPTS/RACEDECK/, rename it, and put pictures of pilots into its folders.
"Pattern guide.png" shows what each number looks like.
"""
import pathlib
import re
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
UPDATE_IMAGE = HERE.parent.parent / "firmware" / "ctm_rx.bin"
PATTERN_GUIDE = HERE.parent.parent / "docs" / "images" / "patterns.png"
PILOTS = "SCRIPTS/RACEDECK/"


def describe(name, pattern):
    """What the LEDs do, for somebody who chooses a folder."""
    if pattern == "HALVES" and "/" not in name:
        return "body and inner arms take turns with outer arms"
    return {
        "SOLID": "steady",
        "BLINK": "arms steady, body blinks",
        "SWAP": "arms and body swap colors",
        "CROSS": "body and two arms swap colors with the other two arms",
        "HALVES": "body and inner arms swap colors with outer arms",
        "DISCO": "arms flash, body sparkles",
        "SPARKLE": "everything sparkles",
    }[pattern]


def color_folders():
    """By number, from the table of racedeck.lua, such as "52 Red-White Alternating (arms and body swap colors)"."""
    entries = re.findall(r'^  \[(\d+)\] = \{ "([^"]+)", .*, ([A-Z]+) \},$', (HERE / "racedeck.lua").read_text(),
                         re.MULTILINE)
    return {int(number): f"{int(number):02} {name.replace('/', '-')} ({describe(name, pattern)})"
            for number, name, pattern in entries}


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as package:
        for file in (HERE / "racedeck.lua", HERE / "pitstop.lua", UPDATE_IMAGE):
            package.write(file, "SCRIPTS/TOOLS/" + file.name)
        package.write(PATTERN_GUIDE, "Pattern guide.png")
        package.write(HERE / "drone.png", PILOTS + "drone.png")
        if len(sys.argv) > 2:
            seasons = pathlib.Path(sys.argv[2])
            for picture in sorted(seasons.glob("*/*/*.*")):
                package.write(picture, PILOTS + picture.relative_to(seasons).as_posix())
        for folder in color_folders().values():
            package.writestr(f"New season/{folder}/", "")


if __name__ == "__main__":
    main()
