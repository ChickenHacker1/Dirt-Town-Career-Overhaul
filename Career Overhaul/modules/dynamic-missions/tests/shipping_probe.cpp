#include <modloader.h>
#include "../../save-manager/package/save_manager/save_manager_api.h"
#include "../../../shared-gui/new_save_api.h"
#include "../package/dynamic_missions/dynamic_missions_api.h"
#include "../package/dynamic_missions/editor_api.h"

#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace {
const uint8_t* game;
std::array<uint32_t, 17> calls{};
size_t registered;
bool subscribed;
const DTNewSaveProvider* provider;
bool tooltip_seen;

void check_settings(HMODULE module, bool available) {
    auto discover = reinterpret_cast<DTRegisterNewSaveSettingsFn>(GetProcAddress(module, "DTRegisterNewSaveSettings"));
    assert(discover);
    provider = nullptr;
    DTNewSaveRuntime runtime{DT_NEW_SAVE_RUNTIME_V1, sizeof(DTNewSaveRuntime)};
    runtime.register_section = [](const DTNewSaveProvider* section, int32_t priority) -> int32_t {
        assert(!provider && priority == 300 && !std::strcmp(section->module_id, "dynamic_missions"));
        assert(section->version == DT_NEW_SAVE_V1 && section->size == sizeof(*section));
        provider = section;
        return 1;
    };
    discover(&runtime);
    assert(bool(provider) == available);
    if (!provider) return;
    DTNewSaveWidgets widgets{};
    widgets.checkbox = [](const char* label, int32_t* checked) -> int32_t {
        assert(!std::strcmp(label, "Default to contract jobs") && *checked == 1);
        *checked = 0;
        return 1;
    };
    widgets.tooltip = [](const char* hint) {
        assert(std::strstr(hint, "unconfigured") && std::strstr(hint, "Map rules"));
        tooltip_seen = true;
    };
    for (const bool modern : {false, true}) {
        widgets.size = modern ? sizeof(widgets) : offsetof(DTNewSaveWidgets, tooltip);
        auto* draft = provider->begin(L"stock.toml");
        assert(draft && provider->draw(draft, &widgets) && tooltip_seen == modern);
        provider->destroy(draft);
    }
}

void log(const char* mod, const char* format, ...) {
    assert(std::strcmp(mod, "dynamic_missions") == 0);
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
    std::putchar('\n');
}

int hook(const char* mod, uint32_t site, uint32_t target, void* replacement, void** original) {
    assert(std::strcmp(mod, "dynamic_missions") == 0 && replacement && original);
    assert(registered < calls.size());
    for (size_t i = 0; i < registered; ++i) assert(calls[i] != site);
    int32_t displacement = 0;
    std::memcpy(&displacement, game + site + 1, sizeof displacement);
    if (game[site] != 0xe8 || int64_t{site} + 5 + displacement != target) return 0;
    calls[registered++] = site;
    *original = const_cast<uint8_t*>(game + target);
    return 1;
}

int subscribe(const char* mod, int event, void* fn) {
    assert(std::strcmp(mod, "dynamic_missions") == 0 && event == ML_FRAME && fn && !subscribed);
    subscribed = true;
    return 1;
}
}

