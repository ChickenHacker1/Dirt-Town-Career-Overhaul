#pragma once

#include <windows.h>
#include <tlhelp32.h>
#include "framework/linked_saves_api.h"

namespace cash_control::linked_saves {

inline const LSApi* api() {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
    struct Close { HANDLE handle; ~Close() { CloseHandle(handle); } } close{snapshot};
    MODULEENTRY32W module{};
    module.dwSize = sizeof module;
    if (!Module32FirstW(snapshot, &module)) return nullptr;
    do {
        const auto get = reinterpret_cast<LSGetApiFn>(GetProcAddress(module.hModule, "LSGetApi"));
        const auto* table = get ? get(LS_API_VERSION) : nullptr;
        if (table && table->version == LS_API_VERSION && table->size >= offsetof(LSApi, new_save_linked) &&
            table->map_member && table->context) return table;
    } while (Module32NextW(snapshot, &module));
    return nullptr;
}

}
