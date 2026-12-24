#pragma once
#include <stdint.h>

// Optional editor bridge. No STL objects, owning pointers or ImGui state cross DLLs.
// Call only from the supported local Mission panel, on the editor thread.
enum DMEditorOp { DM_READ=1, DM_WRITE, DM_SIZES };
struct DMSize { int selected, automatic; double minimum, maximum; }; // zero = open bound
struct DMEditorRules {
    int contract, reputation_enabled, required, earned, abandon;
    int legacy_models, edit_equipment;
    DMSize sizes[7]; // hauler, dozer, loader, excavator, roller, carrier, other
    int link_count, links[4096], blocked_count, blocked[4096];
};
using DMMeasure = void (*)(int category, const char* id, const char* label, double size, void* user);
using DMEditor = int (*)(uintptr_t site, int mission, DMEditorOp op, DMEditorRules* rules,
                         DMMeasure callback, void* user); // 1 = success, 0 = loading, -1 = error

