#!/usr/bin/env python3
"""Runs the VTX script of the radio against the receiver's code and a simulated VTX, over a slow link with loss.

usage: test_vtx_script.py libvtx.so [folder for pictures of the screen [the SD card's SCRIPTS/CTMVTX folder]]

Needs `pip install lupa`, and pillow for the pictures.
"""
import collections
import ctypes
import pathlib
import random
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
FLAGS = {"CENTER": 1 << 24, "RIGHT": 1 << 25, "MIDSIZE": 1 << 26, "DBLSIZE": 1 << 27, "BOLD": 1 << 28}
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
        self.was_power_cut = False
        self.code.is_vtx_power_cut.restype = ctypes.c_bool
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
        self.code.ec_remote_poll(self._reply)
        sent = ctypes.create_string_buffer(256)
        size = self.code.fake_uart_take_sent(0, sent, ctypes.c_size_t(len(sent)))
        for opcode, *_, payload in split_dan_frames(sent.raw[:size]) if self.has_ec else ():
            if opcode == self.EC_CONSOLE_LINE:
                self.ec_lines.append(payload[2:-1].decode())
                answer = dan_frame(self.ACKNOWLEDGE, 0x10, 0x40, [0, 0x10, opcode])
                self.code.fake_uart_receive(0, answer, ctypes.c_size_t(len(answer)))

    def _follow_power_line(self):
        is_power_cut = self.code.is_vtx_power_cut()
        if is_power_cut != self.was_power_cut:
            if not is_power_cut:
                self.code.fake_vtx_power_on()
            self.vtx.is_connected = not is_power_cut
            self.was_power_cut = is_power_cut

    def run_ms(self, duration_ms):
        for _ in range(duration_ms):
            self.now_ms += 1
            if self.requests and self.requests[0][0] <= self.now_ms:
                frame = self.requests.popleft()[1]
                frame += bytes(64 - len(frame))
                if not self.code.vtx_remote_handle(frame, self.is_armed, self._reply):
                    self.code.ec_remote_handle(frame, self.is_armed, self.now_ms, self._reply)
            self._run_ec()
            self._follow_power_line()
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

    def __init__(self, receiver, pictures=None):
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
        self.script = self.lua.execute((TOOLS / "edgetx" / "ctmvtx.lua").read_text())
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
        index = next(i for i, item in enumerate(self.drawn) if item[0] == "text" and item[3] == text and item[4] >> 24 & 1)
        return self.drawn[index - 1][5]

    def tap(self, text, index=0):
        x, y = [item[1:3] for item in self.drawn if item[0] == "text" and item[3] == text and item[4] >> 24 & 1][index]
        self.event("EVT_TOUCH_TAP", (x, y + 5))
        self.event()

    def swipe(self, direction):
        self.script.run(EVENTS["EVT_TOUCH_SLIDE"], self.lua.table(**{"x": 200, "y": 100, "swipe" + direction: True}))
        self.event()

    def frame_of_the_pilot(self):
        return next(item[5] for item in self.drawn if item[0] == "rectangle" and item[1:3] == (148, 34))

    def selected(self):
        """The white frame comes right before the button and its text."""
        index = next(i for i, item in enumerate(self.drawn) if item[0] == "rectangle" and item[-1] == COLORS["WHITE"])
        return next(item[3] for item in self.drawn[index:] if item[0] == "text")

    def turn_to(self, text):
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
            size = 32 if flags & FLAGS["DBLSIZE"] else 24 if flags & FLAGS["MIDSIZE"] else 16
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
    radio.choose("OFF")
    assert radio.wait(20, is_done(radio)), radio.message()
    assert radio.receiver.vtx.transmitting_mhz == 0 and radio.headline() == "R1  5658 MHz  P1  OFF"
    assert "OFF again" in radio.message()
    radio.wait(6)
    radio.choose("ON")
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
    for button, mhz in (("OFF", 0), ("ON", 5665)):
        radio.tap(button)
        assert radio.wait(20, is_done(radio)), radio.message()
        assert radio.receiver.vtx.transmitting_mhz == mhz and radio.headline() == f"E3  5665 MHz  {button}"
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


