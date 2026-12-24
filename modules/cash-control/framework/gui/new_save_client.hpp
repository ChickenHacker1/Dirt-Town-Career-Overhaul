#pragma once

#include <windows.h>
#include <tlhelp32.h>
#include "new_save_api.h"

namespace framework::gui::new_save {

inline void register_section(const DTNewSaveRuntime* runtime, const DTNewSaveProvider& provider, int32_t priority) {
    if (runtime && runtime->version == DT_NEW_SAVE_RUNTIME_V1 &&
        runtime->size >= offsetof(DTNewSaveRuntime, settings_draft) &&
        runtime->register_section)
        runtime->register_section(&provider, priority);
}

inline const DTNewSaveRuntime* settings_runtime() {
    struct Snapshot {
        HANDLE handle;
        ~Snapshot() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId())};
    if (snapshot.handle == INVALID_HANDLE_VALUE) return nullptr;
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (!Module32FirstW(snapshot.handle, &module)) return nullptr;
    do {
        const auto get = reinterpret_cast<DTGetNewSaveRuntimeFn>(GetProcAddress(module.hModule, "DTGetNewSaveRuntime"));
        const auto* runtime = get ? get(DT_NEW_SAVE_RUNTIME_V1) : nullptr;
        if (runtime && runtime->version == DT_NEW_SAVE_RUNTIME_V1 &&
            runtime->size >= offsetof(DTNewSaveRuntime, settings_draft)) return runtime;
    } while (Module32NextW(snapshot.handle, &module));
    return nullptr;
}

inline void* launch_settings(const char* section_id) {
    const auto* runtime = settings_runtime();
    return runtime && runtime->launch_draft ? runtime->launch_draft(section_id) : nullptr;
}

} // namespace framework::gui::new_save
