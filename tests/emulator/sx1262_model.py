"""An SX1262 as seen from its SPI bus, strict about what the datasheet requires."""

IRQ_TX_DONE, IRQ_RX_DONE = 1, 2


class Sx1262:
    def __init__(self, is_dio1_connected=True):
        self.is_dio1_connected = is_dio1_connected
        self.registers = {0x0740: 0x14, 0x0741: 0x24, 0x0736: 0x09, 0x0889: 0x04, 0x08D8: 0xC8}
        self.buffer = bytearray(256)
        self.state = "standby"
        self.irq = 0
        self.irq_mask = 0
        self.dio1_mask = 0
        self.had_edge = False
        self.transaction = None
        self.frequency_hz = 0
        self.modulation = None
        self.packet = None
        self.packet_type = None
        self.power_dbm = None
        self.has_tcxo = False
        self.has_rf_switch = False
        self.is_calibrated = False
        self.now_us = 0
        self.receiving_since_us = 0
        self.send_done_us = None
        self.sent = []  # (time, frequency, modulation, payload)
        self.time_on_air_us = 0  # set by the test

    # ---------------------------------------------------------------- SPI side

    def select(self, is_selected):
        if is_selected:
            self.transaction = bytearray()
        elif self.transaction is not None:
            self._execute(bytes(self.transaction))
            self.transaction = None

    def exchange(self, byte):
        if self.transaction is None:
            raise RuntimeError("SPI transfer while the radio is not selected")
        self.transaction.append(byte)
        return self._answer(self.transaction)

    def _answer(self, sent):
        opcode, position = sent[0], len(sent) - 1
        if opcode == 0x1D and position >= 4:
            return self.registers.get((sent[1] << 8 | sent[2]) + position - 4, 0)
        if opcode == 0x1E and position >= 3:
            return self.buffer[(sent[1] + position - 3) % 256]
        response = {
            0x12: [self.irq >> 8, self.irq & 0xFF],
            0x13: [self.packet[3] if self.packet else 0, 0x80],
            0x14: [140, 24, 140],  # -70 dBm, SNR 6 dB
            0x15: [220],  # -110 dBm
            0x17: [0, 0],
        }.get(opcode)
        return response[position - 2] if response and 2 <= position < 2 + len(response) else 0

    def _execute(self, data):
        opcode, parameters = data[0], data[1:]
        if opcode == 0x80:
            self.state = "standby"
        elif opcode == 0x86:
            self._require_standby("SetRfFrequency")
            self.frequency_hz = round(int.from_bytes(parameters, "big") * 32e6 / 2**25)
        elif opcode == 0x8B:
            self._require_standby("SetModulationParams")
            self.modulation = tuple(parameters)
            self.registers[0x0889] |= 0x04
        elif opcode == 0x8C:
            self._require_standby("SetPacketParams")
            self.packet = tuple(parameters)
        elif opcode == 0x82:
            self._require_ready()
            assert tuple(parameters) == (0xFF, 0xFF, 0xFF), "reception should be continuous"
            self.state = "receiving"
            self.receiving_since_us = self.now_us + 100
        elif opcode == 0x83:
            self._require_ready()
            self.state = "sending"
            length = self.packet[3]
            self.sent.append((self.now_us + 100, self.frequency_hz, self.modulation, bytes(self.buffer[:length])))
            self.send_done_us = self.now_us + 100 + self.time_on_air_us
        elif opcode == 0x0D:
            self.registers[parameters[0] << 8 | parameters[1]] = parameters[2]
        elif opcode == 0x0E:
            self.buffer[parameters[0] : parameters[0] + len(parameters) - 1] = parameters[1:]
        elif opcode == 0x02:
            self.irq &= ~(parameters[0] << 8 | parameters[1])
        elif opcode == 0x08:
            self.irq_mask = parameters[0] << 8 | parameters[1]
            self.dio1_mask = parameters[2] << 8 | parameters[3]
        elif opcode == 0x8A:
            self.packet_type = parameters[0]
        elif opcode == 0x8E:
            self.power_dbm = parameters[0] - 256 if parameters[0] > 127 else parameters[0]
        elif opcode == 0x97:
            assert parameters[0] == 7, "the TCXO needs 3.3 V"
            self.has_tcxo = True
        elif opcode == 0x89:
            assert self.has_tcxo, "calibration without an oscillator"
            self.is_calibrated = True
        elif opcode == 0x9D:
            self.has_rf_switch = parameters[0] == 1
        elif opcode not in (0x07, 0x12, 0x13, 0x14, 0x15, 0x17, 0x1D, 0x1E, 0x8F, 0x93, 0x95, 0x98):
            raise RuntimeError(f"unknown SX1262 command 0x{opcode:02X}")

    def _require_standby(self, command):
        if self.state != "standby":
            raise RuntimeError(f"{command} while {self.state}")

    def _require_ready(self):
        assert self.is_calibrated and self.has_rf_switch and self.packet_type == 1
        assert self.modulation and self.packet and self.frequency_hz
        assert not self.registers[0x0889] & 0x04, "datasheet 15.1 is not applied"
        assert self.registers[0x0736] & 0x04, "datasheet 15.4 is not applied"

    # ---------------------------------------------------------------- air side

    def update(self, now_us):
        self.now_us = now_us
        if self.send_done_us is not None and now_us >= self.send_done_us:
            self.send_done_us = None
            self.state = "synthesis"
            self._raise(IRQ_TX_DONE)

    def receive(self, started_us, frequency_hz, spreading_factor, payload):
        """Offers a packet that has just ended; returns whether the radio got it."""
        is_received = (
            self.state == "receiving"
            and self.receiving_since_us <= started_us + 500
            and abs(self.frequency_hz - frequency_hz) < 1000
            and self.modulation[:2] == (spreading_factor, 6)
            and self.packet[2:] == (1, len(payload), 0, 0)
        )
        if is_received:
            self.buffer[0x80 : 0x80 + len(payload)] = payload
            self._raise(IRQ_RX_DONE)
        return is_received

    def _raise(self, irq):
        was_high = self.is_dio1_high()
        self.irq |= irq & self.irq_mask
        self.had_edge |= self.is_dio1_high() and not was_high

    def is_dio1_high(self):
        return self.is_dio1_connected and bool(self.irq & self.dio1_mask)

    def has_unannounced_event(self):
        return not self.is_dio1_connected and bool(self.irq & self.dio1_mask)

    def take_dio1_edge(self):
        had_edge, self.had_edge = self.had_edge, False
        return had_edge
