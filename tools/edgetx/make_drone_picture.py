#!/usr/bin/env python3
"""Draws drone.png, the DRL Racer4 from above for the color page of racedeck.lua.

usage: make_drone_picture.py [drone.png]

The LEDs are holes in the picture. The script draws the colors first and the picture over them, so
one picture shows every color. Lengths are in pixels of the radio's screen, from the middle of the
drone. Needs pillow.
"""
import math
import pathlib
import sys

from PIL import Image, ImageDraw

WIDTH, HEIGHT = 240, 170
MIDDLE = 119, 84
MOTOR = 60, 48
SCALE = 8  # drawn larger, then reduced, for smooth edges

EDGE, FRAME, BODY, NOSE = ((level, level, level, 255) for level in (85, 51, 34, 68))
FIN_LEFT, FIN_RIGHT, FIN_TOP = ((level, level, level, 255) for level in (102, 68, 136))
PROPELLER, PROPELLER_EDGE = (34, 34, 34, 238), (136, 136, 136, 255)
MOTOR_BELL, MOTOR_TOP = (153, 153, 153, 255), (34, 34, 34, 255)
BLACK = (17, 17, 17, 255)
DARK_GLASS = (0, 0, 0, 170)  # between the LEDs, their light still shines through
HOLE = (0, 0, 0, 0)

SIDES = [(right, down) for right in (-1, 1) for down in (-1, 1)]


class Drawing:
    def __init__(self):
        self.image = Image.new("RGBA", (WIDTH * SCALE, HEIGHT * SCALE), HOLE)
        self.draw = ImageDraw.Draw(self.image)  # replaces what is there, also with a hole

    @staticmethod
    def _place(x, y):
        return (MIDDLE[0] + x) * SCALE, (MIDDLE[1] + y) * SCALE

    def shape(self, color, *corners):
        self.draw.polygon([self._place(x, y) for x, y in corners], fill=color)

    def symmetric(self, color, *right_side):
        self.shape(color, *right_side, *((-x, y) for x, y in reversed(right_side)))

    def disc(self, color, x, y, radius):
        self.draw.ellipse((*self._place(x - radius, y - radius), *self._place(x + radius, y + radius)), fill=color)

    def arm(self, color, right, down, start, end, start_width, end_width):
        length = math.hypot(*MOTOR)
        x, y = right * MOTOR[0] / length, down * MOTOR[1] / length
        self.shape(color, *((x * along - y * across, y * along + x * across) for along, across in (
            (start, start_width), (end, end_width), (end, -end_width), (start, -start_width))))

    def blade(self, x, y, angle):
        def turned(corners):
            return [(x + math.cos(angle) * along - math.sin(angle) * across,
                     y + math.sin(angle) * along + math.cos(angle) * across) for along, across in corners]
        front = [(2.3, -1.6), (12.7, -4.4), (26.5, -4.1), (39.7, -1.4)]
        self.shape(PROPELLER, *turned([*front, (40.3, 0.9), (25.3, 2.3), (11.5, 2.3), (2.3, 1.4)]))
        self.shape(PROPELLER_EDGE, *turned([*front, (26.5, -2.8), (12.7, -2.8)]))

    def save(self, path):
        image = self.image.resize((WIDTH, HEIGHT), Image.BOX)
        # EdgeTX keeps 4 bits of each color and of the opacity.
        image.point(lambda value: (value + 8) // 17 * 17).save(path)


def draw_frame(drawing):
    for right, down in SIDES:
        drawing.arm(EDGE, right, down, 7, 69, 7.6, 6)
        drawing.arm(FRAME, right, down, 7, 68, 6.4, 4.8)
        mount = (-8, -5.7), (-2.3, -9), (5.7, -9), (9.8, -1.1), (6.9, 8), (-3.4, 10.9), (-9.8, 3.4)
        drawing.shape(EDGE, *((right * (MOTOR[0] + x), down * (MOTOR[1] + y)) for x, y in mount))
        drawing.disc(BODY, right * MOTOR[0], down * MOTOR[1], 6.7)


def draw_antennas(drawing):
    for right in (-1, 1):
        drawing.shape(NOSE, *((right * x, y) for x, y in ((6.3, 48), (7.9, 48), (10.8, 69), (9.2, 69))))
        drawing.disc(NOSE, right * 10, 70, 3.5)


def draw_body(drawing):
    drawing.symmetric(EDGE, (11.3, -49), (11.7, -32), (13.3, 0), (13.3, 9.2), (11.7, 46), (11.5, 53), (0, 46))
    drawing.symmetric(BODY, (9.7, -32.4), (11.3, 0), (11.3, 9.2), (10.1, 46))
    drawing.symmetric(NOSE, (10.4, -48.3), (10.8, -34.5), (0, -32))


def draw_leds(drawing):
    for right, down in SIDES:
        drawing.arm(DARK_GLASS, right, down, 17.3, 67.3, 5.5, 5.1)
    drawing.symmetric(DARK_GLASS, (9.2, -30.1), (10.8, 0), (10.8, 9.2), (9.9, 39))

    # Two rows on each arm. The same step from LED to LED keeps them straight.
    for right, down in SIDES:
        for led in range(4, 14):
            for row in (-1, 1):
                drawing.disc(HOLE, right * (3.75 * led + 1.44 * row), down * (3 * led - 1.8 * row), 1.4)
    for row in range(23):
        columns = 3 if row > 7 else 2
        for column in range(-columns, columns + 1):
            drawing.disc(HOLE, 3 * column, 3 * row - 29, 1.12)


def draw_top(drawing):
    drawing.shape(BLACK, (-8.6, 7.4), (-3.4, 7.4), (-3.4, 12.6), (-8.6, 12.6))
    drawing.shape(FIN_RIGHT, (0, 19.5), (11.5, 53), (0, 46.6))
    drawing.shape(FIN_LEFT, (0, 19.5), (-11.5, 53), (0, 46.6))
    drawing.symmetric(FIN_TOP, (0.8, 21.8), (1.4, 46.6))
    for right, down in SIDES:
        x, y = right * MOTOR[0], down * MOTOR[1]
        for blade in range(3):
            drawing.blade(x, y, (0 if right > 0 else math.pi) + blade * 2 * math.pi / 3)
        drawing.disc(MOTOR_BELL, x, y, 3.9)
        drawing.disc(MOTOR_TOP, x, y, 1.8)


def main():
    drawing = Drawing()
    for draw in (draw_frame, draw_antennas, draw_body, draw_leds, draw_top):
        draw(drawing)
    drawing.save(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).with_name("drone.png"))


if __name__ == "__main__":
    main()
