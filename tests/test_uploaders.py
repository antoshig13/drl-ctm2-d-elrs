#!/usr/bin/env python3
"""Runs both uploaders against the receiver's update code, over a link that loses frames.

usage: test_uploaders.py libfirmware_update.so [folder for pictures of the screen]      (needs: pip install lupa pillow)
"""
import collections
import ctypes
import math
import pathlib
import random
import struct
import sys

import lupa

from fake_screen import SCREENS, Screen

TOOLS = pathlib.Path(__file__).resolve().parent.parent / "tools"
sys.path.insert(0, str(TOOLS))
import usb_update  # noqa: E402  (the path has to be set first)

STAGING = 0x40000
READY_TO_INSTALL = 2
ENTER, EXIT, TAP = 1, 2, 3  # events of EdgeTX, the numbers do not matter
FINISH = (424, 132)  # the checkered gate


class Receiver:
    """The update code of the firmware behind a slow link with loss."""

    def __init__(self, library_path, loss_percent):
        self.code = ctypes.CDLL(library_path)
        self.code.fake_flash_at.restype = ctypes.POINTER(ctypes.c_uint8)
        self.code.fake_flash_reset()
        self.code.firmware_update_init()
        self.loss_percent = loss_percent
        self.answers = collections.deque()
        self.requests = collections.deque()
        self.is_armed = False
        self.now_s = 0.0
        self._reply = ctypes.CFUNCTYPE(None, ctypes.POINTER(ctypes.c_uint8))(self._on_reply)

    def _is_lost(self):
        return random.randrange(100) < self.loss_percent

    def _on_reply(self, frame):
        answer = bytes(frame[: frame[1] + 2])
        if not self._is_lost():
            self.answers.append(answer)

    def push(self, frame):
        self.requests.append(frame)
        assert len(self.requests) <= 8, "the transmitter would run out of buffer"

    def pass_time(self, seconds):
        self.now_s += seconds
        if self.requests and random.randrange(3) == 0:  # one request every few passes
            frame = self.requests.popleft()
            if not self._is_lost():
                self.code.firmware_update_handle(frame + bytes(64 - len(frame)), self.is_armed, self._reply)

    def is_ready(self):
        return self.code.firmware_update_state() == READY_TO_INSTALL

    def staged(self, size):
        return bytes(self.code.fake_flash_at(STAGING)[:size])


class UsbPort:
    def __init__(self, receiver):
        self.receiver = receiver

    def read(self):
        self.receiver.pass_time(0.02)
        return self.receiver.answers.popleft() if self.receiver.answers else b""

    def write(self, data):
        self.receiver.push(data)


class EdgeTx(Screen):
    """The functions of EdgeTX that the script uses."""

    def __init__(self, receiver, image):
        self.receiver = receiver
        self.image = image
        self.position = 0
        self.lua = lupa.LuaRuntime(encoding="latin-1", unpack_returned_tuples=True)
        super().__init__(self.lua)
        environment = self.lua.globals()
        self.lua.execute("math.atan2 = math.atan2 or math.atan")  # EdgeTX has the older Lua
        environment.EVT_VIRTUAL_ENTER, environment.EVT_VIRTUAL_EXIT, environment.EVT_TOUCH_TAP = ENTER, EXIT, TAP
        environment.bit32 = self.lua.execute(BIT32)
        environment.getTime = lambda: int(receiver.now_s * 100)
        environment.crossfireTelemetryPush = self._push
        environment.crossfireTelemetryPop = self._pop
        environment.io = self.lua.table(open=lambda path, mode: image is not None, close=lambda file: None,
                                        seek=self._seek, read=self._read)
        self.script = self.lua.execute((TOOLS / "edgetx" / "pitstop.lua").read_text())

    def _seek(self, _file, position):
        self.position = position

    def _read(self, _file, length):
        data = self.image[self.position : self.position + length]
        self.position += length
        return data.decode("latin-1")

    def _push(self, frame_type, payload):
        if len(self.receiver.requests) >= 6:
            return False
        body = bytes([frame_type]) + bytes(payload[i] for i in range(1, len(payload) + 1))
        self.receiver.push(bytes([0xEE, len(body) + 1]) + body + bytes([usb_update.crc8(body)]))
        return True

    def _pop(self):
        if not self.receiver.answers:
            return None
        frame = self.receiver.answers.popleft()
        return frame[2], self.lua.table(*frame[3:-1])

    def start(self):
        self.script.init()
        self.script.run(0)
        self.script.run(ENTER)  # a double press in the menu
        self.receiver.pass_time(1)
        self.script.run(0)
        assert not self.receiver.requests, "nothing is sent before ENTER"
        self.script.run(ENTER)

    def tap(self, x, y, wait_s=0.3):
        self.receiver.pass_time(wait_s)
        self.script.run(TAP, self.lua.table(x=x, y=y))

    def run(self, limit_s=3600, on_picture=lambda: None):
        self.start()
        while "Press RTN" not in self.texts() and self.receiver.now_s < limit_s:
            self.receiver.pass_time(0.03)
            self.script.run(0)
            on_picture()
        return self.texts()[2]

    def drone(self):
        """Where it is on the course: in the middle of its four propellers."""
        rings = [item[1:3] for item in self.drawn if item[0] == "ring"]
        assert len(rings) == 4
        return tuple(sum(axis) / 4 for axis in zip(*rings))


