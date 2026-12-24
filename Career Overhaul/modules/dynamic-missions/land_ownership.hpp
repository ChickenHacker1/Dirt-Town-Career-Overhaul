#pragma once

#include "../land-ownership/package/land_ownership/land_ownership_api.h"
#include <windows.h>

namespace dynamic_missions {

inline LO_GetApiFn land_ownership_export() {
    auto module = GetModuleHandleW(L"land_ownership.dll");
    if (!module) module = GetModuleHandleW(L"land_ownership.1.dll");
    return module ? reinterpret_cast<LO_GetApiFn>(GetProcAddress(module, "LO_GetApi")) : nullptr;
}

inline const LO_ApiV5* land_ownership_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_5) : nullptr;
    if (!base || base->version != LO_API_VERSION_5 || base->size < sizeof(LO_ApiV5)) return nullptr;
    const auto* api = reinterpret_cast<const LO_ApiV5*>(base);
    return api->replace_work_access ? api : nullptr;
}

inline const LO_ApiV6* land_job_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_6) : nullptr;
    if (!base || base->version != LO_API_VERSION_6 || base->size < sizeof(LO_ApiV6)) return nullptr;
    const auto* api = reinterpret_cast<const LO_ApiV6*>(base);
    return api->replace_job_work && api->needs_job_inspection && api->inspect_job ? api : nullptr;
}

inline const LO_ApiV7* land_job_submission_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_7) : nullptr;
    if (!base || base->version != LO_API_VERSION_7 || base->size < sizeof(LO_ApiV7)) return nullptr;
    const auto* api = reinterpret_cast<const LO_ApiV7*>(base);
    return api->submit_job ? api : nullptr;
}

inline const LO_ApiV8* land_priced_job_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_8) : nullptr;
    if (!base || base->version != LO_API_VERSION_8 || base->size < sizeof(LO_ApiV8)) return nullptr;
    const auto* api = reinterpret_cast<const LO_ApiV8*>(base);
    return api->submit_priced_job ? api : nullptr;
}

inline const LO_ApiV9* land_job_site_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_9) : nullptr;
    if (!base || base->version != LO_API_VERSION_9 || base->size < sizeof(LO_ApiV9)) return nullptr;
    const auto* api = reinterpret_cast<const LO_ApiV9*>(base);
    return api->job_site_mode ? api : nullptr;
}

inline const LO_ApiV10* land_job_confirmation_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_10) : nullptr;
    if (!base || base->version != LO_API_VERSION_10 || base->size < sizeof(LO_ApiV10)) return nullptr;
    const auto* api = reinterpret_cast<const LO_ApiV10*>(base);
    return api->submit_confirmed_job ? api : nullptr;
}

inline const LO_ApiV11* land_history_api() {
    const auto get = land_ownership_export();
    const auto* base = get ? get(LO_API_VERSION_11) : nullptr;
    if (!base || base->version != LO_API_VERSION_11 || base->size < sizeof(LO_ApiV11)) return nullptr;
    const auto* table = reinterpret_cast<const LO_ApiV11*>(base);
    return table->visit_purchases ? table : nullptr;
}

inline const LO_Api* land_purchase_api(const LO_ApiV5* land) {
    if (!land || !land->base.enumerate_map_parcels) return nullptr;
    const auto& ownership = land->base.base.base.base;
    return ownership.subscribe && ownership.unsubscribe ? &ownership : nullptr;
}

}
