#!/usr/bin/env python3
"""The VTX script of the radio, the original router of an ELRS transmitter, and the complete firmware with a VTX.

usage: test_script_over_radio.py firmware.bin libelrs_transmitter.so

Nothing between the script and the VTX is left out, except the serial line to the module.
"""
import ctypes
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))

from test_firmware import SECOND, Bench, EcConsole, Vtx, run, test_connects_after_restart, test_starts_and_binds
from test_vtx_script import TRANSMITTER_STATUS_REQUEST, Radio, is_done, transmitter_status

STANDARD_TELEMETRY_RATIO = 32  # "Std" at 100 Hz
CONNECTION_TIMEOUT_US = 3 * SECOND
UPLINK_RESYNC_INDEX = 14


class Link:
    """What test_vtx_script.Radio expects from a receiver, but with the real way in between."""

    is_crossfire = True

    def __init__(self, bench):
        self.bench = bench
        self.vtx = Vtx(bench.device)
        self.ec = EcConsole(bench.device)
        self.started_us = bench.device.now_us
        self.elrs = bench.transmitter.elrs
        self.elrs.transmitter_uplink_sender.restype = ctypes.c_void_p
        self.elrs.transmitter_init()
        self.telemetry_count = bench.transmitter.telemetry_received
        self.telemetry_us = 0
        self.is_connected = False
        self.status_answers = []
        bench.transmitter.messages.clear()
        bench.transmitter.sender = ctypes.c_void_p(self.elrs.transmitter_uplink_sender())
        self.elrs.upstream_sender_reset(bench.transmitter.sender, UPLINK_RESYNC_INDEX)

    @property
    def now_ms(self):
        return int(self.bench.device.now_us - self.started_us) // 1000

    def push(self, frame):
        if frame[2:7] == TRANSMITTER_STATUS_REQUEST:  # not for the router, but for the transmitter itself
            self.status_answers.append(transmitter_status(self.is_connected))
        else:
            self.elrs.transmitter_from_radio(frame)

    def pop(self):
        if self.status_answers:
            return self.status_answers.pop(0)
        frame = ctypes.create_string_buffer(64)
        size = self.elrs.transmitter_next_for_radio(frame)
        return frame.raw[:size] if size else None

    def _follow_connection(self):
        transmitter, now_us = self.bench.transmitter, self.bench.device.now_us
        if transmitter.telemetry_received != self.telemetry_count:
            self.telemetry_count = transmitter.telemetry_received
            self.telemetry_us = now_us
        self.is_connected = now_us - self.telemetry_us < CONNECTION_TIMEOUT_US
        self.elrs.transmitter_set_connected(self.is_connected)

    def run_ms(self, duration_ms):
        self.bench.run_us(duration_ms * 1000)
        self.vtx.answer()
        self.ec.answer()
        self._follow_connection()
        for message in self.bench.transmitter.messages:
            self.elrs.transmitter_from_air(message)
        self.bench.transmitter.messages.clear()
        self.elrs.transmitter_poll()


def test_script_controls_the_vtx(bench):
    bench.transmitter.telemetry_ratio = STANDARD_TELEMETRY_RATIO
    link = Link(bench)
    radio = Radio(link)
    assert radio.wait(20, lambda: radio.headline() != "Reading the VTX"), radio.message()
    print(f"   contact after {link.now_ms / 1000:.1f} s")
    started_ms = link.now_ms
    radio.tap("5800")
    assert radio.wait(30, is_done(radio)), radio.message()
    print(f"   5800 MHz confirmed after {(link.now_ms - started_ms) / 1000:.1f} s")
    assert "set_freq 5800" in link.vtx.commands
    assert radio.headline() == "F4  5800 MHz  ON"

    for button, command, headline in (("P1", "wr_pwr_lvl_tbl 2 3900 6100 0", "F4  5800 MHz  P1  ON"),
                                      ("OFF", "wr_synth 4 0x2A2801C4", "F4  5800 MHz  P1  OFF"),
                                      ("ON", "wr_synth 4 0x2A280184", "F4  5800 MHz  P1  ON")):
        radio.wait(6)  # for the last message to go
        link.vtx.commands.clear()
        radio.tap(button)
        assert radio.wait(30, is_done(radio)), radio.message()
        assert command in link.vtx.commands and "set_freq 5800" in link.vtx.commands
        assert radio.headline() == headline, radio.headline()

    for button, is_power_cut in (("OFF", False), ("OFF", True), ("ON", False)):
        radio.wait(6)
        radio.tap(button)
        assert radio.wait(30, is_done(radio)), radio.message()
        assert link.vtx.is_power_cut == is_power_cut
    assert radio.headline() == "F4  5800 MHz  P1  ON", radio.headline()

    radio = Radio(link)  # closed and opened again
    assert radio.wait(20, lambda: radio.headline() == "F4  5800 MHz  P1  ON"), radio.headline()


def test_script_reaches_the_ec(bench):
    link = Link(bench)
    radio = Radio(link)
    radio.wait(10)
    radio.tap("LEDs")
    for button, line in (("Next color", "led advance"), ("Mode ON", "set pilot_mode 1"),
                         ("Mode OFF", "set pilot_mode 0"),
                         ("LEDs OFF", "led custom_color 1 1 255 0 0 0 0 0 0")):
        started_ms = link.now_ms
        radio.tap(button)
        assert radio.wait(30, is_done(radio)), radio.message()
        assert link.ec.lines[0] == line, link.ec.lines
        assert link.ec.lines[1:] == (["led color 1"] if button == "LEDs OFF" else []), link.ec.lines
        print(f"   {line} after {(link.now_ms - started_ms) / 1000:.1f} s")
        link.ec.lines.clear()
        radio.wait(6)


def test_script_without_telemetry(bench):
    """The sticks still work when the transmitter hears nothing, and the script has to say what is wrong."""
    bench.transmitter._collect_telemetry = lambda: None
    link = Link(bench)
    radio = Radio(link)
    radio.wait(8)
    radio.tap("5880")
    radio.wait(8)
    assert "no telemetry from the receiver" in radio.message(), radio.message()
    assert not any("5880" in command for command in link.vtx.commands)


def main():
    with open(sys.argv[1], "rb") as file:
        bench = Bench(file.read(), sys.argv[2])
    run(bench, test_starts_and_binds, test_connects_after_restart, test_script_controls_the_vtx,
        test_script_reaches_the_ec, test_script_without_telemetry)


if __name__ == "__main__":
    main()
