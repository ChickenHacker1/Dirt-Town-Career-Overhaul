#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>
#include "../../package/save_manager/linked_saves_api.h"

#include <cstring>

namespace {
constexpr char mod_id[] = "linked_saves_api_test";
const MLApi* loader;
const LSApi* saves;
uint64_t subscription;
char last_run[LS_ID_CAPACITY];
char last_member[LS_ID_CAPACITY];

void observe(uint32_t event, const LSContext* context, void*) {
    loader->Log(mod_id, "event=%u request=%llu run=%s member=%s checkpoint=%s",
                event, static_cast<unsigned long long>(context->request_id),
                context->run, context->member, context->checkpoint);
}

void frame(uintptr_t) {
    if (!saves) {
        auto module = GetModuleHandleW(L"save_manager.dll");
        const auto query = module ? reinterpret_cast<LSGetApiFn>(GetProcAddress(module, "LSGetApi")) : nullptr;
        saves = query ? query(LS_API_VERSION) : nullptr;
        if (!saves || saves->size < sizeof(LSApi)) { saves = nullptr; return; }
    }
    if (!subscription && saves->subscribe(observe, nullptr, &subscription) != LS_OK) return;
    LSContext context{};
    if (saves->context(&context) != LS_OK || context.state != LS_READY ||
        (!std::strcmp(last_run, context.run) && !std::strcmp(last_member, context.member))) return;
    std::memcpy(last_run, context.run, sizeof last_run);
    std::memcpy(last_member, context.member, sizeof last_member);
    LSLaunch filter{};
    std::memcpy(filter.run, context.run, sizeof filter.run);
    LSEntry entry{};
    unsigned slots = 0;
    while (saves->entry(LS_SLOT, &filter, slots, &entry) == LS_OK) ++slots;
    loader->Log(mod_id, "ready run=%s member=%s checkpoint=%s slots=%u",
                context.run, context.member, context.checkpoint, slots);
}
}

// This fixture is loaded for a playtest session and exits with the game.
BOOL WINAPI DllMain(HINSTANCE, DWORD event, LPVOID) {
    if (event == DLL_PROCESS_ATTACH) {
        loader = MLBind();
        if (loader && loader->Subscribe) loader->Subscribe(mod_id, ML_FRAME, reinterpret_cast<void*>(&frame));
    }
    return TRUE;
}
