#!/usr/bin/env python3
"""Runs the VTX script of the radio against the receiver's code and a simulated VTX, over a slow link with loss.

usage: test_vtx_script.py libvtx.so [folder for pictures of the screen [the SD card's SCRIPTS/CTMVTX folder]]

Needs `pip install lupa`, and pillow for the pictures.
"""
import collections
import ctypes
import pathlib
import random
import re
import sys

import lupa

from dan_frames import dan_frame, split_dan_frames
from test_uploaders import BIT32, TOOLS, usb_update

# In EdgeTX 2.6.0 for the TX16S. The numbers do not matter, only that they are different.
EVENTS = {name: number for number, name in enumerate(
    ("EVT_VIRTUAL_NEXT", "EVT_VIRTUAL_PREV", "EVT_VIRTUAL_NEXT_PAGE", "EVT_VIRTUAL_PREV_PAGE", "EVT_VIRTUAL_ENTER",
     "EVT_VIRTUAL_EXIT", "EVT_TOUCH_TAP", "EVT_TOUCH_FIRST", "EVT_TOUCH_SLIDE"), start=1)}
COLORS = {"BLACK": 0x000000, "WHITE": 0xFFFFFF}
BUTTON, WANTED, CONFIRMED = 0x2E3037, 0xFFD21E, 0x2ECC71  # what the script makes of them with lcd.RGB
FLAGS = {"CENTER": 1 << 24, "RIGHT": 1 << 25, "MIDSIZE": 1 << 26, "DBLSIZE": 1 << 27, "BOLD": 1 << 28,
         "SMLSIZE": 1 << 29}
WIDTH, HEIGHT = 480, 272


class FakeVtx(ctypes.Structure):
    _fields_ = [("is_connected", ctypes.c_bool), ("refuses_frequencies", ctypes.c_bool), ("never_locks", ctypes.c_bool),
                ("answers_to_lose", ctypes.c_int), ("frequency_mhz", ctypes.c_uint),
                ("stored_power_code", ctypes.c_uint), ("active_power_code", ctypes.c_uint),
                ("unit_type", ctypes.c_char * 4), ("is_transmitting", ctypes.c_bool), ("tune_count", ctypes.c_uint),
                ("command_count", ctypes.c_uint), ("transmitting_mhz", ctypes.c_uint),
                ("stored_synthesizer", ctypes.c_uint), ("active_synthesizer", ctypes.c_uint),
                ("stored_control", ctypes.c_uint), ("active_control", ctypes.c_uint)]


class Setup(ctypes.Structure):
    _fields_ = [("frequency_mhz", ctypes.c_uint16), ("power_level", ctypes.c_uint8), ("is_on", ctypes.c_bool)]


class LedState(ctypes.Structure):
    _fields_ = [("color", ctypes.c_uint8), ("is_off", ctypes.c_bool)]


class EcLinkInput(ctypes.Structure):
    _fields_ = [("is_connected", ctypes.c_bool), ("is_armed", ctypes.c_bool), ("quality_percent", ctypes.c_uint8),
                ("rssi_dbm", ctypes.c_int8)]


TRANSMITTER_STATUS_REQUEST = bytes([0x2D, 0xEE, 0xEF, 0, 0])


def transmitter_status(is_connected):
    """What sendELRSstatus() of ELRS answers to the radio."""
    body = bytes([0x2E, 0xEF, 0xEE, 0, 0, 100, 1 if is_connected else 0, 0])
    return bytes([0xC8, len(body) + 1]) + body + bytes([usb_update.crc8(body)])