def test_off_twice_cuts_the_power(library):
    radio = Radio(Receiver(library))
    radio.wait(6)
    radio.tap("5800")
    assert radio.wait(20, is_done(radio)), radio.message()
    radio.wait(6)
    radio.tap("OFF")
    assert radio.wait(20, is_done(radio)) and radio.receiver.vtx.is_connected
    radio.tap("OFF")
    assert radio.wait(20, lambda: "has no power" in radio.message()), radio.message()
    assert not radio.receiver.vtx.is_connected
    assert radio.headline() == "Video power cut" and radio.color_of("OFF") == CONFIRMED
    radio.wait(20)
    assert "ON brings it back" in radio.message(), radio.message()

    radio.tap("5880")
    assert radio.wait(20, lambda: "Switch the video on first" in radio.message()), radio.message()
    radio.tap("LEDs")
    radio.tap("Mode ON")
    radio.wait(6)
    assert not radio.receiver.ec_lines, "the EC would restart without its OSD chip"
    radio.event("EVT_VIRTUAL_EXIT")

    radio.tap("ON")
    assert radio.wait(25, is_done(radio)), radio.message()
    assert radio.headline() == "F4  5800 MHz  ON" and radio.receiver.vtx.transmitting_mhz == 5800


def take_look(radio):
    assert radio.wait(20, is_done(radio)), radio.message()
    lines = list(radio.receiver.ec_lines)
    radio.receiver.ec_lines.clear()
    radio.wait(6)
    assert len(lines) == 1, f"nothing may follow a custom color: {lines}"
    return lines[0]


def test_pilot_page(library):
    radio = Radio(Receiver(library))
    radio.wait(6)
    radio.choose("Pilots")
    assert radio.headline() == "Season 2025   1 / 12" and "Halowalker" in radio.texts()
    radio.swipe("Left")
    assert radio.headline() == "Season 2025   2 / 12"
    radio.event("EVT_VIRTUAL_ENTER")
    radio.event()
    assert radio.frame_of_the_pilot() == WANTED
    assert take_look(radio) == "led custom_color 0 1 255 80 255 0 255 255 255"
    assert radio.frame_of_the_pilot() == CONFIRMED

    radio.swipe("Right")
    assert radio.frame_of_the_pilot() == COLORS["WHITE"], "another pilot"
    radio.event("EVT_VIRTUAL_PREV")  # past the first one
    radio.event()
    assert radio.headline() == "Season 2025   12 / 12"
    for name, x in (("Halowalker", 400), ("Leviathann", 60)):  # tapping a neighbor
        radio.event("EVT_TOUCH_TAP", (x, 100))
        radio.event()
        assert name in radio.texts()
    radio.event("EVT_VIRTUAL_NEXT_PAGE")  # there is only one season
    radio.event()
    assert radio.headline() == "Season 2025   1 / 12"
    for _ in range(7):
        radio.event("EVT_VIRTUAL_NEXT")
    radio.event("EVT_TOUCH_TAP", (240, 100))
    radio.event()
    assert take_look(radio) == "led custom_color 0 1 255 0 110 255 255 150 0", "arms and body differ"
    assert radio.event("EVT_VIRTUAL_EXIT") == 0
    radio.event()
    assert radio.headline() == "E3  5665 MHz  ON"

    radio.tap("LEDs")
    radio.tap("Pilots")
    assert radio.headline() == "Season 2025   8 / 12"
    radio.event("EVT_VIRTUAL_EXIT")
    radio.event()
    assert radio.headline() == "LEDs and pilot mode", "back to where it was opened"


def test_pictures_are_opened_once(library):
    radio = Radio(Receiver(library))
    radio.tap("Pilots")
    for _ in range(40):
        before = len(radio.opened)
        radio.event("EVT_VIRTUAL_NEXT")
        assert len(radio.opened) <= before + 1, "one at a time"
        radio.event()
        radio.event()
    assert len(radio.opened) == 12 == len(set(radio.opened)) and "/SCRIPTS/CTMVTX/2025/mckfpv.png" in radio.opened