# EdgeTX has this library, the Lua version used here may not.
BIT32 = """
local M = 0xFFFFFFFF
return {
  band = function(a, b) return a & b end,
  bxor = function(a, b) return (a ~ b) & M end,
  bnot = function(a) return ~a & M end,
  rshift = function(a, n) return (a & M) >> n end,
}
"""


def make_image(product=0x43544D31):
    image = bytearray(random.randbytes(15004))
    image[0x400:0x418] = struct.pack("<IIIIII", 0x4D545243, product, 0xFFFFFFFF, 0xFFFFFFFE, 1, len(image))
    return bytes(image)


def test_usb_uploader(library):
    for loss in (0, 5, 25):
        receiver, image = Receiver(library, loss), make_image()
        usb_update.Updater(UsbPort(receiver), image, clock=lambda: receiver.now_s).run()
        assert receiver.is_ready() and receiver.staged(len(image)) == image
        print(f"   {loss:2d} % loss: {receiver.now_s:.0f} s")


def test_usb_uploader_reports_errors(library):
    receiver = Receiver(library, 0)
    try:
        usb_update.Updater(UsbPort(receiver), make_image(product=1), clock=lambda: receiver.now_s).run()
        raise AssertionError("the wrong image was accepted")
    except usb_update.UpdateError as error:
        assert "another receiver" in str(error)


def test_edgetx_script(library):
    for loss in (0, 5, 25):
        receiver, image = Receiver(library, loss), make_image()
        text = EdgeTx(receiver, image).run()
        assert receiver.is_ready() and receiver.staged(len(image)) == image, text
        assert "Done" in text or "No answer" in text, text
        print(f"   {loss:2d} % loss: {receiver.now_s:.0f} s, '{text}'")


def test_drone_flies_the_course(library):
    receiver = Receiver(library, 0)
    radio, positions = EdgeTx(receiver, make_image()), []
    radio.run(on_picture=lambda: positions.append(radio.drone()))
    steps = [math.dist(a, b) for a, b in zip(positions, positions[1:])]
    assert math.dist(positions[0], (24, 210)) < 2 and math.dist(positions[-1], (424, 132)) < 30, "start and finish"
    assert max(steps) < 45 and sum(steps) > 700, "it does not jump, and takes the whole course"


def test_demo(library):
    for image in (make_image(), None):  # also without the file
        receiver = Receiver(library, 0)
        radio = EdgeTx(receiver, image)
        radio.receiver.push = None  # sending anything fails
        radio.script.init()
        for _ in range(4):
            radio.tap(*FINISH, wait_s=1.5)  # too slow
        radio.tap(100, 100)
        assert "RX firmware updater" in radio.texts()
        for _ in range(3):
            radio.tap(*FINISH)
        assert "DEMO, nothing is sent" in radio.texts() and "Demo 0 %" in radio.texts()
        positions = []
        while "Demo finished" not in radio.texts():
            receiver.pass_time(0.05)
            radio.script.run(ENTER)  # does not start an update
            positions.append(radio.drone())
        assert 14 < len(positions) * 0.05 < 16 and math.dist(positions[-1], FINISH) < 2
        assert radio.script.run(EXIT) == 0 and "RX firmware updater" in radio.texts(), "back at the start"
        assert ("ENTER: start" in radio.texts()) == (image is not None)
        assert radio.script.run(EXIT) == 1

    receiver, image = Receiver(library, 0), make_image()
    radio = EdgeTx(receiver, image)
    radio.start()
    while not any("Sending 5 %" in text for text in radio.texts()):
        receiver.pass_time(0.03)
        radio.script.run(0)
    for _ in range(3):
        radio.tap(*FINISH)
    assert "RX firmware updater" in radio.texts(), "no demo during an update"

    radio = EdgeTx(Receiver(library, 0), make_image())
    radio.script.init()
    radio.tap(400, 250, wait_s=1)
    assert "Keep the power on" in radio.texts(), "the button starts it too"


