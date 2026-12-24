"""Check the cash and editor hooks against the supported executable."""
from pathlib import Path
import sys

from native_image import GAME, Image


image = Image(Path(sys.argv[1]) if len(sys.argv) > 1 else GAME)
for call, target, caller in (
    (0x930614, 0x909040, 0x91F850),
    (0x933B5A, 0x909040, 0x933AC0),
    (0x9091DF, 0xF5D1B0, 0x909040),
    (0x909591, 0xB112D0, 0x909040),
    (0xB0F899, 0x846C50, 0xB0F850),
    (0x846CA5, 0x1956C50, 0x846C50),
    (0x917BAA, 0xB0F850, 0x909040),
    (0x918C78, 0xB0F850, 0x909040),
    (0xB0F871, 0x797040, 0xB0F850),
    (0xACA8CF, 0xAACF50, 0xACA770),
    (0xAAE0B2, 0x17D0140, 0xAACF50),
    (0x98C739, 0x93A1A0, 0x98A8D0),
    (0x8EB689, 0x1294410, 0x8EB650),
    (0x1297E57, 0x127E210, 0x1294410),
    (0x129687F, 0x127E210, 0x1294410),
    (0x1296295, 0x12793C0, 0x1294410),
    (0xF71224, 0x1092A30, 0xF5D1B0),
    (0x1090DCA, 0x108BBA0, 0x10908B0),
    (0x10914A3, 0x108BBA0, 0x1090FA0),
):
    image.call(call, target, caller)
image.match(0x9095A7, bytes.fromhex("c4c17b118424e80f0100"))  # The site's live balance gets the loaded credits.
image.match(0x1D03C19, b"/owned.toml\0")
image.match(0x1303770, bytes.fromhex("415741564155415455575653"))
image.match(0x12FF8E0, bytes.fromhex("4883ec28e8a7bd4b00"))
image.match(0x12FF920, bytes.fromhex("4883ec38c5f811742420"))
image.match(0x1BBBA00, bytes.fromhex("415741565756534883ec30488b7108"))  # Append to native save strings.
image.match(0x127F4FD, bytes.fromhex("c784249000000001000000"))  # The register's New command.
image.match(0x930584, bytes.fromhex("4c8d842450070000"))  # The site filename reaches the run in R8.
print(f"Verified {image.probes} native Cash Control wallet, save, and editor bindings.")
