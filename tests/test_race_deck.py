#!/usr/bin/env python3
"""Runs DRL Race Deck, the script of the radio, against the receiver's code and a simulated VTX, over a slow link with loss.

usage: test_race_deck.py libvtx.so [folder for pictures of the screen [the SD card's SCRIPTS/RACEDECK folder]]

Without that folder, the pilots of SEASONS are on the SD card, but their pictures cannot be read.

Needs `pip install lupa pillow`.
"""
import collections
import ctypes
import pathlib
import random
import re
import sys

import lupa

from dan_frames import dan_frame, split_dan_frames
from fake_screen import COLORS, SCREENS, Screen
from test_uploaders import BIT32, TOOLS, usb_update

sys.path.insert(0, str(TOOLS / "edgetx"))
from make_sd_card import color_folders

# In EdgeTX 2.6.0 for the TX16S. The numbers do not matter, only that they are different.
EVENTS = {name: number for number, name in enumerate(
    ("EVT_VIRTUAL_NEXT", "EVT_VIRTUAL_PREV", "EVT_VIRTUAL_NEXT_PAGE", "EVT_VIRTUAL_PREV_PAGE", "EVT_VIRTUAL_ENTER",
     "EVT_VIRTUAL_EXIT", "EVT_TOUCH_TAP", "EVT_TOUCH_FIRST", "EVT_TOUCH_SLIDE"), start=1)}
BUTTON, WANTED, CONFIRMED = 0x2E3037, 0xD0AC10, 0x2ECC71  # what the script makes of them with lcd.RGB
LED_OFF = 0x1C1D22
SD_FOLDER = "/SCRIPTS/RACEDECK/"
PILOTS = {"ChrisM": 3, "MCKFPV": 10, "Halowalker": 16, "Headsup": 20, "MrChaus": 30, "Leviathann": 33, "Killian": 35,
          "Pawelos": 40, "Noical": 53, "AlexFPV": 54, "Propsicle": 62, "Amari": 66}
SEASONS = {"2025": {color_folders()[color]: [name + ".png"] for name, color in PILOTS.items()}}


def folders_on(path):
    """A real folder in the form of SEASONS."""
    return {season.name: {color.name: [file.name for file in color.iterdir()] for color in season.iterdir()}
            for season in path.iterdir() if season.is_dir()}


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