def test_leaving_an_update(library):
    receiver, image = Receiver(library, 0), make_image()
    radio = EdgeTx(receiver, image)
    radio.start()
    for _ in range(200):
        receiver.pass_time(0.03)
        assert radio.script.run(0) == 0
    assert radio.script.run(EXIT) == 0 and "RTN again: stop" in radio.texts()
    receiver.pass_time(4)
    radio.script.run(0)
    assert "Keep the power on" in radio.texts() and radio.script.run(EXIT) == 0, "that was too long ago"
    receiver.pass_time(1)
    assert radio.script.run(EXIT) == 1


def test_module_without_crsf(library):
    radio = EdgeTx(Receiver(library, 0), make_image())
    radio.lua.globals().crossfireTelemetryPush = lambda *_: None
    assert "not set to CRSF" in radio.run()


def test_edgetx_script_on_a_small_screen(library):
    radio = EdgeTx(Receiver(library, 0), None)
    globals_ = radio.lua.globals()
    globals_.LCD_W, globals_.LCD_H, globals_.lcd.RGB = 128, 64, None
    globals_.lcd.clear = lambda: None
    script = radio.lua.execute((TOOLS / "edgetx" / "pitstop.lua").read_text())
    script.init()
    script.run(0)
    assert radio.texts()[0] == "RX firmware updater" and "Missing" in radio.texts()[1]


def test_other_screens(library):
    """The demo and the texts on the screens of other radios. Fake_screen refuses what is drawn outside."""
    for width, height, font_scale in SCREENS:
        class OtherRadio(EdgeTx):
            pass
        OtherRadio.width, OtherRadio.height, OtherRadio.font_scale = width, height, font_scale
        radio = OtherRadio(Receiver(library, 0), make_image())
        radio.script.init()
        radio.script.run(0)
        finish = (132 - 32) * width / 206, (404 - 424 * 346 / 480) * height / 480  # it flies up on an upright screen
        if width > height:
            finish = FINISH[0] * width / 480, FINISH[1] * height / 272
        for _ in range(3):
            radio.tap(*finish)
        assert "DEMO, nothing is sent" in radio.texts()
        while "Demo finished" not in radio.texts():
            radio.receiver.pass_time(0.05)
            radio.script.run(0)
            for text, (left, top, right, bottom) in radio.text_places():
                assert left >= 0 and top >= 0 and right <= width and bottom <= height, text
        assert math.dist(radio.drone(), finish) < 2
        radio.script.run(EXIT)
        x, y = next(item[1:3] for item in radio.drawn if item[0] == "text" and item[3] == "ENTER: start")
        radio.tap(x, y)
        assert "Keep the power on" in radio.texts(), "the button starts it"


def save_pictures(library, folder):
    for name, progress in (("start", 0), ("halfway", 0.55)):
        radio = EdgeTx(Receiver(library, 0), make_image())
        radio.start()
        while f"Sending {progress * 100:.0f} %" not in radio.texts():
            radio.receiver.pass_time(0.03)
            radio.script.run(0)
        radio.save_picture(folder / f"update-{name}.png")
    radio = EdgeTx(Receiver(library, 0), make_image())
    radio.script.init()
    radio.script.run(0)
    radio.save_picture(folder / "update-ready.png")
    for _ in range(3):
        radio.tap(*FINISH)
    radio.receiver.pass_time(9)
    radio.script.run(0)
    radio.save_picture(folder / "update-demo.png")
    radio = EdgeTx(Receiver(library, 0), make_image())
    assert "Done" in radio.run()
    radio.save_picture(folder / "update-finish.png")


def test_edgetx_script_reports_errors(library):
    assert "another receiver" in EdgeTx(Receiver(library, 0), make_image(product=1)).run()
    assert "Missing" in EdgeTx(Receiver(library, 0), None).run()
    armed = Receiver(library, 0)
    armed.is_armed = True
    assert "Disarm" in EdgeTx(armed, make_image()).run()
    assert "No answer" in EdgeTx(Receiver(library, 100), make_image()).run()


def main():
    random.seed(1)
    for test in (test_usb_uploader, test_usb_uploader_reports_errors, test_edgetx_script,
                 test_drone_flies_the_course, test_demo, test_leaving_an_update, test_module_without_crsf, test_edgetx_script_on_a_small_screen,
                 test_other_screens, test_edgetx_script_reports_errors):
        test(sys.argv[1])
        print("ok", test.__name__)
    if len(sys.argv) > 2:
        save_pictures(sys.argv[1], pathlib.Path(sys.argv[2]))


if __name__ == "__main__":
    main()