class Receiver:
    """The receiver's VTX code with a VTX, behind a link like ELRS at 100 Hz with the ratio 1:32."""

    REQUEST_MS, ANSWER_MS = 150, 1600
    EC_CONSOLE_LINE, ACKNOWLEDGE = 0xCE, 0x01

    def __init__(self, library_path, loss_percent=0):
        self.code = ctypes.CDLL(library_path)
        self.code.vtx_remote_handle.restype = ctypes.c_bool
        self.code.fake_uart_take_sent.restype = ctypes.c_size_t
        self.vtx = FakeVtx.in_dll(self.code, "fake_vtx")
        self.loss_percent = loss_percent
        self.is_armed = False
        self.is_linked = True
        self.is_transmitter_there = True
        self.is_crossfire = True
        self.has_ec = True
        self.ec_lines = []  # what the EC's console got
        self.now_ms = 0
        self.requests = collections.deque()  # (time of arrival, frame)
        self.answers = collections.deque()
        self._reply = ctypes.CFUNCTYPE(None, ctypes.POINTER(ctypes.c_uint8))(self._on_reply)
        self.code.fake_uart_reset()
        self.code.fake_vtx_power_on()
        self.code.vtx_remote_init()
        self.code.ec_settings_init(ctypes.byref(LedState(0, False)))
        self.code.ec_remote_init()
        self.code.ec_link_open(1, 0)
        self.code.vtx_control_init(ctypes.byref(Setup(0, 0, True)), 0)

    def _is_lost(self):
        return not self.is_linked or random.randrange(100) < self.loss_percent

    def _travel(self, queue, frame, duration_ms):
        if not self._is_lost():
            start = max([self.now_ms] + [arrival for arrival, _ in queue])
            queue.append((start + duration_ms, frame))

    def _on_reply(self, frame):
        self.answers = collections.deque(answer for answer in self.answers if answer[0] - self.now_ms < self.ANSWER_MS)
        self._travel(self.answers, bytes(frame[: frame[1] + 2]), self.ANSWER_MS)

    def push(self, frame):
        if frame[2:7] == TRANSMITTER_STATUS_REQUEST:
            if self.is_transmitter_there:
                self.answers.appendleft((self.now_ms, transmitter_status(self.is_linked)))
            return
        self._travel(self.requests, frame, self.REQUEST_MS)

    def pop(self):
        if self.answers and self.answers[0][0] <= self.now_ms:
            return self.answers.popleft()[1]
        return None

    def _run_ec(self):
        self.code.ec_link_poll(ctypes.byref(EcLinkInput(True, self.is_armed, 100, -70)), self.now_ms)
        self.code.ec_settings_poll(self.is_armed, self.now_ms)
        self.code.ec_remote_poll(self._reply)
        sent = ctypes.create_string_buffer(256)
        size = self.code.fake_uart_take_sent(0, sent, ctypes.c_size_t(len(sent)))
        for opcode, *_, payload in split_dan_frames(sent.raw[:size]) if self.has_ec else ():
            if opcode == self.EC_CONSOLE_LINE:
                self.ec_lines.append(payload[2:-1].decode())
                answer = dan_frame(self.ACKNOWLEDGE, 0x10, 0x40, [0, 0x10, opcode])
                self.code.fake_uart_receive(0, answer, ctypes.c_size_t(len(answer)))

    def run_ms(self, duration_ms):
        for _ in range(duration_ms):
            self.now_ms += 1
            if self.requests and self.requests[0][0] <= self.now_ms:
                frame = self.requests.popleft()[1]
                frame += bytes(64 - len(frame))
                if not self.code.vtx_remote_handle(frame, self.is_armed, self._reply):
                    self.code.ec_remote_handle(frame, self.is_armed, self.now_ms, self._reply)
            self._run_ec()
            self.code.vtx_control_poll(self.is_armed, self.now_ms)
            self.code.vtx_remote_poll(self.is_armed, self._reply)
            self.code.fake_vtx_run(self.now_ms)


class Picture:
    def __init__(self, path):
        self.path = path
        self.size = (0, 0)
        if path is not None and path.exists():
            from PIL import Image
            self.image = Image.open(path)
            self.size = self.image.size


