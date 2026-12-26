"""A simulated ELRS transmitter that builds its packets with the original ExpressLRS code."""
import ctypes


class SyncPacket(ctypes.Structure):
    _fields_ = [(name, ctypes.c_uint8) for name in
                ("hop_index", "nonce", "rate_id", "switch_mode", "telemetry_ratio", "uid4", "uid5")]


class Downlink(ctypes.Structure):
    _fields_ = [("is_link_stats", ctypes.c_bool), ("package_index", ctypes.c_uint8), ("stubborn_ack", ctypes.c_bool),
                ("payload", ctypes.c_uint8 * 10), ("payload_length", ctypes.c_uint8), ("rssi", ctypes.c_uint8),
                ("link_quality", ctypes.c_uint8), ("snr", ctypes.c_int8), ("model_match", ctypes.c_bool)]


class Rate:
    def __init__(self, rate_id, spreading_factor, interval_us, time_on_air_us, packets_per_hop=4):
        self.rate_id = rate_id
        self.spreading_factor = spreading_factor
        self.interval_us = interval_us
        self.time_on_air_us = time_on_air_us
        self.packets_per_hop = packets_per_hop


RATE_100HZ = Rate(2, 7, 10000, 8770)
RATE_50HZ = Rate(1, 8, 20000, 18560)

RATIO_CODES = {1: 0, 128: 1, 64: 2, 32: 3, 16: 4, 8: 5, 4: 6, 2: 7}
STANDARD_PACKET_SIZE = 8
FCC915 = 1