def test_led_page(library):
    radio = Radio(Receiver(library))
    receiver = radio.receiver
    radio.wait(6)
    radio.tap("LEDs")
    assert radio.headline() == "LEDs and pilot mode"

    color, brightness, pattern, speed = range(4)  # the rows
    radio.tap("Set", speed)
    assert radio.wait(20, is_done(radio)) and receiver.ec_lines.pop() == "led parameters 3 2 255 100"
    radio.wait(6)
    radio.tap("-", color)  # not below 3
    radio.tap("+", color)
    radio.tap("Set", color)
    assert radio.wait(20, is_done(radio)) and receiver.ec_lines.pop() == "led color 4" and not receiver.ec_lines
    radio.wait(6)

    for _ in range(5):
        radio.tap("-", brightness)
    radio.tap("Set", brightness)
    assert take_look(radio) == "led custom_color 0 1 255 128 0 85 128 0 85", "half of Halowalker"
    radio.tap("-", pattern)  # not below 1
    radio.tap("+", pattern)
    radio.tap("Set", pattern)
    assert take_look(radio) == "led custom_color 0 2 255 128 0 85 128 0 85"
    for _ in range(12):
        radio.tap("+", pattern)
    for _ in range(25):
        radio.tap("-", speed)
    radio.tap("Set", speed)
    assert radio.wait(20, is_done(radio)) and receiver.ec_lines.pop() == "led parameters 0 2 255 5", \
        "the second number is never the pattern, because 0 and 5 keep the LEDs dark"
    radio.wait(6)

    radio.tap("LEDs OFF")
    assert radio.color_of("LEDs OFF") == WANTED
    assert take_look(radio) == "led custom_color 0 1 255 0 0 0 0 0 0" and radio.color_of("LEDs OFF") == CONFIRMED
    radio.tap("Set", brightness)
    assert take_look(radio) == "led custom_color 0 10 255 128 0 85 128 0 85", "the last pattern"
    assert radio.color_of("LEDs OFF") == BUTTON, "on again"

    for _ in range(2):  # the same button twice is not a repeated request
        radio.choose("Next color")
        assert radio.wait(20, is_done(radio)), radio.message()
        assert receiver.ec_lines.pop() == "led advance" and not receiver.ec_lines
        radio.wait(6)

    for button, line in (("Mode ON", "set pilot_mode 1"), ("Mode OFF", "set pilot_mode 0")):
        radio.tap(button)
        assert radio.color_of(button) == WANTED
        assert radio.wait(20, is_done(radio)) and "restarts" in radio.message(), radio.message()
        assert receiver.ec_lines.pop() == line and radio.color_of(button) == CONFIRMED
        radio.wait(6)
    assert radio.color_of("Mode ON") != CONFIRMED
    assert receiver.vtx.tune_count == 0 and radio.event("EVT_VIRTUAL_EXIT") == 0
    assert radio.headline() == "E3  5665 MHz  ON", "back at the VTX"


def test_led_page_when_it_does_not_work(library):
    receiver = Receiver(library)
    radio = Radio(receiver)
    radio.wait(6)
    radio.tap("LEDs")
    receiver.is_armed = True
    radio.tap("Mode ON")
    assert radio.wait(20, lambda: "disarm" in radio.message()) and not receiver.ec_lines
    receiver.is_armed = False
    radio.wait(15)

    receiver.has_ec = False
    radio.tap("Mode ON")
    assert radio.wait(20, lambda: "EC does not answer" in radio.message()), radio.message()
    assert radio.color_of("Mode ON") == BUTTON
    receiver.has_ec = True
    radio.wait(6)

    receiver.code.ec_remote_handle = lambda *_: False  # firmware 1.1
    radio.tap("Next color")
    assert radio.wait(35, lambda: "1.3.1" in radio.message()), radio.message()


def test_led_steps_are_not_repeated(library):
    for _ in range(10):
        radio = Radio(Receiver(library, 30))
        radio.wait(15)
        radio.tap("LEDs")
        radio.tap("Next color")
        is_confirmed = radio.wait(45, is_done(radio))
        assert len(radio.receiver.ec_lines) == 1 if is_confirmed else len(radio.receiver.ec_lines) <= 1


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
    radio.tap("Mode ON")
    radio.wait(20, is_done(radio))
    radio.save_picture(folder / "led-page.png")
    radio.tap("Pilots")
    for _ in range(7):
        radio.swipe("Left")
    radio.event("EVT_VIRTUAL_ENTER")
    radio.wait(20, is_done(radio))
    radio.save_picture(folder / "pilot-page.png")


def main():
    random.seed(1)
    for test in (test_channel_by_touch, test_everything_by_wheel, test_shows_the_current_frequency_when_opened,
                 test_off_without_a_choice, test_typed_frequency, test_page_buttons,
                 test_off_twice_cuts_the_power, test_pilot_page, test_pictures_are_opened_once,
                 test_led_page, test_led_page_when_it_does_not_work, test_led_steps_are_not_repeated, test_bad_link,
                 test_never_claims_what_is_not_confirmed, test_says_where_the_way_ends):
        test(sys.argv[1])
        print("ok", test.__name__)
    if len(sys.argv) > 2:
        save_pictures(sys.argv[1], *map(pathlib.Path, sys.argv[2:4]))


if __name__ == "__main__":
    main()
