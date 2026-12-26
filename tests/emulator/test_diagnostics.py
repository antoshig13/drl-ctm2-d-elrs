#!/usr/bin/env python3
"""Runs tools/read_diagnostics.py against the emulated chip.

usage: test_diagnostics.py firmware.bin libelrs_upstream.so
"""
import contextlib
import io
import sys
import types
from pathlib import Path

import pyocd  # noqa: F401, the script needs it
from test_firmware import SECOND, UID, Bench, power_cycle
from transmitter import RATE_50HZ, RATE_100HZ

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "read_diagnostics.py"


class Clock:
    """Lets the emulated chip run while the script sleeps."""

    def __init__(self, bench):
        self.bench = bench

    def sleep(self, seconds):
        self.bench.run_us(int(seconds * SECOND))

    def monotonic(self):
        return self.bench.device.now_us / SECOND


class Memory:
    def __init__(self, device):
        self.device = device

    def read_memory_block8(self, address, size):
        return self.device.cpu.mem_read(address, size)


def run_script(bench):
    namespace = {
        "command": lambda name, help: lambda function: function,
        "target": types.SimpleNamespace(aps={0: Memory(bench.device)}),
    }
    exec(compile(SCRIPT.read_text(), str(SCRIPT), "exec"), namespace)
    namespace["time"] = Clock(bench)
    namespace["DURATION_S"] = 6
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        namespace["receiver"]()
    return output.getvalue()


def test_reports_silence(bench):
    output = run_script(bench)
    assert "RESULT: The receiver hears nothing" in output, output
    assert "32 MHz clock at PTA18: not needed" in output, output
    assert "power on" in output, output
    return output


def test_reports_the_bind(bench):
    bench.connect_transmitter(RATE_50HZ)
    bench.transmitter.is_binding = True
    bench.transmitter.switch_on(bench.device.now_us)
    bench.transmitter.send([0x09] + UID[2:])
    output = run_script(bench)
    assert "RESULT: The receiver heard the bind" in output, output
    if bench.radio.is_dio1_connected:
        assert "Interrupt pin: works" in output and " 0 by polling" in output, output
    return output


def test_finds_the_interrupt_pin(bench):
    assert "DOES NOT WORK, pins that follow it: PTE5\n" in (output := test_reports_the_bind(bench)), output
    return output


def test_reports_the_connection(bench):
    bench.transmitter = None
    power_cycle(bench)
    bench.connect_transmitter(RATE_100HZ)
    bench.transmitter.switch_on(bench.device.now_us)
    bench.run_us(25 * SECOND, until=lambda: "connected" in bench.console())
    output = run_script(bench)
    assert "RESULT: Connected, and the SX1262 sends the receiver's answers" in output, output
    assert "1 in 4 packets" in output and "connections lost: 0" in output, output
    return output


def test_measures_its_clock(firmware, library, reference_input):
    bench = Bench(firmware, library, has_crystal=False)
    bench.device.reference_input = reference_input
    bench.device.reference_speed = 1 / 1.01  # the chip runs 1 % fast
    bench.run_us(3 * SECOND)
    output = run_script(bench)
    assert "32 MHz clock at PTA18: found" in output and "by the receiver: +1.0" in output, output

    bench.device.reference_input = None
    bench.run_us(SECOND)
    assert "32 MHz clock at PTA18: not found" in (output := run_script(bench)), output


def test_works_without_a_reference_clock(firmware, library):
    bench = Bench(firmware, library, has_crystal=False)
    bench.run_us(3 * SECOND)
    output = run_script(bench)
    assert "32 MHz clock at PTA18: not found" in output, output


def main():
    firmware, library = Path(sys.argv[1]).read_bytes(), sys.argv[2]
    working = Bench(firmware, library)
    miswired = Bench(firmware, library, is_dio1_connected=False)
    for bench, test in (
        (working, test_reports_silence),
        (working, test_reports_the_bind),
        (working, test_reports_the_connection),
        (miswired, test_finds_the_interrupt_pin),
        (miswired, test_reports_the_connection),
    ):
        bench.run_us(3 * SECOND)
        bench.device.console.clear()
        output = test(bench)
        if "-v" in sys.argv:
            print(output)
        print(f"ok {test.__name__}")

    for reference_input in ("logic", "sine"):
        test_measures_its_clock(firmware, library, reference_input)
    test_works_without_a_reference_clock(firmware, library)
    print("ok clock measurements")


if __name__ == "__main__":
    main()