class Radio:
    """The part of EdgeTX that the script uses. Anything else makes the script fail."""

    def __init__(self, receiver, pictures=None, seasons=None):
        self.receiver = receiver
        self.pictures = pictures  # what is in /SCRIPTS/CTMVTX/ on the SD card, None for no such folder
        self.opened = []
        self.drawn = []
        self.lua = lupa.LuaRuntime(encoding="latin-1", unpack_returned_tuples=True)
        environment = self.lua.globals()
        environment.bit32 = self.lua.execute(BIT32)
        environment.getTime = lambda: 5000 + receiver.now_ms // 10
        environment.crossfireTelemetryPush = self._push
        environment.crossfireTelemetryPop = self._pop
        environment.LCD_W, environment.LCD_H = WIDTH, HEIGHT
        for name, value in {**EVENTS, **COLORS, **FLAGS}.items():
            environment[name] = value
        environment.lcd = self.lua.table(clear=self._clear, drawText=self._text, drawFilledRectangle=self._rectangle,
                                         drawFilledTriangle=self._triangle, drawBitmap=self._bitmap,
                                         RGB=lambda r, g, b: r << 16 | g << 8 | b)
        environment.Bitmap = self.lua.table(open=self._open_picture, getSize=lambda picture: picture.size)
        code = (TOOLS / "edgetx" / "ctmvtx.lua").read_text()
        if seasons:
            code = re.sub(r"(?s)(local SEASONS = \{).*?\n\}", rf"\1 {seasons} }}", code, count=1)
        self.script = self.lua.execute(code)
        self.script.init()
        self.event()

    def _clear(self, color):
        self.drawn = [("rectangle", 0, 0, WIDTH, HEIGHT, color)]

    def _rectangle(self, x, y, w, h, color):
        assert all(isinstance(value, int) for value in (x, y, w, h))
        assert x >= 0 and y >= 0 and x + w <= WIDTH and y + h <= HEIGHT, f"{x} {y} {w} {h} is not on the screen"
        self.drawn.append(("rectangle", x, y, w, h, color))

    def _triangle(self, *arguments):
        *corners, color = arguments
        assert len(corners) == 6 and all(isinstance(value, int) for value in corners)
        assert all(0 <= x < WIDTH for x in corners[::2]) and all(0 <= y < HEIGHT for y in corners[1::2]), corners
        self.drawn.append(("triangle", *corners, color))

    def _open_picture(self, path):
        assert path.startswith("/SCRIPTS/CTMVTX/")
        self.opened.append(path)
        if self.pictures is None:
            return Picture(None)
        return Picture(self.pictures / path.removeprefix("/SCRIPTS/CTMVTX/"))

    def _bitmap(self, picture, x, y, percent):
        w, h = (side * percent // 100 for side in picture.size)
        assert x >= 0 and y >= 0 and x + w <= WIDTH and y + h <= HEIGHT
        self.drawn.append(("picture", x, y, w, h, picture))

    def _text(self, x, y, text, flags):
        assert isinstance(x, int) and isinstance(y, int)
        self.drawn.append(("text", x, y, text, flags))

    def _push(self, frame_type, payload):
        if not self.receiver.is_crossfire:
            return None
        body = bytes([frame_type]) + bytes(payload[i] for i in range(1, len(payload) + 1))
        self.receiver.push(bytes([0xEE, len(body) + 1]) + body + bytes([usb_update.crc8(body)]))
        return True

    def _pop(self):
        frame = self.receiver.pop()
        return None if frame is None else (frame[2], self.lua.table(*frame[3:-1]))

    def event(self, name=None, touch=None):
        touch_state = self.lua.table(x=touch[0], y=touch[1], tapCount=1) if touch else None
        return self.script.run(EVENTS[name] if name else 0, touch_state)

    def wait(self, seconds, until=lambda: False):
        for _ in range(int(seconds * 20)):
            self.receiver.run_ms(50)
            self.event()
            if until():
                return True
        return False

    # ------------------------------------------------------------ what a person sees and does

    def texts(self):
        return [item[3] for item in self.drawn if item[0] == "text"]

    def headline(self):
        return self.texts()[1]

    def message(self):
        return self.texts()[-1]

    def color_of(self, text):
        index = next(i for i, item in enumerate(self.drawn)
                     if item[0] == "text" and item[3] == text and item[4] >> 24 & 1)
        return self.drawn[index - 1][5]

    def tap(self, text, index=0):
        x, y = [item[1:3] for item in self.drawn if item[0] == "text" and item[3] == text and item[4] >> 24 & 1][index]
        self.event("EVT_TOUCH_TAP", (x, y + 5))
        self.event()

    def swipe(self, direction):
        self.script.run(EVENTS["EVT_TOUCH_SLIDE"], self.lua.table(**{"x": 200, "y": 100, "swipe" + direction: True}))
        self.event()

    def frame_of_the_pilot(self):
        return next(item[5] for item in self.drawn if item[0] == "rectangle" and item[1:3] == (78, 34))

    def selected(self):
        """The white frame comes right before the two triangles, the rectangle and the text of a button."""
        for frame, *_, text in zip(self.drawn, self.drawn[1:], self.drawn[2:], self.drawn[3:], self.drawn[4:]):
            if frame[0] == "rectangle" and frame[-1] == COLORS["WHITE"] and text[0] == "text" and text[4] >> 24 & 1:
                return text[3]
        return None

    def tap_color(self, number):
        index = [color for color in range(3, 75) if color != 67].index(number)
        self.event("EVT_TOUCH_TAP", (8 + index % 12 * 39 + 15, 40 + index // 12 * 32 + 15))
        self.event()

    def turn_to(self, text):
        if ("triangle", 28, 168, 52, 154, 52, 182, COLORS["WHITE"]) in self.drawn:
            self.event("EVT_VIRTUAL_NEXT_PAGE")  # from the pilots to the buttons
        for _ in range(100):
            if self.selected() == text:
                return
            self.event("EVT_VIRTUAL_NEXT")
        raise AssertionError(f"the wheel does not reach {text}")

    def choose(self, text):
        self.turn_to(text)
        self.event("EVT_VIRTUAL_ENTER")
        self.event()

    def save_picture(self, path):
        from PIL import Image, ImageDraw, ImageFont
        scale = 2
        image = Image.new("RGB", (WIDTH * scale, HEIGHT * scale))
        draw = ImageDraw.Draw(image)
        for item in self.drawn:
            if item[0] == "rectangle":
                _, x, y, w, h, color = item
                draw.rectangle((x * scale, y * scale, (x + w) * scale - 1, (y + h) * scale - 1), fill=f"#{color:06X}")
                continue
            if item[0] == "picture":
                _, x, y, w, h, picture = item
                image.paste(picture.image.resize((w * scale, h * scale)), (x * scale, y * scale))
                continue
            if item[0] == "triangle":
                corners = [(item[i] * scale, item[i + 1] * scale) for i in (1, 3, 5)]
                draw.polygon(corners, fill=f"#{item[7]:06X}")
                continue
            _, x, y, text, flags = item
            size = next((size for name, size in (("DBLSIZE", 32), ("MIDSIZE", 24), ("SMLSIZE", 12))
                         if flags & FLAGS[name]), 16)
            anchor = "ma" if flags & FLAGS["CENTER"] else "ra" if flags & FLAGS["RIGHT"] else "la"
            draw.text((x * scale, y * scale), text, fill=f"#{flags & 0xFFFFFF:06X}", anchor=anchor,
                      font=ImageFont.truetype("DejaVuSans-Bold.ttf" if flags & FLAGS["BOLD"] else "DejaVuSans.ttf",
                                              size * scale))
        image.save(path)


def is_done(radio):
    return lambda: "Done" in radio.message()


def test_channel_by_touch(library):
    radio = Radio(Receiver(library))
    assert radio.headline() == "Reading the VTX"
    radio.wait(6)
    assert radio.headline() == "E3  5665 MHz  ON" and radio.message() == "Ready", "its own channel, nothing was sent"
    assert radio.receiver.vtx.tune_count == 0
    radio.tap("5800")
    assert radio.color_of("5800") == WANTED, "on its way, not confirmed yet"
    assert radio.wait(20, is_done(radio)), radio.message()
    assert radio.receiver.vtx.transmitting_mhz == 5800
    assert radio.headline() == "F4  5800 MHz  ON"
    assert radio.color_of("5800") == CONFIRMED


def test_everything_by_wheel(library):
    radio = Radio(Receiver(library))
    radio.wait(6)
    radio.choose("5658")
    assert radio.wait(20, is_done(radio)), radio.message()
    radio.wait(6)
    radio.choose("P1")
    assert radio.wait(20, is_done(radio)), radio.message()
    assert radio.receiver.vtx.active_power_code == 0
    assert radio.headline() == "R1  5658 MHz  P1  ON"
    radio.wait(6)
    radio.choose("VTX ON")
    assert radio.wait(20, is_done(radio)), radio.message()
    assert radio.receiver.vtx.transmitting_mhz == 0 and radio.headline() == "R1  5658 MHz  P1  OFF"
    radio.wait(6)
    radio.choose("VTX OFF")
    assert radio.wait(20, is_done(radio)), radio.message()
    assert radio.receiver.vtx.transmitting_mhz == 5658
    assert "P4" not in radio.texts(), "the receiver does not allow level 4"
    assert radio.event("EVT_VIRTUAL_EXIT") == 1


def test_shows_the_current_frequency_when_opened(library):
    receiver = Receiver(library)
    radio = Radio(receiver)
    radio.wait(6)
    radio.tap("5800")
    assert radio.wait(20, is_done(radio)), radio.message()

    radio = Radio(receiver)  # closed and opened again
    radio.wait(4)
    assert radio.headline() == "F4  5800 MHz  ON" and radio.color_of("5800") == CONFIRMED, radio.texts()
    assert receiver.vtx.tune_count == 1, "only read"


def test_off_without_a_choice(library):
    radio = Radio(Receiver(library))
    radio.wait(6)
    for button, state, mhz in (("VTX ON", "OFF", 0), ("VTX OFF", "ON", 5665)):
        radio.tap(button)
        assert radio.wait(20, is_done(radio)), radio.message()
        assert radio.receiver.vtx.transmitting_mhz == mhz and radio.headline() == f"E3  5665 MHz  {state}"
        radio.wait(6)


def test_typed_frequency(library):
    radio = Radio(Receiver(library))
    radio.wait(6)
    for press in (radio.tap, radio.choose):
        press("Type MHz")
        for key in ("9", "9", "Del", "9", "9", "9", "9"):
            press(key)
        assert "9999" in radio.texts()
        press("OK")
        assert "Only 5645 to 5945" in radio.message()
        frequency = 5801 if press == radio.tap else 5777
        for key in str(frequency):
            press(key)
        press("OK")
        assert radio.wait(20, is_done(radio)), radio.message()
        assert radio.receiver.vtx.transmitting_mhz == frequency
        radio.wait(6)
    radio.tap("Type MHz")
    assert radio.event("EVT_VIRTUAL_EXIT") == 0, "back to the table first"
    assert radio.event("EVT_VIRTUAL_EXIT") == 1


def test_page_buttons(library):
    radio = Radio(Receiver(library))
    seen = []
    for _ in range(6):
        seen.append(radio.selected())
        radio.event("EVT_VIRTUAL_NEXT_PAGE")
    assert seen == ["5865", "5733", "5705", "5740", "5658", "Type MHz"] and radio.selected() == "5865"
    radio.event("EVT_VIRTUAL_PREV_PAGE")
    assert radio.selected() == "Type MHz"


def test_vtx_button(library):
    radio = Radio(Receiver(library))
    assert "VTX ?" in radio.texts()
    radio.tap("VTX ?")
    radio.wait(6)
    assert radio.headline() == "E3  5665 MHz  ON" and radio.receiver.vtx.tune_count == 0, "nothing without knowing"
    for before, after, mhz in (("ON", "OFF", 0), ("OFF", "ON", 5665)):
        assert (radio.color_of("VTX " + before) == CONFIRMED) == (before == "ON")
        radio.tap("VTX " + before)
        assert radio.color_of("VTX " + after) == WANTED
        radio.tap("VTX " + after)  # pressed twice by accident
        assert radio.wait(20, is_done(radio)), radio.message()
        assert radio.headline().endswith(after) and radio.receiver.vtx.transmitting_mhz == mhz
        radio.wait(6)


def test_leds_button(library):
    radio = Radio(Receiver(library))
    radio.wait(12)
    radio.tap("LEDs")
    for before, after, line in (("ON", "OFF", "led color 67"), ("OFF", "ON", "led color 3")):
        radio.tap("LEDs " + before)
        assert radio.color_of("LEDs " + after) == WANTED
        assert take_line(radio) == line and "LEDs " + after in radio.texts()
    radio.tap("LEDs ON")
    take_line(radio)

    radio = Radio(radio.receiver)  # closed and opened again
    radio.wait(12)
    radio.tap("LEDs")
    assert "LEDs OFF" in radio.texts(), "the receiver has remembered it"


def test_led_changes_do_not_starve_the_vtx(library):
    radio = Radio(Receiver(library))
    radio.wait(12)
    radio.tap("LEDs")
    for _ in range(8):
        radio.tap("Next color")
        radio.wait(4)
    radio.tap("Back")
    assert radio.headline() == "E3  5665 MHz  ON" and radio.color_of("VTX ON") == CONFIRMED


def take_line(radio, has_second=True):
    """The line that the EC got. One with the color and DRL's normal settings follows it."""
    assert radio.wait(20, is_done(radio)), radio.message()
    radio.wait(6)
    line, *others = radio.receiver.ec_lines
    radio.receiver.ec_lines.clear()
    assert others == ([f"led parameters {line.split()[-1]} 2 200 100"] if has_second else []), others
    return line


def test_pilots(library):
    radio = Radio(Receiver(library))
    radio.wait(12)
    radio.choose("LEDs")
    assert radio.headline() == "Season 2025   1 / 12" and "Halowalker" in radio.texts()
    assert radio.frame_of_the_pilot() == COLORS["WHITE"]
    radio.swipe("Left")
    assert radio.headline() == "Season 2025   2 / 12"
    radio.event("EVT_VIRTUAL_ENTER")
    radio.event()
    assert radio.frame_of_the_pilot() == WANTED
    assert take_line(radio) == "led color 34"
    assert radio.frame_of_the_pilot() == CONFIRMED

    radio.swipe("Right")
    assert radio.frame_of_the_pilot() == COLORS["WHITE"], "another pilot"
    radio.event("EVT_VIRTUAL_PREV")  # past the first one
    radio.event()
    assert radio.headline() == "Season 2025   12 / 12"
    for name, x in (("Halowalker", 300), ("Leviathann", 40)):  # tapping a neighbor
        radio.event("EVT_TOUCH_TAP", (x, 100))
        radio.event()
        assert name in radio.message()
    for _ in range(8):
        radio.event("EVT_VIRTUAL_NEXT")
    radio.wait(6)
    assert radio.message().startswith("Noical: Blue/Yellow X")
    radio.event("EVT_TOUCH_TAP", (170, 100))
    radio.event()
    assert take_line(radio) == "led color 56"

    radio.event("EVT_VIRTUAL_NEXT_PAGE")  # from the pilots to the buttons, and back
    radio.event()
    assert radio.selected() == "LEDs ON" and radio.message() == "Color of the LEDs: Blue/Yellow X"
    radio.event("EVT_VIRTUAL_PREV")
    radio.event()
    assert radio.selected() == "Back"
    radio.event("EVT_VIRTUAL_NEXT_PAGE")
    radio.event("EVT_VIRTUAL_NEXT")
    radio.event()
    assert radio.headline() == "Season 2025   9 / 12"
    assert radio.event("EVT_VIRTUAL_EXIT") == 0
    radio.event()
    assert radio.headline() == "E3  5665 MHz  ON"


def test_two_seasons(library):
    radio = Radio(Receiver(library), seasons='{ name = "2025", { "One", color = 3 }, { "Two", color = 4 } },'
                                             ' { name = "2026", { "Three", color = 5 } }')
    radio.tap("LEDs")
    assert radio.headline() == "Season 2026   1 / 1", "starts with the newest"
    for title in ("Season 2025   1 / 2", "Season 2025   2 / 2", "Season 2026   1 / 1"):
        radio.swipe("Left")
        assert radio.headline() == title


def test_color_page(library):
    receiver = Receiver(library)
    radio = Radio(receiver)
    radio.wait(12)
    radio.tap("LEDs")
    radio.tap("All colors")
    for number, name in ((3, "Red"), (66, "White Starlight"), (68, "Red, Dimmed"), (74, "Green/Yellow Half-Arm")):
        radio.tap_color(number)
        assert take_line(radio) == f"led color {number}"
        assert radio.message() == name
    radio.tap("Back")
    radio.choose("Next color")
    assert take_line(radio) == "led color 3", "the first one follows the last one"
    radio.choose("All colors")
    assert radio.message() == "Red", "starts at the current one"
    radio.event("EVT_VIRTUAL_NEXT")
    radio.event("EVT_VIRTUAL_ENTER")
    assert take_line(radio) == "led color 4"
    assert radio.event("EVT_VIRTUAL_EXIT") == 0
    radio.event()
    assert radio.headline().startswith("Season"), "back at the LEDs"

    for color in range(3, 75):  # the receiver takes all that the script has
        if color != 67:
            assert receiver.code.ec_settings_request(2, color, False, receiver.now_ms) == 0
            receiver.run_ms(1100)


def test_pictures_are_opened_once(library):
    radio = Radio(Receiver(library))
    radio.tap("LEDs")
    for _ in range(40):
        before = len(radio.opened)
        radio.event("EVT_VIRTUAL_NEXT")
        assert len(radio.opened) <= before + 1, "one at a time"
        radio.event()
        radio.event()
    assert len(radio.opened) == 12 == len(set(radio.opened)) and "/SCRIPTS/CTMVTX/2025/mckfpv.png" in radio.opened


def test_pilot_mode(library):
    radio = Radio(Receiver(library))
    receiver = radio.receiver
    radio.wait(6)
    radio.tap("LEDs")
    for button, line in (("Pilot mode ON", "set pilot_mode 1"), ("Pilot mode OFF", "set pilot_mode 0")):
        radio.tap(button)
        assert radio.color_of(button) == WANTED
        assert radio.wait(20, is_done(radio)) and "restarts" in radio.message(), radio.message()
        assert take_line(radio, False) == line and radio.color_of(button) == CONFIRMED
    assert radio.color_of("Pilot mode ON") != CONFIRMED
    assert receiver.vtx.tune_count == 0 and radio.event("EVT_VIRTUAL_EXIT") == 0
    assert radio.headline() == "E3  5665 MHz  ON", "back at the VTX"


def test_leds_when_it_does_not_work(library):
    receiver = Receiver(library)
    radio = Radio(receiver)
    radio.wait(6)
    radio.tap("LEDs")
    receiver.is_armed = True
    radio.tap("Pilot mode ON")
    assert radio.wait(20, lambda: "disarm" in radio.message()) and not receiver.ec_lines
    receiver.is_armed = False
    radio.wait(15)

    receiver.has_ec = False
    radio.tap("Pilot mode ON")
    assert radio.wait(20, lambda: "EC does not answer" in radio.message()), radio.message()
    assert radio.color_of("Pilot mode ON") == BUTTON
    receiver.has_ec = True
    radio.wait(6)

    receiver.code.ec_remote_handle = lambda *_: False  # firmware 1.1
    radio.tap("Next color")
    assert radio.wait(35, lambda: "1.4.0" in radio.message()), radio.message()


def test_led_steps_are_not_repeated(library):
    for _ in range(10):
        radio = Radio(Receiver(library, 30))
        radio.wait(15)
        radio.tap("LEDs")
        radio.tap("Next color")
        is_confirmed = radio.wait(45, is_done(radio))
        colors = [line for line in radio.receiver.ec_lines if line.startswith("led color")]
        assert len(colors) == 1 if is_confirmed else len(colors) <= 1


def test_bad_link(library):
    for loss in (20, 40):
        good = 0
        for _ in range(10):
            radio = Radio(Receiver(library, loss))
            radio.wait(15)
            radio.tap("5880")
            is_confirmed = radio.wait(45, is_done(radio))
            assert not is_confirmed or radio.receiver.vtx.transmitting_mhz == 5880
            assert radio.receiver.vtx.tune_count <= 1, "a repeated request may tune only once"
            good += is_confirmed
        assert good >= 8, f"{good} of 10 at {loss} % loss"
        print(f"   {loss} % loss: {good} of 10 confirmed")


def test_never_claims_what_is_not_confirmed(library):
    radio = Radio(Receiver(library))
    radio.wait(6)
    radio.receiver.is_armed = True
    radio.tap("5800")  # the script does not know yet that the model is armed
    radio.wait(10, lambda: "disarm" in radio.message())
    assert "disarm" in radio.message() and radio.receiver.vtx.tune_count == 0
    radio.wait(12)
    assert "Armed" in radio.message(), radio.message()
    radio.tap("5800")
    assert "disarm" in radio.message()
    radio.receiver.is_armed = False
    radio.wait(15)

    radio.receiver.vtx.refuses_frequencies = True
    radio.tap("5800")
    radio.wait(20, lambda: "refused" in radio.message())
    assert "refused" in radio.message()
    radio.receiver.vtx.refuses_frequencies = False
    radio.wait(6)

    radio.receiver.vtx.is_connected = False
    radio.tap("5800")
    radio.wait(20, lambda: "not answer" in radio.message())
    assert "not answer" in radio.message() and "not confirmed" in radio.headline(), radio.headline()
    radio.receiver.vtx.is_connected = True

    radio.receiver.is_linked = False
    radio.wait(40)
    assert radio.headline() == "Contact lost" and "no telemetry" in radio.message(), radio.message()


def test_says_where_the_way_ends(library):
    for missing, text in (("is_crossfire", "Set the radio's module to CRSF"),
                          ("is_transmitter_there", "transmitter does not answer"),
                          ("is_linked", "gets no telemetry from the receiver")):
        receiver = Receiver(library)
        setattr(receiver, missing, False)
        if missing != "is_linked":
            receiver.is_linked = False  # nothing gets through
        radio = Radio(receiver)
        radio.wait(6)
        assert radio.headline() == "Reading the VTX" and text in radio.message(), radio.message()
        radio.tap("5800")
        radio.wait(1)
        assert text in radio.message(), "not just that it is sending"

    receiver = Receiver(library)
    receiver.push = lambda frame, push=receiver.push: push(frame) if frame[2] == 0x2D else None  # an old receiver
    radio = Radio(receiver)
    radio.tap("5800")
    radio.wait(32)
    assert "No answer from the receiver" in radio.message(), radio.message()


def save_pictures(library, folder, pictures=None):
    radio = Radio(Receiver(library), pictures)
    radio.wait(6)
    radio.choose("5800")
    radio.wait(20, is_done(radio))
    radio.wait(6)
    radio.tap("P2")
    radio.wait(20, is_done(radio))
    radio.save_picture(folder / "vtx-table.png")
    radio.wait(6)
    radio.tap("Type MHz")
    for key in "576":
        radio.tap(key)
    radio.save_picture(folder / "vtx-keypad.png")
    radio.event("EVT_VIRTUAL_EXIT")
    radio.tap("LEDs")
    radio.tap("Pilot mode ON")
    radio.wait(20, is_done(radio))
    radio.wait(6)
    for _ in range(7):
        radio.swipe("Left")
    radio.event("EVT_VIRTUAL_ENTER")
    radio.wait(20, is_done(radio))
    radio.wait(6)
    radio.save_picture(folder / "led-page.png")
    radio.tap("All colors")
    radio.save_picture(folder / "color-page.png")


def main():
    random.seed(1)
    for test in (test_channel_by_touch, test_everything_by_wheel, test_shows_the_current_frequency_when_opened,
                 test_off_without_a_choice, test_typed_frequency, test_page_buttons,
                 test_vtx_button, test_leds_button, test_led_changes_do_not_starve_the_vtx, test_pilots,
                 test_two_seasons, test_color_page, test_pictures_are_opened_once,
                 test_pilot_mode, test_leds_when_it_does_not_work, test_led_steps_are_not_repeated, test_bad_link,
                 test_never_claims_what_is_not_confirmed, test_says_where_the_way_ends):
        test(sys.argv[1])
        print("ok", test.__name__)
    if len(sys.argv) > 2:
        save_pictures(sys.argv[1], *map(pathlib.Path, sys.argv[2:4]))


if __name__ == "__main__":
    main()
