"""Frames of DRL's "Dan" protocol, written on their own to check source/ec/dan_frame.c."""
import struct


def dan_crc(data):
    crc = 0
    for byte in data:
        top = crc & 0xFF00
        for _ in range(8):
            top = (top << 1 ^ 0x1021 if top & 0x8000 else top << 1) & 0xFFFF
        crc = ((crc << 8 | byte) & 0xFFFF) ^ top
    return crc


def dan_frame(opcode, destination, source, payload):
    content = struct.pack("<HBBB", len(payload), opcode, destination, source) + bytes(payload)
    content += struct.pack("<H", dan_crc(content))
    return b"\xba" + b"".join(b"\xda" + bytes([b]) if b in (0xBA, 0xDA) else bytes([b]) for b in content)


def split_dan_frames(stream):
    """Opcode, destination, source and payload of every frame. Nothing else may be in between."""
    frames, content, is_escaped = [], None, False
    for byte in stream:
        if byte == 0xBA and not is_escaped:
            assert content is None, "a frame ended early"
            content = bytearray()
            continue
        assert content is not None, "bytes between frames"
        if byte == 0xDA and not is_escaped:
            is_escaped = True
            continue
        is_escaped = False
        content.append(byte)
        if len(content) >= 7 and len(content) == 7 + (content[0] | content[1] << 8):
            assert dan_crc(content[:-2]) == struct.unpack("<H", content[-2:])[0]
            frames.append((content[2], content[3], content[4], bytes(content[5:-2])))
            content = None
    return frames
