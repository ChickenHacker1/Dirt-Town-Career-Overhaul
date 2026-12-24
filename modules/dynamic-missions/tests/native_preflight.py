"""Read-only check of the release bindings against the supported Dirt Town PE."""

import argparse
import hashlib
from pathlib import Path
import re
import struct


ROOT = Path(__file__).resolve().parents[1]
BUILD = "8bc760ee0dcf"
SHA256 = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c"
DEFAULT_GAME = Path(r"E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe")


class Image:
    def __init__(self, path):
        self.data = path.read_bytes()
        self.checks = 0
        header, = struct.unpack_from("<I", self.data, 0x3C)
        if self.data[:2] != b"MZ" or self.data[header:header + 4] != b"PE\0\0":
            raise ValueError("Expected a Windows PE executable")
        machine, count = struct.unpack_from("<HH", self.data, header + 4)
        optional_size, = struct.unpack_from("<H", self.data, header + 20)
        optional = header + 24
        if machine != 0x8664 or self.data[optional:optional + 2] != b"\x0b\x02":
            raise ValueError("Expected an x64 PE executable")
        sections = optional + optional_size
        self.sections = [struct.unpack_from("<IIII", self.data, sections + i * 40 + 8) for i in range(count)]
        unwind, size = struct.unpack_from("<II", self.data, optional + 112 + 8 * 3)
        self.functions = {begin: end for begin, end, _ in struct.iter_unpack("<III", self.read(unwind, size))}

    def read(self, rva, size):
        for _, start, raw_size, raw in self.sections:
            if start <= rva and rva + size <= start + raw_size:
                offset = raw + rva - start
                return self.data[offset:offset + size]
        raise ValueError(f"RVA {rva:#x} has no file bytes")

    def match(self, label, rva, expected):
        actual = self.read(rva, len(expected))
        if actual != expected:
            raise ValueError(f"{label} at {rva:#x}: expected {expected.hex()}, found {actual.hex()}")
        self.checks += 1

    def call(self, label, rva, callee, caller, *, leaf=False):
        self.match(label, rva, b"\xe8" + struct.pack("<i", callee - rva - 5))
        if not caller <= rva < self.functions.get(caller, 0):
            raise ValueError(f"{label} lies outside its expected caller at {caller:#x}")
        if not leaf and callee not in self.functions:
            raise ValueError(f"{label} does not target the expected function entry")


