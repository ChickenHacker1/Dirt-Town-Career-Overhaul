"""Inspect the supported Dirt Town executable for native binding tests."""
import hashlib
from pathlib import Path
import struct


BUILD = "25c710534b58"
SHA256 = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35"
GAME = Path(r"E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe")


class Image:
    def __init__(self, path):
        self.data = path.read_bytes()
        if hashlib.sha256(self.data).hexdigest() != SHA256:
            raise ValueError(f"Executable hash does not match Dirt Town {BUILD}")
        header, = struct.unpack_from("<I", self.data, 0x3C)
        _, count = struct.unpack_from("<HH", self.data, header + 4)
        size, = struct.unpack_from("<H", self.data, header + 20)
        optional = header + 24
        table = optional + size
        self.sections = [struct.unpack_from("<III", self.data, table + i * 40 + 12) for i in range(count)]
        unwind, size = struct.unpack_from("<II", self.data, optional + 112 + 3 * 8)
        self.functions = {a: b for a, b, _ in struct.iter_unpack("<III", self.read(unwind, size))}
        self.probes = 0

    def read(self, rva, size):
        for start, raw_size, offset in self.sections:
            if start <= rva and rva + size <= start + raw_size:
                offset += rva - start
                return self.data[offset:offset + size]
        raise ValueError(f"No bytes for RVA {rva:#x}")

    def match(self, rva, code):
        actual = self.read(rva, len(code))
        if actual != code:
            raise ValueError(f"At {rva:#x} expected {code.hex()}, found {actual.hex()}")
        self.probes += 1

    def call(self, rva, target, parent):
        self.match(rva, b"\xe8" + struct.pack("<i", target - rva - 5))
        if not parent <= rva < self.functions.get(parent, 0):
            raise ValueError(f"Call {rva:#x} is outside native caller {parent:#x}")
