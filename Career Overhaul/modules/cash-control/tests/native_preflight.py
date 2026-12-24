"""Check the cash and editor hooks against the supported executable."""
from pathlib import Path
import sys

from native_image import GAME, Image


image = Image(Path(sys.argv[1]) if len(sys.argv) > 1 else GAME)
for call, target, caller in (
    (0x99206C, 0x969D30, 0x982860),
    (0x99878A, 0x969D30, 0x9986F0),
    (0x96A039, 0xFBA340, 0x969D30),
    (0x96A478, 0xB704A0, 0x969D30),
    (0xB6EA59, 0x8AD9A0, 0xB6EA10),
    (0x8AD9F5, 0x19CFED0, 0x8AD9A0),
    (0x97A21A, 0xB6EA10, 0x969D30),
    (0x97B7F6, 0xB6EA10, 0x969D30),
    (0xB6EA31, 0x801790, 0xB6EA10),
    (0xB704B4, 0xDE630, 0xB704A0),
    (0x8ADA26, 0x1AFF790, 0x8AD9A0),
    (0xB32DDC, 0xB13D90, 0xB32C80),
    (0xB1483D, 0x18493C0, 0xB13D90),
    (0x9F33A9, 0x9A3A90, 0x9F1210),
    (0x93F0A7, 0x12E7070, 0x93F070),
    (0x12EC63F, 0x12CDF10, 0x12E7070),
    (0x12EAF57, 0x12CDF10, 0x12E7070),
    (0x12E93FE, 0x12C9C20, 0x12E7070),
    (0xFD1281, 0x10E3150, 0xFBA340),
    (0x10E0365, 0x10DB020, 0x10DFCE0),
    (0x10E0A73, 0x10DB020, 0x10E03E0),
    (0x10DDD4F, 0x1AA6580, 0x10DB020),
    (0x10DDCAD, 0x1CB3CE0, 0x10DB020),
    (0x10DDC53, 0x1CB3910, 0x10DB020),
    (0xB6EA78, 0x1CFA990, 0xB6EA10),
):
    image.call(call, target, caller)
image.match(0x96A4A2, bytes.fromhex("c4c17b1186d0140100"))  # The site's live balance gets the loaded credits.
image.match(0x1DFFB19, b"/owned.toml\0")
image.match(0x137AAF0, bytes.fromhex("415741564155415455575653"))
image.match(0x1376C50, bytes.fromhex("4883ec28e8b7dc4b00"))
image.match(0x1376C90, bytes.fromhex("4883ec38c5f811742420"))
image.match(0x801790, bytes.fromhex("534883ec300fb605"))
image.match(0x1AA6580, bytes.fromhex("4154555756534883ec204889d04889ce"))
image.match(0x1CB3CE0, bytes.fromhex("56534883ec384889ce"))
image.match(0x10E5B23, bytes.fromhex("498b86b0030000498b9ea803000048c1e005"))  # Count times 32 bytes.
image.match(0x10DDC79, bytes.fromhex("488db8c8030000"))
image.match(0x10DB09E, bytes.fromhex("4c8db5205d0000"))  # Site filename.
image.match(0x10BF6DA, bytes.fromhex("4180bab8630100"))  # Online.
image.match(0xC3724D, bytes.fromhex("8886395b0100"))  # Host flag after site load.
image.match(0x109A5F4, bytes.fromhex("80b940070100"))  # Editor.
image.match(0x109A5FD, bytes.fromhex("80b9ba630100"))  # Read-only world.
image.match(0x12CF210, bytes.fromhex("c784249000000001000000"))  # The register's New command.
# Check the native Host and Host New button labels and the commands bound to them.
image.match(0x12CF2F7, bytes.fromhex("488d0dddf4b700c784249000000002000000"))
image.match(0x1E4E7DB, b"host\0")
image.match(0x12CF5F8, bytes.fromhex("488d0d9ef3b700c784249000000003000000"))
image.match(0x1E4E99D, b"host new\0")
image.match(0x12EA86F, bytes.fromhex("80bbcc02000000c5f9efc0ba03000000"))  # Hosted start fresh.
image.match(0x991FCD, bytes.fromhex("4c8d842480070000"))  # The site filename reaches the run in R8.
print(f"Verified {image.probes} native Cash Control wallet, save, and editor bindings.")