int wmain(int count, wchar_t** args) {
    assert(count == 3);
    const auto executable = CreateFileW(args[1], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(executable != INVALID_HANDLE_VALUE);
    const auto image = CreateFileMappingW(executable, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    assert(image);
    game = static_cast<const uint8_t*>(MapViewOfFile(image, FILE_MAP_READ, 0, 0, 0));
    assert(game);

    wchar_t host[MAX_PATH]{};
    const auto host_size = GetModuleFileNameW(nullptr, host, MAX_PATH);
    assert(host_size && host_size < MAX_PATH);
    const auto loader_path = std::filesystem::path(host).parent_path() / L"version.dll";
    const auto loader = LoadLibraryW(loader_path.c_str());
    assert(loader);
    using Bind = void (*)(const MLApi*);
    const auto bind = reinterpret_cast<Bind>(GetProcAddress(loader, "DTBindFixtureApi"));
    assert(bind);
    MLApi api{};
    api.version = ML_API_VERSION;
    api.loader_version = api.version >= 5 ? "4.1.2" : "4.0.6-community.1";
    api.game = const_cast<uint8_t*>(game);
    api.game_id = "8bc760ee0dcf";
    api.engine = 1;
    api.Log = &log;
    api.HookCall = &hook;
    api.Subscribe = &subscribe;
    bind(&api);

    const auto module = LoadLibraryW(std::filesystem::absolute(args[2]).c_str());
    assert(module && registered == calls.size() && subscribed);
    check_settings(module, false);
    auto get_provider = reinterpret_cast<SMGetProviderFn>(GetProcAddress(module, "SMGetProvider"));
    SMApi manager{};
    manager.size = sizeof manager;
    manager.version = SM_API_VERSION;
    assert(get_provider && !get_provider(nullptr) && !get_provider(&manager));
    manager.context = [](SMContext*) -> int32_t { return SM_UNAVAILABLE; };
    manager.generate_id = [](char*) -> int32_t { return SM_UNAVAILABLE; };
    manager.read = [](const char*, uint32_t, const char*, SMVisitor, void*) -> int32_t { return SM_UNAVAILABLE; };
    manager.commit = [](const SMTransaction*) -> int32_t { return SM_UNAVAILABLE; };
    auto* checkpoint = get_provider(&manager);
    check_settings(module, true);
    assert(checkpoint && checkpoint->size == sizeof(SMProvider) && checkpoint->effect);
    assert(checkpoint->scope_mask == ((1u << SM_CHECKPOINT) | (1u << SM_PLAYTHROUGH)));
    assert(checkpoint->collect && checkpoint->restore && checkpoint->migrate && checkpoint->observe && checkpoint->validate);
    for (auto hook_site : calls) assert(hook_site != 0xFD1281 && hook_site != 0x10E0365 && hook_site != 0x10E0A73);
    const auto export_api = reinterpret_cast<DMGetMissionApiFn>(GetProcAddress(module, "DMGetMissionApi"));
    assert(export_api && !export_api(0) && !export_api(DM_MISSION_API_V2 + 1));
    const auto* missions = export_api(DM_MISSION_API_V1);
    assert(missions && missions->version == DM_MISSION_API_V1 && missions->size == sizeof(DMMissionApi) &&
           missions->offer_size == sizeof(DMMissionOffer) && missions->visit_offers && missions->decide_offer &&
           missions->unlock_offer);
    const auto* v2 = export_api(DM_MISSION_API_V2);
    assert(v2 && v2->version == DM_MISSION_API_V2 && v2->size == sizeof(DMMissionApiV2));
    assert(reinterpret_cast<const DMMissionApiV2*>(v2)->abandon_offer(0, 0) == DM_RESULT_UNAVAILABLE);
    const auto visitor = [](const DMMissionOffer*, void*) { assert(false); };
    assert(missions->visit_offers(0, visitor, nullptr) == DM_RESULT_UNAVAILABLE);
    assert(missions->decide_offer(0, 0, DM_OFFER_ACCEPTED) == DM_RESULT_UNAVAILABLE);
    assert(missions->unlock_offer(0, 0) == DM_RESULT_UNAVAILABLE);
    // Mission Builder reads ID -1 before the editor allocates a native mission ID.
    const auto editor = reinterpret_cast<DMEditor>(GetProcAddress(module, "DM_EditorV1"));
    assert(editor);
    const auto root = std::filesystem::absolute("build/shipping") / std::to_string(GetCurrentProcessId());
    const auto path = root / "Dirt Town/test/sites/test/test.toml";
    std::filesystem::create_directories(path.parent_path());
    assert(SetEnvironmentVariableW(L"APPDATA", root.c_str()));
    const auto filename = path.u8string();
    alignas(16) std::array<uint8_t, 0x6000> site{};
    const uintptr_t location[]{reinterpret_cast<uintptr_t>(filename.data()), filename.size()};
    std::memcpy(site.data() + 0x5D20, location, sizeof location);
    DMEditorRules draft{};
    int result = 0;
    for (int attempt = 0; attempt < 1000 && !result; ++attempt) {
        result = editor(reinterpret_cast<uintptr_t>(site.data()), -1, DM_READ, &draft, nullptr, nullptr);
        if (!result) Sleep(3);
    }
    assert(result == 1 && draft.contract && !draft.required && !draft.link_count);
    for (const auto& equipment : draft.sizes) assert(!equipment.selected);
    std::puts("Mission Builder draft starts as a contract without requirements.");
    FreeLibrary(module);

    api.game_id = "c0b48cb517ec"; // The loader supports staging4. These native hooks do not.
    registered = 0;
    subscribed = false;
    const auto unsupported = LoadLibraryW(std::filesystem::absolute(args[2]).c_str());
    assert(unsupported && registered == 0 && !subscribed);
    check_settings(unsupported, false);
    FreeLibrary(unsupported);
    FreeLibrary(loader);
    UnmapViewOfFile(game);
    CloseHandle(image);
    CloseHandle(executable);
    std::puts("Shipping DLL passed checked hook registration, frame subscription, New Save Settings, API export, and unsupported-build guard.");
}
