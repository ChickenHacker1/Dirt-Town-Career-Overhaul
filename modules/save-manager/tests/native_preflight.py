"""Check Save Manager bindings against the supported Dirt Town executable."""
from pathlib import Path
import sys


from native_image import GAME, Image

image = Image(Path(sys.argv[1]) if len(sys.argv) > 1 else GAME)
for call, target, parent in (
    (0x99878A, 0x969D30, 0x9986F0),
    (0x96A478, 0xB704A0, 0x969D30),
    (0x12EC63F, 0x12CDF10, 0x12E7070),
    (0x12EAF57, 0x12CDF10, 0x12E7070),
    (0x12E93FE, 0x12C9C20, 0x12E7070),
    (0x99206C, 0x969D30, 0x982860),
    (0x96A039, 0xFBA340, 0x969D30),
    (0xFD1281, 0x10E3150, 0xFBA340),
    (0x10E0365, 0x10DB020, 0x10DFCE0),
    (0x10E0A73, 0x10DB020, 0x10E03E0),
    (0x10DDC53, 0x1CB3910, 0x10DB020),
    (0x10DDD4F, 0x1AA6580, 0x10DB020),
    (0x10DDCAD, 0x1CB3CE0, 0x10DB020),
    (0x515DE4, 0x50F730, 0x515A70),
    (0x50F788, 0x8AD9A0, 0x50F730),
    (0x93F0A7, 0x12E7070, 0x93F070),
    (0x12BA003, 0x12B2A30, 0x12B9DE0),
    (0xB32DDC, 0xB13D90, 0xB32C80),
    (0xB1483D, 0x18493C0, 0xB13D90),
    (0x9F33A9, 0x9A3A90, 0x9F1210),
):
    image.call(call, target, parent)
image.match(0xC3724D, bytes.fromhex("8886395b0100"))
image.match(0x801790, bytes.fromhex("534883EC300FB605"))
image.match(0x96A4A2, bytes.fromhex("C4C17B1186D0140100"))  # Live credits at site + 0x114D0.
image.match(0x1AA6580, bytes.fromhex("4154555756534883EC204889D04889CE"))
image.match(0x1CB3910, bytes.fromhex("488b014883c1104839c8740c"))
image.match(0x1CB3CE0, bytes.fromhex("56534883EC384889CE4C89C3"))
image.match(0x991FCD, bytes.fromhex("4C8D842480070000"))  # Map path in R8.
image.match(0x12E8D58, bytes.fromhex("48639378010000"))  # Selected site.
image.match(0x12E7E0C, bytes.fromhex("4869C0E800000048030348C1E6084803B0A0000000"))  # Site and save strides.
image.match(0x12EAC06, bytes.fromhex("4883B8A800000000"))  # Save count.
image.match(0x12CDF9A, bytes.fromhex("0FB6434041884240"))  # Command flags.
image.match(0x10E5B23, bytes.fromhex("498B86B0030000498B9EA803000048C1E005"))  # Loaded string count and data.
image.match(0x10DDC79, bytes.fromhex("488DB8C8030000"))  # Collected strings.
image.match(0x50C2CE, b"DIGSAVEG")
image.match(0x10BF6DA, bytes.fromhex("4180BAB8630100"))  # Online.
image.match(0x109A5F4, bytes.fromhex("80B940070100"))  # Editor.
image.match(0x109A5FD, bytes.fromhex("80B9BA630100"))  # Read-only world.
image.match(0x10DB09E, bytes.fromhex("4C8DB5205D0000"))  # Site filename.
image.match(0x137AAF0, bytes.fromhex("415741564155415455575653"))
image.match(0x1376C50, bytes.fromhex("4883EC28E8B7DC4B00"))
image.match(0x1376C90, bytes.fromhex("4883EC38C5F811742420"))
print(f"Verified {image.probes} Save Manager native bindings")
