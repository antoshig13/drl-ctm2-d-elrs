#!/usr/bin/env python3
"""Packs what the radio needs into a zip, ready to copy to its SD card.

usage: make_sd_card.py radio-sd-card.zip [folder with seasons]

SCRIPTS/ goes to the SD card. "New season/" is a season without pilots, with a folder for every color
of DRL Race Deck: copy it to SCRIPTS/RACEDECK/, rename it, and put pictures of pilots into its folders.
"""
import pathlib
import re
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
UPDATE_IMAGE = HERE.parent.parent / "firmware" / "ctm_rx.bin"
PILOTS = "SCRIPTS/RACEDECK/"


def color_folders():
    """Such as "57 Red-Blue X", from the table of racedeck.lua."""
    entries = re.findall(r'^  \[(\d+)\] = \{ "([^"]+)"', (HERE / "racedeck.lua").read_text(), re.MULTILINE)
    return [f"{int(number):02} {name.replace('/', '-')}" for number, name in entries]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as package:
        for file in (HERE / "racedeck.lua", HERE / "pitstop.lua", UPDATE_IMAGE):
            package.write(file, "SCRIPTS/TOOLS/" + file.name)
        package.write(HERE / "drone.png", PILOTS + "drone.png")
        if len(sys.argv) > 2:
            seasons = pathlib.Path(sys.argv[2])
            for picture in sorted(seasons.glob("*/*/*.*")):
                package.write(picture, PILOTS + picture.relative_to(seasons).as_posix())
        for folder in color_folders():
            package.writestr(f"New season/{folder}/", "")


if __name__ == "__main__":
    main()
