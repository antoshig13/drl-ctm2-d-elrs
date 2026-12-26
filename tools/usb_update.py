#!/usr/bin/env python3
"""Updates the CTM receiver over the ELRS radio link, from a computer.

The computer talks to the USB port of the ELRS transmitter module, which passes
the data on. This works with modules whose USB port accepts CRSF; with others use
the EdgeTX script in tools/edgetx.

usage: usb_update.py PORT elrs-rx-mk22_ota.bin      (needs: pip install pyserial)
"""
import argparse
import struct
import sys
import time
import zlib

FRAME_TYPE = 0x7E
SYNC, RECEIVER, THIS_COMPUTER = 0xC8, 0xEC, 0x10
BEGIN, DATA, FINISH, STATUS = 0x01, 0x02, 0x03, 0x80
IDLE, RECEIVING, READY = 0, 1, 2
INCOMPLETE = 6
ERRORS = {
    1: "the model is armed",
    2: "wrong file size",
    3: "flash error",
    4: "damaged file or transfer",
    5: "the file is for another receiver",
}

BLOCK_SIZE = 48
WINDOW = 4  # blocks on their way at the same time
REPEAT_AFTER_S = 2.0
GIVE_UP_AFTER_S = 30.0
MAX_FRAME_SIZE = 64


class UpdateError(Exception):
    pass


def crc8(data):
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc << 1 ^ 0xD5 if crc & 0x80 else crc << 1) & 0xFF
    return crc


def make_frame(payload):
    body = bytes([FRAME_TYPE, RECEIVER, THIS_COMPUTER]) + payload
    return bytes([SYNC, len(body) + 1]) + body + bytes([crc8(body)])


class StatusReader:
    """Finds status answers in everything that arrives."""

    def __init__(self):
        self.buffer = bytearray()

    def feed(self, data):
        self.buffer += data
        while len(self.buffer) >= 2:
            size = self.buffer[1] + 2
            if not 4 <= size <= MAX_FRAME_SIZE:
                del self.buffer[0]
                continue
            if len(self.buffer) < size:
                return
            frame = bytes(self.buffer[:size])
            if crc8(frame[2:-1]) != frame[-1]:
                del self.buffer[0]
                continue
            del self.buffer[:size]
            if frame[2] == FRAME_TYPE and frame[4] == RECEIVER and frame[5] == STATUS:
                yield struct.unpack_from("<BHB", frame, 6)


class Updater:
    """port needs read(), which returns what has arrived, and write()."""

    def __init__(self, port, image, clock=time.monotonic, report=lambda done, total: None):
        self.port = port
        self.image = image
        self.clock = clock
        self.report = report
        self.reader = StatusReader()
        self.block_count = -(-len(image) // BLOCK_SIZE)
        self.confirmed = 0

    def _send(self, payload):
        self.port.write(make_frame(payload))

    def _wait_for_status(self, timeout_s):
        end = self.clock() + timeout_s
        while self.clock() < end:
            for status in self.reader.feed(self.port.read()):
                state, block, error = status
                if error not in (0, INCOMPLETE):
                    raise UpdateError(ERRORS.get(error, f"error {error}"))
                return state, block
        return None

    def _ask(self, payload):
        """Repeats a request until it is answered."""
        end = self.clock() + GIVE_UP_AFTER_S
        while self.clock() < end:
            self._send(payload)
            status = self._wait_for_status(REPEAT_AFTER_S)
            if status is not None:
                return status
        raise UpdateError("no answer from the receiver")

    def _send_blocks(self):
        next_to_send = self.confirmed
        last_progress = self.clock()
        while self.confirmed < self.block_count:
            while next_to_send < min(self.confirmed + WINDOW, self.block_count):
                block = self.image[next_to_send * BLOCK_SIZE :][:BLOCK_SIZE]
                self._send(struct.pack("<BH", DATA, next_to_send) + block)
                next_to_send += 1
            status = self._wait_for_status(REPEAT_AFTER_S)
            if status is None or status[1] == self.confirmed:
                next_to_send = self.confirmed  # something got lost
            else:
                state, self.confirmed = status
                next_to_send = max(next_to_send, self.confirmed)
                last_progress = self.clock()
                self.report(self.confirmed, self.block_count)
                if state != RECEIVING:
                    raise UpdateError("the receiver stopped the update")
            if self.clock() - last_progress > GIVE_UP_AFTER_S:
                raise UpdateError("the receiver does not answer any more")

    def run(self):
        begin = struct.pack("<BII", BEGIN, len(self.image), zlib.crc32(self.image))
        _, self.confirmed = self._ask(begin)
        while True:
            self._send_blocks()
            state, self.confirmed = self._ask(bytes([FINISH]))
            if state == READY:
                return
            if state == IDLE:
                raise UpdateError("the receiver stopped the update")


def show_progress(done, total):
    print(f"\r{100 * done // total:3d} %", end="", flush=True)


def main():
    parser = argparse.ArgumentParser(description="Updates the CTM receiver over the ELRS radio link.")
    parser.add_argument("port", help="serial port of the transmitter module, such as COM5 or /dev/ttyUSB0")
    parser.add_argument("image", help="the file elrs-rx-mk22_ota.bin")
    parser.add_argument("--baud", type=int, default=460800)
    arguments = parser.parse_args()

    import serial  # only needed here, so that the tests run without it

    with open(arguments.image, "rb") as file:
        image = file.read()

    class Port:
        def __init__(self):
            self.serial = serial.Serial(arguments.port, arguments.baud, timeout=0.02)

        def read(self):
            return self.serial.read(256)

        def write(self, data):
            self.serial.write(data)

    try:
        Updater(Port(), image, report=show_progress).run()
    except UpdateError as error:
        sys.exit(f"\nUpdate failed: {error}")
    print("\nDone, the receiver restarts now.")


if __name__ == "__main__":
    main()