class Radio(Screen):
    """The part of EdgeTX that the script uses. Anything else makes the script fail."""

    def __init__(self, receiver, seasons=SEASONS, pictures=None, screen=None):
        self.receiver = receiver
        if screen:
            self.width, self.height, self.font_scale = screen
        self.pictures = pictures  # the folder with real pictures, if there is one
        self.sd_card = {"drone.png": None, "._drone.png": None, **seasons}
        self.opened = []
        self.lua = lupa.LuaRuntime(encoding="latin-1", unpack_returned_tuples=True)
        super().__init__(self.lua)
        environment = self.lua.globals()
        environment.bit32 = self.lua.execute(BIT32)
        environment.getTime = lambda: 5000 + receiver.now_ms // 10
        environment.crossfireTelemetryPush = self._push
        environment.crossfireTelemetryPop = self._pop
        for name, value in EVENTS.items():
            environment[name] = value
        environment.Bitmap = self.lua.table(open=self._open_picture, getSize=lambda picture: picture.size)
        environment.dir = self._dir
        environment.fstat = self._fstat
        self.script = self.lua.execute((TOOLS / "edgetx" / "racedeck.lua").read_text())
        self.script.init()
        self.event()

    def _on_sd_card(self, path):
        """A folder is a dictionary or a list, a file is None."""
        assert (path + "/").startswith(SD_FOLDER)
        place = self.sd_card
        for name in filter(None, (path + "/").removeprefix(SD_FOLDER).split("/")):
            if not isinstance(place, dict) or name not in place:
                return None
            place = place[name]
        return place

    def _dir(self, path):
        """Like the FatFs of EdgeTX, which finds nothing when the path ends with a slash."""
        names = iter([] if path.endswith("/") else [*(self._on_sd_card(path) or ())])
        return lambda *_: next(names, None)

    def _fstat(self, path):
        return self.lua.table(size=0, attrib=0x20 if self._on_sd_card(path) is None else 0x10)

    def _open_picture(self, path):
        self.opened.append(path)
        if path == SD_FOLDER + "drone.png":
            return Picture(TOOLS / "edgetx" / "drone.png")
        if self.pictures is None:
            return Picture(None)
        return Picture(self.pictures / path.removeprefix(SD_FOLDER))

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

    def color_places(self):
        """Of the grid on the page with all colors: two halves of the same size, side by side."""
        items = [item for item in self.drawn if item[0] == "rectangle"]
        return [(a[1], a[2], a[3] + b[3], a[4]) for a, b in zip(items, items[1:])
                if a[2] == b[2] and a[1] + a[3] == b[1] and a[4] == b[4] and b[3] - a[3] in (0, 1)]

    def swipe(self, direction):
        self.script.run(EVENTS["EVT_TOUCH_SLIDE"], self.lua.table(**{"x": 200, "y": 100, "swipe" + direction: True}))
        self.event()

    def pilots(self):
        """The visible ones, with the color of the frame."""
        frames, pilots = {}, {}
        for item in self.drawn:
            if item[0] == "rectangle" and item[3:5] == (75, 95):
                frames[item[1] + 2, item[2] + 2] = item[5]
            if item[0] == "text" and item[4] >> 29 & 3:  # small, or tiny for a long name
                pilots[item[3]] = frames.get((item[1] - 35, item[2] - 76))
        return pilots

    def selected(self):
        """The white frame comes right before the two triangles, the rectangle and the text of a button."""
        for frame, *_, text in zip(self.drawn, self.drawn[1:], self.drawn[2:], self.drawn[3:], self.drawn[4:]):
            if frame[0] == "rectangle" and frame[-1] == COLORS["WHITE"] and text[0] == "text" and text[4] >> 24 & 1:
                return text[3]
        return None

    def tap_color(self, number):
        index = [color for color in range(3, 75) if color != 67].index(number)
        self.event("EVT_TOUCH_TAP", (246 + index % 9 * 26 + 10, 38 + index // 9 * 25 + 10))
        self.event()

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


def is_done(radio):
    """The message is gone as soon as it worked. When it did not, there is another one."""
    others = ("Sending", "Waiting", "No answer", "The change", "The EC", "The VTX", "Refused")
    return lambda: not radio.message().startswith(others)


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
    radio.event("EVT_VIRTUAL_ENTER")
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
        if button == "VTX ON":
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


def test_enter_by_accident(library):
    """Right after opening the script, for example by pressing ENTER twice in the menu."""
    radio = Radio(Receiver(library))
    radio.event("EVT_VIRTUAL_ENTER")
    radio.event()
    assert "try again" in radio.message()
    radio.wait(6)
    assert radio.selected() == "5665", "the channel that is set"
    radio.event("EVT_VIRTUAL_ENTER")
    radio.wait(20)
    assert radio.receiver.vtx.transmitting_mhz == 5665

    radio.tap("Type MHz")
    for key in "5801":
        radio.tap(key)
    radio.tap("OK")
    assert radio.wait(20, is_done(radio)), radio.message()
    radio = Radio(radio.receiver)
    radio.wait(6)
    assert radio.selected() == "Type MHz", "it is not in the table"


def test_long_names(library):
    """On the original screen too, nothing lies over something else."""
    names = ["AlexanderTheGreatFPV.png", "Bob.png", "\u00c4\u00d6\u00dc\u00c4\u00d6\u00dc\u00c4\u00d6\u00dc\u00c4\u00d6\u00dc.png", "\x80" * 40 + ".png"]
    seasons = {"DRL World Championship 2024": {}, "A season with a very long name": {"23 x": names}}
    radio = Radio(Receiver(library), seasons)
    radio.wait(12)
    radio.tap("LEDs")
    check_texts(radio)
    for _ in seasons:
        radio.event("EVT_VIRTUAL_ENTER")
        radio.event()
        for _ in range(6):
            check_texts(radio)
            radio.event("EVT_VIRTUAL_NEXT")
            radio.event()
        radio.event("EVT_VIRTUAL_EXIT")
        radio.event("EVT_VIRTUAL_NEXT")
        radio.event()
    radio.tap("All colors")
    for _ in range(73):
        radio.event("EVT_VIRTUAL_NEXT")
        radio.event()
        check_texts(radio)


def test_vtx_button(library):
    radio = Radio(Receiver(library))
    assert "VTX ?" in radio.texts()
    radio.tap("VTX ?")
    radio.wait(6)
    assert radio.headline() == "E3  5665 MHz  ON" and radio.receiver.vtx.tune_count == 0, "nothing without knowing"
    for before, after, mhz in (("ON", "OFF", 0), ("OFF", "ON", 5665)):
        assert (radio.color_of("VTX " + before) == CONFIRMED) == (before == "ON")
        radio.tap("VTX " + before)
        if before == "ON":  # once can be an accident
            assert "Press again" in radio.message() and "VTX ON" in radio.texts()
            radio.wait(6)
            assert radio.receiver.vtx.transmitting_mhz == 5665 and "Press again" not in radio.message()
            radio.tap("VTX ON")
            radio.event("EVT_VIRTUAL_NEXT")
            radio.tap("VTX ON")
            assert "Press again" in radio.message(), "something else came between"
            radio.tap("VTX ON")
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
    for state in ("ON", "OFF") * 4:
        radio.tap("LEDs " + state)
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
    white = COLORS["WHITE"]
    radio = Radio(Receiver(library))
    radio.wait(12)
    radio.choose("LEDs")
    assert radio.headline() == "Seasons and LEDs" and radio.selected() == "2025"
    radio.event("EVT_VIRTUAL_ENTER")
    radio.event()
    assert radio.headline() == "Season 2025   1 / 12"
    assert radio.pilots() == {"AlexFPV": white, "Amari": None, "ChrisM": None,
                              "Halowalker": None, "Headsup": None, "Killian": None}, "in alphabetical order"
    assert radio.message().startswith("AlexFPV: Red/Blue Half-Arm.")
    radio.tap("Halowalker")
    radio.wait(6)
    assert radio.headline() == "Season 2025   4 / 12" and radio.pilots()["Halowalker"] == white
    assert not radio.receiver.ec_lines, "the first tap only shows it"
    radio.tap("Halowalker")
    assert radio.pilots()["Halowalker"] == WANTED == radio.color_of("Set color") and radio.message() == "Sending"
    assert take_line(radio) == "led color 16"
    assert radio.pilots()["Halowalker"] == CONFIRMED == radio.color_of("Set color")

    for _ in range(3):  # the wheel moves the list
        radio.event("EVT_VIRTUAL_NEXT")
    radio.event()
    assert radio.headline() == "Season 2025   7 / 12"
    assert list(radio.pilots()) == ["Halowalker", "Headsup", "Killian", "Leviathann", "MCKFPV", "MrChaus"]
    radio.swipe("Up")
    assert list(radio.pilots()) == ["Leviathann", "MCKFPV", "MrChaus", "Noical", "Pawelos", "Propsicle"]
    radio.tap("Propsicle")
    radio.tap("Set color")
    assert take_line(radio) == "led color 62"
    radio.swipe("Down")
    radio.swipe("Down")
    assert "AlexFPV" in radio.pilots() and "Propsicle" not in radio.pilots()
    radio.event("EVT_VIRTUAL_PREV")
    radio.event()
    assert "Propsicle" in radio.pilots(), "the wheel goes on where it was"
    radio.event("EVT_VIRTUAL_NEXT_PAGE")
    radio.event()
    assert radio.selected() == "Set color"

    radio.tap("Back")
    assert radio.headline() == "Seasons and LEDs" and radio.message() == "Color of the LEDs: White Disco"
    radio.tap("2025")
    assert radio.pilots()["Propsicle"] == CONFIRMED, "starts at the one that the LEDs have"
    for headline in ("Seasons and LEDs", "E3  5665 MHz  ON"):
        assert radio.event("EVT_VIRTUAL_EXIT") == 0
        radio.event()
        assert radio.headline() == headline


def test_folders_of_the_sd_card(library):
    many = {str(year): {} for year in range(2010, 2022)}
    radio = Radio(Receiver(library), {
        **many,
        "2026": {"60 whatever": ["Two.JPG", "._Two.JPG", "readme.txt", "One.png"], "3": ["Dots.in.name.png"],
                 "67 dark": ["No.png"], "999": ["No.png"], "Red": ["No.png"], "1 file.txt": None, ".hidden": []},
        "Empty": {}})
    radio.wait(12)
    radio.tap("LEDs")
    seasons = [text for text in radio.texts() if text in ("2026", "Empty", *many)]
    assert seasons == ["Empty", "2026", "2021", "2020", "2019", "2018", "2017", "2016"], "the newest first, two columns"
    radio.tap("2026")
    assert list(radio.pilots()) == ["Dots.in.name", "One", "Two"]
    radio.tap("Two")
    assert radio.message().startswith("Two: Lime Green/White X.")
    radio.tap("Back")
    radio.tap("Empty")
    assert radio.headline() == "Season Empty   0 / 0" and radio.message() == "No pictures in Empty/<color>/"
    assert "Set color" not in radio.texts() and radio.selected() == "Back"
    radio.event("EVT_VIRTUAL_NEXT")
    radio.event("EVT_VIRTUAL_ENTER")
    radio.event()
    assert radio.headline() == "Seasons and LEDs"
    radio.swipe("Up")
    assert "2010" in radio.texts() and "Empty" not in radio.texts()

    radio = Radio(Receiver(library), {})
    radio.wait(12)
    radio.tap("LEDs")
    assert radio.message() == "No seasons in /SCRIPTS/RACEDECK" and radio.selected() == "LEDs ON"


def test_folders_for_all_colors(library):
    """Those of "New season" in the zip, with a pilot in each."""
    folders = color_folders()
    names = [folder[3:] for folder in folders.values()]
    assert len(folders) == 71 == len(set(names)), "no name twice"
    assert folders[54] == "54 Red-Blue Half-Arm (body and inner arms swap colors with outer arms)"
    assert all(re.fullmatch(r"[\w ,()-]+", name) for name in names), "allowed on an SD card"
    season = {folder: [f"Pilot {number:02}.png"] for number, folder in folders.items()}
    radio = Radio(Receiver(library), {"2026": season})
    radio.wait(12)
    radio.tap("LEDs")
    radio.tap("2026")
    for place, folder in enumerate(folders.values(), start=1):
        assert radio.headline() == f"Season 2026   {place} / 71"
        assert folder[3:].startswith(radio.message().split(": ")[1].split(".  ")[0].replace("/", "-") + " (")
        radio.event("EVT_VIRTUAL_NEXT")
        radio.event()


def test_color_page(library):
    receiver = Receiver(library)
    radio = Radio(receiver)
    radio.wait(12)
    radio.tap("LEDs")
    radio.tap("All colors")
    for number, name in ((66, "White Starlight"), (68, "Red, Dimmed"), (74, "Green/Yellow Half-Arm"), (3, "Red")):
        radio.tap_color(number)
        assert radio.message().startswith(name + ".")
        radio.wait(6)
        assert not receiver.ec_lines, "the first tap only shows it"
        assert radio.color_of("Set color") == BUTTON
        if number < 70:
            radio.tap_color(number)
        else:
            radio.tap("Set color")
        assert radio.color_of("Set color") == WANTED and radio.message() == "Sending"
        assert take_line(radio) == f"led color {number}"
        assert radio.color_of("Set color") == CONFIRMED
    radio.tap("Back")
    radio.choose("All colors")
    assert radio.message().startswith("Red."), "starts at the current one"
    radio.event("EVT_VIRTUAL_NEXT")
    radio.event("EVT_VIRTUAL_ENTER")
    radio.event()
    assert radio.message() == "Sending"
    radio.event("EVT_VIRTUAL_NEXT")
    radio.event()
    assert radio.message().startswith("Red Half-Arm."), "the message is gone when the wheel turns"
    assert take_line(radio) == "led color 4"
    radio.event("EVT_VIRTUAL_NEXT_PAGE")
    radio.event()
    assert radio.message().startswith("Purple.")
    assert radio.event("EVT_VIRTUAL_EXIT") == 0
    radio.event()
    assert radio.headline() == "Seasons and LEDs"

    for color in range(3, 75):  # the receiver takes all that the script has
        if color != 67:
            assert receiver.code.ec_settings_request(2, color, False, receiver.now_ms) == 0
            receiver.run_ms(1100)


def test_pictures_are_opened_once(library):
    radio = Radio(Receiver(library))
    radio.tap("LEDs")
    radio.tap("2025")
    for _ in range(40):
        before = len(radio.opened)
        radio.event("EVT_VIRTUAL_NEXT")
        assert len(radio.opened) <= before + 1, "one at a time"
        for _ in range(6):
            radio.event()
    assert len(radio.opened) == 13 == len(set(radio.opened)), "the drone and 12 pilots"
    assert SD_FOLDER + "2025/10 Violet (steady)/MCKFPV.png" in radio.opened


def test_drone_preview(library):
    radio = Radio(Receiver(library))
    radio.tap("LEDs")
    radio.tap("All colors")

    def lit():  # the colors under the holes of the picture: two halves of four arms, five pieces of the body
        picture = next(i for i, item in enumerate(radio.drawn) if item[0] == "picture")
        assert radio.drawn[picture][1:5] == (0, 33, 240, 170), "below the title, above the buttons"
        colors = [item[-1] for item in radio.drawn[picture - 21:picture]]
        return colors[0:16:2], colors[16:]

    red, blue, yellow, white = 0xD00000, 0x0068FF, 0xD0B800, 0xFFFFFF
    for number, *looks in ((3, ([red] * 8, [red] * 5)),
                           (4, ([red] * 8, [white] * 5), ([red] * 8, [LED_OFF] * 5)),
                           (53, ([blue] * 8, [yellow] * 5), ([yellow] * 8, [blue] * 5)),
                           (54, ([red, blue] * 4, [red] * 5), ([blue, red] * 4, [blue] * 5)),
                           (56, ([blue] * 2 + [yellow] * 4 + [blue] * 2, [yellow] * 5),
                                ([yellow] * 2 + [blue] * 4 + [yellow] * 2, [blue] * 5))):
        radio.tap_color(number)
        seen = []
        for _ in range(8):
            radio.wait(0.2)
            if lit() not in seen:
                seen.append(lit())
        assert sorted(seen) == sorted(looks), number
    assert radio.opened.count(SD_FOLDER + "drone.png") == 1


def test_pilot_mode(library):
    radio = Radio(Receiver(library))
    receiver = radio.receiver
    radio.wait(6)
    radio.tap("LEDs")
    for button, line in (("Pilot mode ON", "set pilot_mode 1"), ("Pilot mode OFF", "set pilot_mode 0")):
        radio.tap(button)
        assert radio.color_of(button) == WANTED
        assert radio.wait(20, is_done(radio)), radio.message()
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
    radio.tap("LEDs ON")
    assert radio.wait(35, lambda: "1.4.0" in radio.message()), radio.message()


def test_led_steps_are_not_repeated(library):
    for _ in range(10):
        radio = Radio(Receiver(library, 30))
        radio.wait(15)
        radio.wait(60, lambda: radio.headline() != "Reading the VTX")
        radio.tap("LEDs")
        radio.tap("2025")
        radio.event("EVT_VIRTUAL_ENTER")  # the first pilot
        is_confirmed = radio.wait(45, is_done(radio))
        colors = [line for line in radio.receiver.ec_lines if line.startswith("led color")]
        assert len(colors) == 1 if is_confirmed else len(colors) <= 1


def test_bad_link(library):
    for loss in (20, 40):
        good = 0
        for _ in range(10):
            radio = Radio(Receiver(library, loss))
            radio.wait(15)
            radio.wait(60, lambda: radio.headline() != "Reading the VTX")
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
        radio.wait(6)
        assert text in radio.message(), "not just to try again"

    receiver = Receiver(library)
    receiver.push = lambda frame, push=receiver.push: push(frame) if frame[2] == 0x2D else None  # an old receiver
    radio = Radio(receiver)
    radio.wait(32)
    assert "No answer from the receiver" in radio.message(), radio.message()


def check_texts(radio):
    """All of them are on the screen, none lies over another one."""
    places = radio.text_places()
    for text, (left, top, right, bottom) in places:
        assert left >= 0 and top >= 0 and right <= radio.width and bottom <= radio.height, text
    for index, (text, a) in enumerate(places):
        for other, b in places[index + 1:]:
            assert a[2] <= b[0] or b[2] <= a[0] or a[3] <= b[1] or b[3] <= a[1], f"{text} lies over {other}"


def test_other_screens(library):
    """Every page on the screens of other radios. Fake_screen refuses what is drawn outside."""
    for screen in SCREENS:
        radio = Radio(Receiver(library), {**SEASONS, **{str(year): {} for year in range(2010, 2020)}}, screen=screen)
        check_texts(radio)
        radio.wait(12)
        radio.tap("5800")
        assert radio.wait(20, is_done(radio)) and radio.receiver.vtx.transmitting_mhz == 5800, radio.message()
        radio.wait(6)
        radio.tap("P2")
        assert radio.wait(20, is_done(radio)), radio.message()
        assert radio.headline() == "F4  5800 MHz  P2  ON"
        check_texts(radio)
        radio.tap("Type MHz")
        for key in "5777":
            radio.tap(key)
        check_texts(radio)
        radio.tap("OK")
        assert radio.wait(20, is_done(radio)) and radio.receiver.vtx.transmitting_mhz == 5777, radio.message()
        radio.wait(6)
        radio.tap("LEDs")
        check_texts(radio)
        radio.tap("2025")
        check_texts(radio)
        for name in ("Headsup", "Amari"):
            radio.tap(name)
            assert radio.message().startswith(name + ": "), radio.message()
        for _ in range(12):
            radio.event("EVT_VIRTUAL_NEXT")
            radio.event()
            check_texts(radio)
        radio.tap("Set color")
        assert take_line(radio).startswith("led color ")
        radio.tap("Back")
        radio.tap("All colors")
        for _ in range(73):
            radio.event("EVT_VIRTUAL_NEXT")
            radio.event()
            check_texts(radio)
        corners, messages = [], []
        for right, down, order in ((1, 1, range(70, -1, -1)), (0, 0, [*range(1, 71), 0])):
            for index in order:  # by touch, at two corners of each color on the screen
                x, y, w, h = radio.color_places()[index]
                radio.event("EVT_TOUCH_TAP", (x + right * (w - 1), y + down * (h - 1)))
                radio.event()
                corners.append((right, index))
                messages.append(radio.message().split(".")[0])
        names = dict(zip(corners, messages))
        assert len(set(messages)) == 71 and all(names[1, index] == names[0, index] for index in range(71))
        radio.tap("Back")
        assert radio.headline() == "Seasons and LEDs"


def test_black_and_white_screen(library):
    radio = Radio(Receiver(library))
    environment = radio.lua.globals()
    environment.lcd.RGB, environment.lcd.clear, environment.LCD_W, environment.LCD_H = None, radio.drawn.clear, 128, 64
    script = radio.lua.execute((TOOLS / "edgetx" / "racedeck.lua").read_text())
    assert script.run(0) == 0 and "Needs a color screen" in radio.texts()
    assert script.run(EVENTS["EVT_VIRTUAL_EXIT"]) == 1


def save_pictures(library, folder, pictures=None):
    radio = Radio(Receiver(library), folders_on(pictures) if pictures else SEASONS, pictures)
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
    radio.save_picture(folder / "led-page.png")
    radio.tap("2025")
    radio.event("EVT_VIRTUAL_ENTER")
    radio.wait(20, is_done(radio))
    radio.wait(6.3)
    radio.save_picture(folder / "pilot-page.png")
    radio.tap("Back")
    radio.tap("All colors")
    radio.tap_color(56)
    radio.tap_color(56)
    radio.wait(20, is_done(radio))
    radio.wait(6)
    radio.wait(0.35)  # the other half of the pattern
    radio.save_picture(folder / "color-page.png")


def save_pattern_guide(library, path):
    """What the script shows for each color, at both steps of its pattern."""
    from PIL import Image, ImageDraw, ImageFont
    columns, width, height, drone = 4, 420, 176, (200, 141)
    folders = color_folders()
    guide = Image.new("RGB", (columns * width, -(-len(folders) // columns) * height), "#0A0A0C")
    draw = ImageDraw.Draw(guide)
    radio = Radio(Receiver(library))
    radio.tap("LEDs")
    radio.tap("All colors")
    for place, (number, folder) in enumerate(folders.items()):
        x, y = place % columns * width, place // columns * height
        name, description = folder.rstrip(")").split(" (")
        radio.tap_color(number)
        for step in (0,) if description == "steady" else (0, 1):
            while radio.lua.globals().getTime() // 35 % 2 != step:
                radio.wait(0.05)
            radio.save_picture(path)
            picture = Image.open(path).crop((0, 66, 480, 404)).resize(drone)
            guide.paste(picture, (x + 5 + step * 207, y + 2))
        for line, text, size in ((143, name, 15), (160, description, 11)):
            font = ImageFont.truetype("DejaVuSans-Bold.ttf" if size == 15 else "DejaVuSans.ttf", size)
            draw.text((x + 10, y + line), text, fill="white" if size == 15 else "#B0B2BA", font=font)
    guide.save(path)


def main():
    random.seed(1)
    for test in (test_channel_by_touch, test_everything_by_wheel, test_shows_the_current_frequency_when_opened,
                 test_off_without_a_choice, test_typed_frequency, test_page_buttons,
                 test_enter_by_accident, test_long_names, test_vtx_button, test_leds_button, test_led_changes_do_not_starve_the_vtx, test_pilots,
                 test_folders_of_the_sd_card, test_folders_for_all_colors,
                 test_color_page, test_drone_preview, test_pictures_are_opened_once,
                 test_pilot_mode, test_leds_when_it_does_not_work, test_led_steps_are_not_repeated, test_bad_link,
                 test_other_screens, test_black_and_white_screen, test_never_claims_what_is_not_confirmed,
                 test_says_where_the_way_ends):
        test(sys.argv[1])
        print("ok", test.__name__)
    if len(sys.argv) > 2:
        save_pictures(sys.argv[1], *map(pathlib.Path, sys.argv[2:4]))
        save_pattern_guide(sys.argv[1], pathlib.Path(sys.argv[2]) / "patterns.png")


if __name__ == "__main__":
    main()
