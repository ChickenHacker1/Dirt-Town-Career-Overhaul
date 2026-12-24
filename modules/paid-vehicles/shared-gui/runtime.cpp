#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>
#include "new_save.hpp"

namespace {
namespace panel = framework::gui::new_save;
constexpr char mod_id[] = "new_save_settings";

// Older modules recognize this as the first host in their alphabetical
// election and borrow their confirmed drafts from the same runtime.
constexpr DTNewSaveProvider legacy_bridge{
    DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), panel::detail::legacy_bridge_id, "New Save Settings",
    +[](const wchar_t*) -> void* { return nullptr; },
    +[](void*, const DTNewSaveWidgets*) -> int32_t { return 1; },
    +[](void*) {},
    +[]() -> int32_t { return panel::detail::installed; },
    &panel::find_local_launch_draft
};
}

extern "C" __declspec(dllexport) const DTNewSaveRuntime* DTGetNewSaveRuntime(uint32_t version) {
    return panel::detail::installed && version == DT_NEW_SAVE_RUNTIME_V1 ? &panel::detail::runtime : nullptr;
}

extern "C" __declspec(dllexport) const DTNewSaveProvider* DTGetNewSaveProvider(uint32_t version) {
    return version == DT_NEW_SAVE_V1 ? &legacy_bridge : nullptr;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (const auto* api = MLBind(); api && framework::gui::detail::game_is(*api, "8bc760ee0dcf")) {
            if (api->Log) api->Log(mod_id, "New Save Settings 0.2.9");
            if (!panel::install(*api, mod_id) && api->Log)
                api->Log(mod_id, "New Save Settings runtime hooks are unavailable");
        }
    }
    return TRUE;
}