class Transmitter:
    def __init__(self, library_path, radio, uid, rate, telemetry_ratio):
        self.elrs = ctypes.CDLL(library_path)
        self.elrs.upstream_sender_create.restype = ctypes.c_void_p
        self.elrs.upstream_receiver_create.restype = ctypes.c_void_p
        self.elrs.upstream_read_downlink.restype = Downlink
        for name in ("upstream_is_valid", "upstream_sender_is_active", "upstream_receiver_has_message",
                     "upstream_receiver_confirm", "upstream_hopping_is_on_sync_channel"):
            getattr(self.elrs, name).restype = ctypes.c_bool
        for name in ("upstream_uid_seed", "upstream_hopping_sync_frequency", "upstream_hopping_next"):
            getattr(self.elrs, name).restype = ctypes.c_uint32
        self.elrs.upstream_hopping_index.restype = ctypes.c_uint8
        self.radio = radio
        self.uid = uid
        self.rate = rate
        self.telemetry_ratio = telemetry_ratio
        self.is_binding = False
        self.channels = [992] * 16
        self.incoming = ctypes.create_string_buffer(64)
        self.sender = ctypes.c_void_p(self.elrs.upstream_sender_create(14))
        self.receiver = ctypes.c_void_p(self.elrs.upstream_receiver_create(127, self.incoming, 64))
        self.outgoing = None
        self.messages = []
        self.link_stats = None
        self.telemetry_expected = 0
        self.telemetry_received = 0
        self.next_slot_us = None

    def switch_on(self, now_us):
        self.elrs.upstream_set_uid(bytes(self.uid))
        self.elrs.upstream_hopping_init(FCC915, ctypes.c_uint32(self.elrs.upstream_uid_seed()))
        self.elrs.upstream_set_format(0, STANDARD_PACKET_SIZE)
        self.elrs.upstream_set_power(3)
        self.frequency_hz = self.elrs.upstream_hopping_sync_frequency()
        self.nonce = 0
        self.packet = None
        self.packet_end_us = None
        self.is_telemetry_next = False
        self.is_data_next = False
        self.last_sync_us = 0
        self.next_slot_us = now_us + 3000
        self.radio.time_on_air_us = self.rate.time_on_air_us

    def send(self, message):
        self.outgoing = ctypes.create_string_buffer(bytes(message), 65)
        self.elrs.upstream_sender_start(self.sender, self.outgoing, len(message))

    def is_sending(self):
        return self.elrs.upstream_sender_is_active(self.sender)

    def update(self, now_us):
        if self.next_slot_us is None:
            return
        if self.packet is not None and now_us >= self.packet_end_us:
            self.radio.receive(self.packet_start_us, self.frequency_hz, self.rate.spreading_factor, self.packet)
            self.packet = None
            self._prepare_next_slot()
        if now_us >= self.next_slot_us:
            self._collect_telemetry()
            self.next_slot_us += self.rate.interval_us
            self._run_slot(now_us)

    def next_event_us(self):
        return min(self.next_slot_us, self.packet_end_us if self.packet is not None else self.next_slot_us)

    def _prepare_next_slot(self):
        if self.is_binding:
            return
        if (self.nonce + 1) % self.rate.packets_per_hop == 0:
            self.frequency_hz = self.elrs.upstream_hopping_next()
        self.is_telemetry_next = self.telemetry_ratio > 1 and (self.nonce + 1) % self.telemetry_ratio == 0

    def _run_slot(self, now_us):
        if not self.is_binding:
            self.nonce = (self.nonce + 1) % 256
        if self.is_telemetry_next:
            self.is_telemetry_next = False
            self.telemetry_expected += 1
            return
        packet = ctypes.create_string_buffer(13)
        self.elrs.upstream_set_nonce(self.nonce)
        if self.is_binding:
            self.elrs.upstream_set_crc_seed(4)
        self._fill(packet, now_us)
        self.elrs.upstream_seal(packet)
        self.packet = packet.raw[:STANDARD_PACKET_SIZE]
        self.packet_start_us = now_us
        self.packet_end_us = now_us + self.rate.time_on_air_us

    def _fill(self, packet, now_us):
        ack = self.elrs.upstream_receiver_confirm(self.receiver)
        is_sync_due = now_us - self.last_sync_us > 600_000 and self.elrs.upstream_hopping_is_on_sync_channel()
        if is_sync_due and not self.is_binding:
            self.last_sync_us = now_us
            sync = SyncPacket(self.elrs.upstream_hopping_index(), self.nonce, self.rate.rate_id, 0,
                              RATIO_CODES[self.telemetry_ratio], self.uid[4], self.uid[5])
            self.elrs.upstream_pack_sync(packet, ctypes.byref(sync))
        elif self.is_data_next and self.is_sending():
            self.elrs.upstream_pack_data(packet, self.sender, ack)
            self.is_data_next = False
        else:
            self.is_data_next = True
            self.elrs.upstream_pack_channels(packet, (ctypes.c_uint32 * 16)(*self.channels), ack)

    def _collect_telemetry(self):
        """The receiver starts to send a little early, but has to be done before the next slot."""
        finished = [sent for sent in self.radio.sent if sent[0] + self.rate.time_on_air_us <= self.next_slot_us]
        self.radio.sent = [sent for sent in self.radio.sent if sent not in finished]
        for _, frequency_hz, modulation, payload in finished:
            if abs(frequency_hz - self.frequency_hz) > 1000 or modulation[0] != self.rate.spreading_factor:
                continue
            self.elrs.upstream_set_nonce(self.nonce)
            packet = ctypes.create_string_buffer(payload, 13)
            if self.elrs.upstream_is_valid(packet):
                self.telemetry_received += 1
                self._read_telemetry(packet)

    def _read_telemetry(self, packet):
        data = self.elrs.upstream_read_downlink(packet)
        self.elrs.upstream_sender_confirm(self.sender, data.stubborn_ack)
        self.elrs.upstream_receiver_accept(self.receiver, data.package_index, data.payload, data.payload_length)
        if data.is_link_stats:
            self.link_stats = data
        if self.elrs.upstream_receiver_has_message(self.receiver):
            self.messages.append(self.incoming.raw)
            self.elrs.upstream_receiver_unlock(self.receiver)