def validate(path):
    image = Image(path)
    if hashlib.sha256(image.data).hexdigest() != SHA256:
        raise ValueError(f"Executable hash differs from the audited Dirt Town build {BUILD}")

    sources = ["editor_mod.cpp", "player_offers.cpp", "offer_details.cpp", "native_site.hpp",
               "requirements_form.cpp", "requirements_form.hpp", "../paid-vehicles/framework/station_catalog.hpp"]
    code = "\n".join((ROOT / name).read_text(encoding="utf-8-sig") for name in sources)

    def value(name):
        matches = re.findall(rf"\b{re.escape(name)}\s*=\s*(0x[0-9a-fA-F]+)\b", code)
        if len(matches) != 1:
            raise ValueError(f"Expected one hex constant for {name}")
        return int(matches[0], 16)

    hooks = (
        ("editor_draw_call", "editor_draw_function", 0x9F1210),
        ("editor_footer_call", "pop_text_wrap_function", value("editor_draw_function")),
        ("editor_input_call", "editor_input_rva", 0x9F1210),
        ("load_mission_call", "mission_update", 0xFBA340),
        ("tick_mission_call", "mission_update", 0x11AE400),
        ("credit_queued_task_call", "credit_task_rva", 0xE7E1A0),
        ("credit_loaded_task_call", "credit_task_rva", value("mission_update")),
        ("credit_updated_task_call", "credit_task_rva", value("mission_update")),
        ("level_markers_call", "level_markers_rva", 0xEA53E0),
        ("pause_menu_call", "pause_menu", 0x12B9DE0),
        ("empty_jobs_text_call", "paper_text", value("pause_menu")),
        ("tracking_help_text_call", "paper_text", value("pause_menu")),
        ("empty_jobs_height_call", "paper_font_height", value("pause_menu")),
        ("tracking_help_height_call", "paper_font_height", value("pause_menu")),
        ("hud_detail_call", "hud_detail", 0x969D30),
        ("native_tracker_call", "native_tracker", 0x969D30),
        ("native_tracker_wrap_call", "push_text_wrap", value("native_tracker")),
    )
    for name, target, parent in hooks:
        image.call(name, value(name), value(target), parent)

    # These are existing native call sites that establish the editor and preview ABIs.
    for name, call, parent in (
        ("editor_select_mission_rva", 0xA53549, value("editor_draw_function")),
        ("make_job_inputs_rva", 0xE97878, value("mission_update")),
        ("release_job_inputs_rva", 0xE978C0, value("mission_update")),
        ("sample_level_rva", 0x41F0F8, 0x41E4C0),
        ("format_objective_rva", 0x130AFAF, 0x130AF40),
        ("release_string_rva", 0x130EC9E, value("native_tracker")),
    ):
        image.call(name, call, value(name), parent, leaf=name == "release_string_rva")

    # Check the guarded direct-call entry points from the production source.
    sig = r"matches_native\(\s*(?:api->|loader\.)?game,\s*(\w+)(?: \+ (0x[\da-fA-F]+))?,\s*\{([^}]+)\}"
    for base, shift, expected in re.findall(sig, code):
        address = int(base, 16) if base.startswith("0x") else value(base)
        image.match(base, address + (int(shift, 16) if shift else 0),
                    bytes(int(field, 0) for field in expected.split(",") if field.strip()))

    # Displacements used by the mod, checked at the corresponding native instruction.
    for name, rva, opcode in (
        ("selected_mission_offset", 0xA5332C, "8b87"),
        ("editor_site_cache_revision_offset", 0xA53555, "c783"),
        ("editor_task_search_buffer_offset", 0xA5354E, "488b83"),
        ("editor_task_search_length_offset", 0xA53562, "48c783"),
        ("editor_task_to_place_offset", 0xA5356D, "c783"),
        ("editor_protection_tool_offset", 0xA53577, "c783"),
        ("site_missions_offset", 0xA5339C, "488b87"),
        ("mission_stride", 0x1059A40, "4869ce"),
        ("mission_id_offset", 0xA533E7, "443b80"),
        ("site_filename_offset", 0x10DB09E, "4c8db5"),
        ("jobs_enabled_offset", 0xE97792, "0fb681"),
        ("gameplay_tasks_offset", 0xE7CFE7, "4803b1"),
        ("gameplay_tick_offset", 0xE9788C, "8b93"),
        ("task_stride", 0xE7CFE0, "4869f2"),
        ("task_pay_offset", 0xE7CFF2, "c5fa1086"),
        ("task_center_x_offset", 0x41A4E1, "c4c17a1087"),
        ("task_center_z_offset", 0x41A479, "c4c17a1087"),
        ("task_radius_offset", 0x41EE1F, "c5fa108e"),
        ("task_size_x_offset", 0x41A442, "c5c259b1"),
        ("task_size_z_offset", 0x41A43A, "c5425981"),
        ("task_yaw_offset", 0x41A432, "c59a5981"),
        ("task_progress_offset", 0xE97810, "488d83"),
        ("completed_missions_offset", 0x12B5C96, "488b93"),
        ("tracker_site_offset", 0x97F2CF, "498d8e"),
        ("hud_obscured_slot", 0x974929, "80bc24"),
        ("job_tracker_visible_slot", 0x974937, "80bc24"),
        ("editor_mode_offset", 0xFCF1DA, "4180be"),
        ("read_only_offset", 0xE7CFC6, "80b9"),
        ("online_offset", 0xE977CF, "80bb"),
        ("mission_balance_offset", 0xE7D049, "c5f91181"),
        ("mission_tasks_offset", 0x105BFB0, "4c8bbe"),
        ("task_mission_index_offset", 0x12B5F61, "4139b6"),
        ("task_tonnes_offset", 0x4212B8, "c5fa1086"),
        ("task_share_offset", 0x41F108, "c5f82f86"),
        ("task_depth_offset", 0x41C074, "c5fa1080"),
        ("task_progress_stride", 0x41F583, "4881c1"),
    ):
        image.match(name, rva, bytes.fromhex(opcode) + struct.pack("<I", value(name)))
    hide_instruction = 0x97488A
    image.match("mission title pointer", 0xA535BA, bytes.fromhex("488b16"))
    image.match("mission title size", 0xA53593, bytes.fromhex("4c8b4608"))
    image.match("task_machine_name_offset", 0x41EDE0, b"\x48\x8b\x56" + bytes([value("task_machine_name_offset")]))
    image.match("hide_hud_rva", hide_instruction, b"\x80\x3d" +
                struct.pack("<i", value("hide_hud_rva") - hide_instruction - 7) + b"\0")

    image.match("HUD settings base", 0xB8382F, b"\x48\x8d\x05" +
                struct.pack("<i", value("hud_visible_rva") - 0x5F - 0xB83836))
    image.match("HUD visibility field", 0x9745C5, bytes.fromhex("440fb6785f"))
    image.match("level fraction", 0x41F0FD, b"\x89\x47" + bytes([value("task_level_fraction_offset")]))
    image.match("red cells", 0x41F110, b"\x89\x47" + bytes([value("task_level_red_cells_offset")]))
    image.match("mission count", 0xA533AA, b"\x48\x69\x8f" +
                struct.pack("<II", value("site_missions_offset") + 8, value("mission_stride")))
    image.match("task count", 0xE7CFD3, b"\x48\x3b\x91" + struct.pack("<I", value("gameplay_tasks_offset") + 8))
    image.match("station catalog prologue", value("catalog_rva"), bytes.fromhex("4157415641554154555756534881ec68010000"))
    image.match("34 stock catalog rows", value("copy_size_rva"), bytes.fromhex("41b840040000"))

    manifest = (ROOT / "package/dynamic_missions/mod.toml").read_text(encoding="utf-8")
    if f'game = ["{BUILD}"]' not in manifest or f'target_build[] = "{BUILD}"' not in code:
        raise ValueError("The manifest and runtime build guard must match the audited executable")
    print(f"Verified {len(hooks)} hooks and {image.checks} binary probes for Dirt Town {BUILD}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", nargs="?", type=Path, default=DEFAULT_GAME)
    arguments = parser.parse_args()
    try:
        validate(arguments.exe)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"Native preflight failed: {error}\n")
