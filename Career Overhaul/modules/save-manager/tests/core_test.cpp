#include "../core.hpp"

#include <cassert>
#include <fstream>
#include <iostream>

using namespace linked_saves;

int main(int argc, char** argv) {
    assert(argc == 2);
    const auto root = fs::absolute(fs::u8path(argv[1])) / fs::u8path(new_id());
    const Id group = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const Id quarry = "11111111111111111111111111111111";
    const Id valley = "22222222222222222222222222222222";
    Registry profile(root / "player-one");
    Registry other(root / "player-two");
    fs::create_directories(profile.saves());
    fs::create_directories(profile.profile / "linked-saves");
    std::ofstream(profile.profile / "linked-saves" / "groups.txt")
        << "linked-saves-groups-1\n" << group << ' ' << quarry << " Quarry\n"
        << group << ' ' << valley << " \"River Valley\"\n";
    const auto run = profile.start(group, quarry);
    const auto second = profile.start(group, valley);
    assert(run != second);
    auto runs = profile.read();
    assert(runs.at(run).number == 1 && runs.at(second).number == 2);
    assert(runs.at(run).slots.at(quarry).started && !runs.at(run).slots.at(valley).started);
    assert(!runs.at(second).slots.at(quarry).started && runs.at(second).slots.at(valley).started);
    profile.begin_visit(run, valley);
    profile.begin_visit(run, valley);
    const Marker marker{run, quarry, new_id()};
    const auto bytes = marker.encode();
    auto payload = std::string("DIGSAVEG") + static_cast<char>(bytes.size()) + bytes;
    const auto file = profile.saves() / "player-Quarry.save";
    std::ofstream(file, std::ios::binary) << payload;
    const auto parsed = read_marker(file);
    assert(parsed && parsed->run == run && parsed->member == quarry && parsed->checkpoint == marker.checkpoint);
    assert(!find_marker(payload + payload));
    assert(!Marker::decode(bytes + "a"));
    assert(!other.commit(marker, file));
    assert(profile.commit(marker, file) && !profile.commit(marker, file));
    assert(profile.commit({run, valley, new_id()}, profile.saves() / "player-Valley.save"));
    assert(profile.commit({run, quarry, new_id()}, profile.saves() / "player-Quarry.2.save"));
    bool blocked = false;
    try { profile.begin_visit(run, quarry); }
    catch (const std::exception&) { blocked = true; }
    assert(blocked);
    const Registry reloaded(profile.profile);
    runs = reloaded.read();
    assert(runs.at(run).slots.at(quarry).checkpoints.size() == 2);
    assert(runs.at(run).slots.at(quarry).checkpoints.back().order == 2);
    assert(runs.at(run).slots.at(valley).checkpoints.size() == 1);
    assert(runs.at(second).slots.at(valley).checkpoints.empty());
    assert(other.read().empty());
    const std::string renamed = "Quarry and Valley \"2026\"";
    const bool archived = true;
    assert(profile.manage(run, &renamed, &archived) == LS_OK);
    assert(reloaded.read().at(run).name == renamed && reloaded.read().at(run).archived);
    std::cout << "Linked Saves registry, checkpoint markers, two-map run isolation and restart passed.\n";
}
