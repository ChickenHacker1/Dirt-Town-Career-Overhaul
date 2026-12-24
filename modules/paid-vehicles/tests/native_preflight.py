"""Verify Paid Vehicles' native bindings against the supported Dirt Town executable."""
import argparse
import hashlib
from pathlib import Path
import re
import struct


ROOT = Path(__file__).resolve().parents[1]
BUILD = "8bc760ee0dcf"
SHA256 = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c"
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


def validate(path):
    image = Image(path)
    source = "\n".join((ROOT / name).read_text(encoding="utf-8-sig") for name in (
        "native_build.hpp", "native_site.hpp", "pricing_editor.cpp", "mod.cpp", "station.cpp", "shop.cpp", "ownership.cpp",
        "vehicle_entry.cpp", "vehicle_cleanup.cpp", "native_machines.hpp", "framework/station_catalog.hpp",
        "new_save.cpp"))

    def value(name):
        if name.startswith("0x"):
            return int(name, 16)
        found = re.search(rf"\b{re.escape(name)}\s*=\s*(0x[0-9a-fA-F]+)\b", source)
        if not found:
            raise ValueError(f"Missing native constant {name}")
        return int(found[1], 16)

    hooks = {value(call): value(target) for call, target in
             re.findall(r"\bHookCall\(mod(?:_id)?, (\w+), (\w+),", source)}
    # Each UI hook must still be inside the retail Station or its native caller.
    # Save Manager exclusively owns both play entries, profile, load, apply and collectors.
    callers = {
        0x968246: 0x9669F0, 0x968409: 0x9669F0, 0x9684C3: 0x9669F0, 0x9684F9: 0x9669F0,
        0x968510: 0x9669F0, 0x968587: 0x9669F0, 0x9685C1: 0x9669F0,
        0x974646: 0x969D30, 0x97DF84: 0x969D30, 0x97DFE2: 0x969D30,
        0xD741E1: 0xD740F0, 0xC26124: 0xC1CE20,
        0xC26B81: 0xC1CE20, 0x10A3572: 0x10A31D0,
        0xC266C4: 0xC1CE20, 0x10BECAB: 0x10BE800, 0x10BF8CA: 0x10BF3A0,
        0x9F33A9: 0x9F1210, 0xB1483D: 0xB13D90, 0xB32DDC: 0xB32C80,
        0x11B3F68: 0x11B3E80,
        0x11B53F5: 0x11B3E80, 0x124CE67: 0x124CDB0, 0x124CE8B: 0x124CDB0, 0x1361158: 0x1360780,
        0x136DA80: 0x136D410, 0x136DC91: 0x136D410, 0x136E20C: 0x136D410, 0x136E7F4: 0x136D410,
        0x136EBEF: 0x136D410, 0x136FA65: 0x136D410, 0x1370C53: 0x136D410, 0x1370E47: 0x136D410,
        0x1370EE0: 0x136D410, 0x1370F65: 0x136D410,
        0x1371323: 0x136D410, 0x13731DA: 0x136D410,
        0x137540B: 0x13753F0, 0x1371797: 0x136D410, 0x1361EAC: 0x1360780,
        0x1362913: 0x1362760, 0x13638A6: 0x1362760,
    }
    if callers.keys() != hooks.keys():
        raise ValueError("The audited call sites differ from the module's registrations")
    for address, function in hooks.items():
        image.call(address, function, callers[address])
    # Send Back sends a kind-1 response to the requester. Host-local
    # delivery checks the player, guest broadcasts skip receipt delivery.
    image.match(0x10BE6BF, bytes.fromhex("ba01000000"))
    image.call(0x10BE6CC, 0x10A31D0, 0x10BE590)
    image.match(0x10A31FF, bytes.fromhex("443981145c01000f847c010000"))
    image.match(0xC26A17, bytes.fromhex("31ff"))
    image.call(0xC26A2F, 0x10B9670, 0xC1CE20)
    image.match(0xC26A3C, bytes.fromhex("4084ff0f8449010000"))
    # Success slot at +0x28, error selects -1, receipt stride 0x50.
    image.match(0x10A34D7, bytes.fromhex("89742478"))
    image.match(0xC26B1C, bytes.fromhex("4d85c00f4484249806000089842408030000"))
    image.match(0xC26B76, bytes.fromhex("486bd250"))
    image.match(0xD553E5, bytes.fromhex("448b4a28"))
    # New Save Settings runtime hooks.
    for address, function, caller in (
        (0x93F0A7, 0x12E7070, 0x93F070),
        (0x12EC63F, 0x12CDF10, 0x12E7070),
        (0x12EAF57, 0x12CDF10, 0x12E7070),
        (0x12E93FE, 0x12C9C20, 0x12E7070),
        (0x99206C, 0x969D30, 0x982860),
    ):
        image.call(address, function, caller)
    image.call(0x12EC62C, 0x12D3C40, 0x12E7070)  # Site Register list with its native path rows.
    image.call(0x12D4CC2, 0x18B8BB0, 0x12D3C40)  # Site Register row names in both native layouts.
    image.call(0x12D546A, 0x18B8BB0, 0x12D3C40)
    image.call(value("read_site_file_call_rva"), value("read_site_file_rva"), 0x982860)

    for name, signature in (
        ("catalog_rva", "prologue"), ("visible_rva", "visible_prologue"), ("image_rva", "image_prologue"),
        ("measure_rva", "measure_prologue"), ("station_slot_rva", "station_slot_prologue"),
        ("fitted_slot_rva", "fitted_slot_prologue"),
        ("excavator_body_rva", "excavator_body_prologue"),
        ("rotator_rva", "rotator_prologue"),
        ("rotator_refusal_rva", "rotator_refusal_prologue"),
        ("set_rotator_rva", "set_rotator_prologue"),
        ("station_return_refusal_rva", "station_return_refusal_prologue"),
        ("find_rva", "find_prologue"), ("insert_rva", "insert_prologue"),
        ("destroy_string_rva", "destroy_prologue"),
        ("read_site_file_call_rva", "read_site_file_call"), ("release_site_file_rva", "release_site_file_prologue"),
        ("delete_rva", "delete_prologue"),
        ("next_node_rva", "next_node_prologue"), ("previous_node_rva", "previous_node_prologue"),
        ("unlink_node_rva", "unlink_prologue"),
        ("editor_button_rva", "button_prologue"), ("push_editor_style_rva", "push_style_prologue"),
        ("pop_editor_style_rva", "pop_style_prologue"),
        ("driver_rva", "driver_prologue"), ("passenger_rva", "passenger_prologue"),
        ("spawn_vehicle_rva", "spawn_vehicle_prologue"), ("release_spawn_result_rva", "release_spawn_result_prologue"),
        ("work_tool_rva", "work_tool_prologue"),
        ("fit_excavator_tool_rva", "fit_excavator_tool_prologue"),
        ("cycle_candidate_rva", "cycle_candidate_prologue"), ("timed_entry_rva", "timed_entry_prologue"),
        ("roster_tick_rva", "roster_tick_prologue"), ("walking_rva", "walking_prologue"),
        ("placed_model_rva", "placed_model_prologue"),
        ("player_actor_rva", "player_actor_prologue"), ("removal_head_rva", "removal_head_prologue"),
        ("removal_refusal_rva", "removal_refusal_prologue"), ("removal_group_rva", "removal_group_prologue"),
        ("simulator_check_rva", "simulator_check_prologue"),
        ("occupied_rva", "occupied_prologue"), ("detach_from_tug_rva", "detach_from_tug_prologue"),
        ("carrier_rva", "carrier_prologue"), ("pin_hitch_rva", "pin_hitch_prologue"),
        ("remove_vehicle_rva", "remove_vehicle_prologue"),
        ("owner_root_rva", "owner_root_prologue"),
        ("saved_spawn_rva", "saved_spawn_prologue"), ("vehicle_player_rva", "vehicle_player_prologue"),
        ("release_vector_rva", "release_vector_prologue"),
    ):
        match = re.search(rf"\b{signature}\[\]\s*\{{([^}}]+)\}}", source)
        if not match:
            raise ValueError(f"Missing native signature {signature}")
        image.match(value(name), bytes(int(byte.strip(), 16) for byte in match[1].split(",")))

    # The host compares the local player to the simulator after checking seats.
    image.match(0x109CDD0, bytes.fromhex("80bb395b01000075c5"))
    image.match(0x109CDAA, b"\x48\x8d\x05" + struct.pack("<i", value("simulator_refusal_rva") - 0x109CDB1))
    image.match(value("simulator_refusal_rva"), b"someone is driving it\0")
    # The load-out spawn log reads both indices after advancing the row pointer.
    for name, address in (("loadout_truck_offset", 0x100B892), ("loadout_tipper_offset", 0x100B867)):
        image.match(address, bytes.fromhex("8b86") + (value(name) - value("loadout_stride")).to_bytes(4, "little", signed=True))

    image.match(value("copy_size_rva"), bytes.fromhex("41b840040000"))  # 34 stock rows
    for name, rva, opcode, size in (
        ("loadout_active_offset", 0x1009C2D, "0fb6a9", 4),
        ("loadout_feeder_offset", 0x1009CE0, "488b91", 4),
        ("loadout_rows_offset", 0x100A001, "488bb3", 4),
        ("loadout_count_offset", 0x100A008, "486983", 4),
        ("loadout_stride", 0x100A00F, "", 4),
        ("loadout_truck_offset", 0x1009DA0, "486346", 1),
        ("owner_type_offset", 0x1357567, "488b95", 4),
        ("order_pending_offset", 0xD76A03, "440fb689", 4),
        ("host_offset", 0xC3724D, "8886", 4),
        ("online_offset", 0xC3723F, "c686", 4),
        ("online_offset", 0x10BF6DA, "4180ba", 4),
        ("editor_mode_offset", 0x109A5F4, "80b9", 4),
        ("read_only_world_offset", 0x109A5FD, "80b9", 4),
        ("shop_open_offset", 0x13705AD, "0fb683", 4),
        ("native_category_offset", 0x1370C58, "3883", 4),
        ("native_owned_offset", 0xD4ABDF, "488d89", 4),
        ("money_offset", 0x136E5A5, "c5fb1088", 4),
        ("local_player_offset", 0x13740D4, "8b90", 4),
        ("simulator_count_offset", 0xE14956, "483b91", 4),
        ("simulators_offset", 0xE1495F, "488b81", 4),
        ("simulators_offset", 0x109CD9E, "488b83", 4),
        ("placed_attachment_choice_offset", 0xA7AF35, "488d97", 4),
        ("placed_attachment_model_offset", 0xF96F20, "498d8c24", 4),
        ("filename_offset", 0xA53993, "488d8f", 4),
        ("filename_offset", 0x10DB09E, "4c8db5", 4),
        ("world_machines_offset", 0xD521CD, "488b81", 4),
        ("world_machines_count_offset", 0xD521B7, "4c8b81", 4),
        ("world_model_data_offset", 0x10DEBA7, "488b85", 4),
        ("world_model_data_offset", 0xA7AA38, "488b83", 4),
        ("world_model_data_offset", 0xD536E6, "498b81", 4),
        ("world_model_data_count_offset", 0xF62086, "488b83", 4),
        ("placed_owned_offset", 0xA7B252, "0fb687", 4),
        ("placed_owned_offset", 0xD536F1, "0fb680", 4),
        ("entry_ticks_offset", 0xDB161F, "8b91", 4),
        ("entry_target_offset", 0xDB16B1, "448b8b", 4),
        ("controlled_machine_offset", 0xDB1E23, "89b3", 4),
        ("control_mode_offset", 0xDB1E19, "c783", 4),
        ("dispatch_pending_offset", 0x10BF406, "4983ba", 4),
        ("dispatch_targets_offset", 0x10BF410, "498b92", 4),
        ("dispatch_effect_offset", 0x10BF57A, "4180ba", 4),
        ("tow_parent_offset", 0x109C827, "488b9a", 4),
        ("tow_parent_offset", 0x10B71C2, "4c8b82", 4),
        ("excavator_virtual_offset", 0x10E8357, "488b40", 1),
        ("excavator_tool_virtual_offset", 0x10E841D, "488b80", 4),
        ("work_attachment_virtual_offset", 0xD13F5B, "488b80", 4),
        ("hitch_eye_virtual_offset", 0x11EA1AD, "488b80", 4),
        ("carried_vehicle_virtual_offset", 0xD0CE84, "488b80", 4),
        ("hitchable_machines_offset", 0x11EA11F, "488b99", 4),
        ("hitchable_machines_offset", 0x10B6C4F, "4c8b8b", 4),
        ("hitchable_machines_count_offset", 0x11EA126, "488b81", 4),
        ("hitchable_machines_count_offset", 0x10B6C48, "488b83", 4),
        ("fit_work_tool_virtual_offset", 0x10EC90C, "488b58", 1),
        ("hitch_holder_virtual_offset", 0x109C861, "488b42", 1),
        ("physics_world_offset", 0x10EC932, "498d97", 4),
        ("physics_world_offset", 0x10E8455, "498d97", 4),
        ("terrain_rect_offset", 0x10DBC6C, "448b85", 4),
        ("terrain_cell_size_offset", 0x97CC17, "c4c17a109e", 4),
    ):
        image.match(rva, bytes.fromhex(opcode) + value(name).to_bytes(size, "little"))
    for rva, code in (
        # Site Register path rows, refusal and command flags
        (0x12E800D, "488b28488b4008488d0480488d44c500"),
        (0x12EA89B, "486393c8020000"),
        (0x12EAFA2, "41884740"),
        # Native order defaults, followed by Despawn clearing the low byte and setting the slot.
        (0x1361833, "c784248002000001000001c684248402000001c7842488020000ffffffffc684248c02000000"),
        (0x1361873, "c6842480020000008b0389842488020000"),
        # Local, remote and site owner classes in the native row builder.
        (0x1358831, "c684248801000000"),
        (0x13587D5, "c684248801000001"),
        (0x135757E, "c684248801000003"),
        # Native On Site list uses the owner's name from the row at +0x30.
        (0x135F1A8, "4c8b4f384c8b4730"),
        # Station wrapper, selection and detail row
        (0x1375426, "e9e57fffff"),
        (0x136E211, "85c0480f44ef"),
        (0x13607DB, "488b9c2480030000488bac2488030000488b4310488b7308"),
        (0x97DF89, "83f8010f84cd0e0000"),
        # Tab and card colors
        (0x136E246, "41b9e8641eff"),
        (0x13701F1, "41b9cdb680ff"),
        (0x13707C9, "41b916a08aff"),
        (0x1370856, "41b90000002d"),
        (0x137090F, "41b916a08a1e"),
        (0x13709A5, "bd16a08aff"),
        (0x1370FAE, "41b9e8641eff"),
        # Ownership counts and capacity
        (0x10E5B23, "498b86b0030000"),
        (0x10DDC28, "488bb8d0030000"),
        (0x10DDCF5, "4c39a0d8030000"),
        # Vehicles creates a new copy, On Site addresses the selected machine.
        (0x136439B, "c68424dc02000001"),
        (0x13616CE, "448b030fb64328c6842482020000014489842488020000"),
        (0x1361873, "c6842480020000008b0389842488020000"),
        (0x1357574, "803c02000f85780e0000c684248801000003"),
        (0x13583F6, "397424300f842d040000"),
        (0x1355C09, "4c8bbb80020000"),
        (0x1355C30, "4c8bab78020000"),
        (0x1341820, "4881c6c0000000"),
        (0x134182C, "807e2800"),
        (0x1358839, "8984248c010000"),
        (0x1358831, "c684248801000000"),
        # Order key, equipment choice and delivery flags
        (0xD7A84D, "4c8b4608"),
        (0xD7A86A, "4c8b4628"),
        (0xD7A87C, "488b5620"),
        (0xD7A885, "8b4640"),
        (0xD7A895, "0fb64644"),
        (0xD7A89F, "8b4648"),
        (0xD7A8A8, "0fb6464c"),
        # Driver and passenger arguments, control selection
        (0x124CE60, "486350044c89c9"),
        (0x124CE80, "48635004448b40084c89c9"),
        (0xDB1E19, "c783605b01000200000089b35c5b0100"),
        # Removal refusal and departure pass
        (0x109D7AF, "e9bcf5ffff"),
        (0x11B3F68, "e8a3a7baff"),
        # ImGui context and allocator
        (0x1844050, "488b05d166a700488b8020160000c6800b01000001"),
        (0x18366A0, "48890dd1ef4e00488915c2ef4e004c8905eb40a800"),
        # Editor, load and profile hooks
        (0xB32DE1, "888424b7000000"),
        (0xB14842, "c744242800000000"),
        (0x9F33AE, "84c0"),
        (0x96A03E, "488b8c24280f0500"),
        (0x96A47D, "31d2"),
    ):
        image.match(rva, bytes.fromhex(code))
    image.match(0x1E57BE0, struct.pack("<4f", 42 / 255, 35 / 255, 24 / 255, 1.0))
    image.match(0x1E57BF0, struct.pack("<4f", 179 / 255, 58 / 255, 43 / 255, 1.0))
    image.match(0x1E4D190, b"esc card\0")
    image.match(0x1E56920, b"station board\0")
    # Save restore and native attachment fitting
    image.call(0x10E6A7B, value("spawn_vehicle_rva"), 0x10E3150)
    image.call(0x10EC91A, value("work_tool_rva"), 0x10E3150)
    image.call(0x10E845F, value("fit_excavator_tool_rva"), 0x10E3150)
    # Profile, site collection and ownership strings
    image.call(0x97A21A, 0xB6EA10, 0x969D30)
    image.call(0x97B7F6, 0xB6EA10, 0x969D30)
    image.call(0x10DDC53, value("destroy_string_rva"), 0x10DB020)
    image.call(0x10DDCDC, value("next_node_rva"), 0x10DB020)
    image.call(0x10DEB9E, value("saved_spawn_rva"), 0x10DB020)
    image.call(0x10DEBB6, 0x1CB6910, 0x10DB020)
    image.call(0xD4ABF1, value("find_rva"), 0xD4ABD0)
    image.call(0xD54E81, value("insert_rva"), 0xD54D70)
    # Station and editor
    image.call(0x13740DD, value("station_slot_rva"), 0x136D410)
    image.call(0x1370E5B, value("measure_rva"), 0x136D410)
    # The owned badges must remain on the two card images that precede
    # the native per-model deployment counts.
    image.call(0x13713BB, 0x13417D0, 0x136D410)
    image.call(0x1373272, 0x13417D0, 0x136D410)
    image.call(0xB2E891, 0xA7A9A0, 0xB2E0B0)
    image.call(0xA7B277, 0x18E9C20, 0xA7A9A0)
    image.call(0xF96F13, 0x738530, 0xF96880)
    # Station fitted tool lookup and excavator controls
    image.call(0x1357595, value("fitted_slot_rva"), 0x1355BC0)
    image.call(0x1357610, value("excavator_body_rva"), 0x1355BC0)
    image.call(0x1357626, value("rotator_rva"), 0x1355BC0)
    image.call(0xD7EF89, value("rotator_refusal_rva"), 0xD7DA50)
    image.call(0xD7EFBF, value("set_rotator_rva"), 0xD7DA50)
    # Native removal, occupancy, hitch and roster
    image.call(0x10B969B, value("player_actor_rva"), value("remove_vehicle_rva"))
    image.call(0x10B96E6, value("removal_head_rva"), value("remove_vehicle_rva"))
    image.call(0x135753F, value("vehicle_player_rva"), 0x1355BC0)
    image.call(0x1357562, value("owner_root_rva"), 0x1355BC0)
    image.call(0x10B9736, value("vehicle_player_rva"), value("remove_vehicle_rva"))
    image.call(0x10B978C, 0x109D8A0, value("remove_vehicle_rva"))
    image.call(0x10B9797, 0x10B6440, value("remove_vehicle_rva"))
    # The same removal path queues the slot and model on a multiplayer host.
    image.call(0x10B64B4, 0x10AEAC0, 0x10B6440)
    image.call(0x10AEBAD, 0x1A8D8D0, 0x10AEAC0)
    image.call(0x109CD86, value("occupied_rva"), value("removal_refusal_rva"))
    image.call(0x109CE1B, value("removal_group_rva"), value("removal_refusal_rva"))
    image.call(0x10B64C7, value("removal_group_rva"), 0x10B6440)
    image.call(0x10B72F6, value("detach_from_tug_rva"), 0x10B6440)
    image.call(0x109C837, value("carrier_rva"), value("detach_from_tug_rva"))
    image.call(0x109C976, value("pin_hitch_rva"), value("detach_from_tug_rva"))
    image.call(0x10BF6BC, value("station_return_refusal_rva"), 0x10BF3A0)
    image.call(0x10B8E3D, 0x10B3F80, 0x10B6440)
    image.call(0x11B8B8B, 0xE44650, 0x11B3E80)
    image.call(0xD5EE9F, value("removal_group_rva"), value("roster_tick_rva"))
    image.call(0xD5EF0D, value("occupied_rva"), value("roster_tick_rva"))
    jump_table = 0x1E45E58
    for action, target in ((1, 0x124CDEB), (8, 0x124CE60), (9, 0x124CE80)):
        image.match(jump_table + 4 * action, struct.pack("<i", target - jump_table))
    # Leave native exit, scripted entry, restore, peer editor and deferred register calls alone.
    for call, callee, parent in (
        (0x967B28, 0xDB2960, 0x9669F0),
        (0x10EC718, 0xDB0A80, 0x10E3150),
        (0xFAE520, 0xDB26C0, 0xFAC0E0),
        (0xFAFFC1, 0xDB0A80, 0xFAC0E0),
        (0xFB07B2, 0xDB0A80, 0xFAC0E0),
        (0x9F3D92, 0xB32C80, 0x9F1210),
        (0xB14819, 0xB03B20, 0xB13D90),
        (0x9F3161, 0x19031C0, 0x9F1210),
        (0x12EAF44, 0x12D0180, 0x12E7070),
        (0x12EC62C, 0x12D3C40, 0x12E7070),
        (0x12D101E, 0x18B8BB0, 0x12D0180),
        (0x12D22BB, 0x18B8BB0, 0x12D0180),
        (0x12D4CC2, 0x18B8BB0, 0x12D3C40),
        (0x12D546A, 0x18B8BB0, 0x12D3C40),
    ):
        if call in hooks:
            raise ValueError(f"Unexpected overlapping hook at {call:#x}")
        image.call(call, callee, parent)

    manifest = (ROOT / "package/paid_vehicles/mod.toml").read_text(encoding="utf-8")
    if f'game = ["{BUILD}"]' not in manifest or f'game_id[] = "{BUILD}"' not in source:
        raise ValueError("Manifest and runtime must target the audited build")
    if '"pricing tuning"' in manifest or "Alt+Shift+V" in source:
        raise ValueError("Gameplay pricing editor shortcut is still present")
    print(f"Verified {len(hooks)} hook call sites and {image.probes} binary probes for Dirt Town {BUILD}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", nargs="?", type=Path, default=GAME)
    try:
        validate(parser.parse_args().exe)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"Native preflight failed: {error}\n")
