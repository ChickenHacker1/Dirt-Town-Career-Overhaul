#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <array>
#include <cassert>
#include <fstream>
#include <iterator>
#include "../../../shared-gui/new_save.hpp"
#include "../mod.cpp"
#include "../new_save.cpp"
#include "../../save-manager/manager.hpp"

static bool linked_installed;
static LSContext linked_context{};
static bool joining_group;

extern "C" __declspec(dllexport) const LSApi* LSGetApi(uint32_t version) {
    static const LSApi fixture{
        LS_API_VERSION, sizeof(LSApi),
        +[](LSContext* out) -> int32_t { *out = linked_context; return LS_OK; },
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        +[](const wchar_t*, LSEntry* out) -> int32_t { *out = {}; return LS_NOT_FOUND; },
        +[]() -> int32_t { return joining_group; }
    };
    return linked_installed && version == LS_API_VERSION ? &fixture : nullptr;
}

extern "C" __declspec(dllexport) const DTNewSaveRuntime* DTGetNewSaveRuntime(uint32_t version) {
    namespace panel = framework::gui::new_save;
    return panel::detail::installed && version == DT_NEW_SAVE_RUNTIME_V1 ? &panel::detail::runtime : nullptr;
}

namespace {
constexpr std::string_view stock = "start = 1\ncredits = 4500.25\nclasses = ['native', 'paid_vehicles:group1:x:dozer:1']\n";
fs::path player;
std::string staged;
bool reject_write;
void write_text(const fs::path& file, std::string_view data) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream << data;
    stream.close();
    assert(stream);
}

std::string read_text(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    assert(stream);
    return {std::istreambuf_iterator<char>(stream), {}};
}

size_t test_bytes(const void* data, size_t element, size_t count, void*) {
    assert(element == 1);
    staged.assign(static_cast<const char*>(data), count);
    return count;
}

bool test_write(const NativeString* file, const char* data, size_t size) {
    // Another mod in the profile hook chain still sees the current native credits and classes.
    assert(std::string_view(data, size).find("[cash_control]") == std::string_view::npos);
    if (write_scoped_bytes(data, 1, size, nullptr) != size || reject_write) return false;
    write_text(native_path(file), staged);
    return true;
}

struct TestSite {
    alignas(double) std::array<uint8_t, native_build::online_offset + 8> memory{};
    std::string filename;
    uintptr_t site() { return reinterpret_cast<uintptr_t>(memory.data()); }
    double& cash() { return *reinterpret_cast<double*>(site() + money_offset); }
    void open(const fs::path& map, std::string run={}) {
        filename = map.u8string();
        *reinterpret_cast<NativeString*>(site() + pricing_site::filename_offset) = {filename.c_str(), filename.size(), {}};
        sm::close();
        const auto root = player.parent_path();
        sm::start(root);
        sm::active_site = site();
        const auto role = !native_build::online(site()) ? SM_SOLO : native_build::guest(site()) ? SM_GUEST : SM_HOST;
        sm::resolve(role,run,run,run);
        cash() = 4500.25;
        assert(sm::wallet->open(&sm::ctx,root.c_str(),&cash()) == SM_OK);
    }
};

void test_new_save(const fs::path& workshop, const fs::path& ordinary_map, const NativeString& destination) {
    namespace panel = framework::gui::new_save;
    namespace setup = panel::detail;
    using setup::Command;
    const auto* cash = &cash_control::cash_provider;
    struct RegisterRow { const wchar_t* text; size_t length; wchar_t storage[8]; uint64_t extra; };
    static_assert(sizeof(RegisterRow) == 0x28);
    const auto first = workshop.native(), second = ordinary_map.native();
    const std::array<RegisterRow, 2> rows{{{first.c_str(), first.size(), {}, 0}, {second.c_str(), second.size(), {}, 0}}};
    const std::array<uintptr_t, 2> paths{reinterpret_cast<uintptr_t>(rows.data()), rows.size()};

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1200, 840};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    MLApi loader{};
    loader.ImGui = +[](MLImGui* gui) {
        gui->context = ImGui::GetCurrentContext();
        ImGui::GetAllocatorFunctions(&gui->alloc, &gui->free, &gui->user);
        return 1;
    };
    setup::loader = &loader;
    setup::installed = true;
    setup::runtime_id = "shared_gui_fixture";
    cash_control::enable_new_save_settings();
    setup::discover_sections(); // Discover the registration export from this executable.
    assert(setup::registered.size() == 1 && setup::registered.front().provider == cash);
    setup::original_resolve[0] = reinterpret_cast<void*>(+[](Command* out, uintptr_t, Command* input) {
        out->action = input->action;
        out->row = input->row;
        return out;
    });
    setup::original_resolve[1] = setup::original_resolve[0];
    static bool second_resolver = false;
    static std::array<uint8_t, 0x2CD> warning_board{};
    static bool warning = false;
    setup::original_save_warning = reinterpret_cast<void*>(+[](const char*, void*, void*, setup::NativeChoices*, void*) {
        return setup::draft ? 0 : 1; // Start Fresh was selected on the warning.
    });
    setup::original_menu = reinterpret_cast<void*>(+[](Command* out, uintptr_t, uintptr_t, uintptr_t, uintptr_t a,
                                                         uintptr_t b, uintptr_t) {
        if (warning) {
            if (setup::draw_save_warning("", nullptr, nullptr, nullptr, nullptr) == 1)
                out->action = warning_board[0x2CC] ? 3 : 1;
            return out;
        }
        Command input{};
        input.action = static_cast<unsigned>(a);
        input.row = b;
        input.text = input.storage;
        return second_resolver ? setup::resolve_action<1>(out, 0, &input) :
                                 setup::resolve_action<0>(out, 0, &input);
    });
    const auto draw = [&](unsigned action = 0, size_t row = 0, std::string* rendered = nullptr) {
        ImGui::NewFrame();
        if (rendered) ImGui::LogToBuffer();
        Command out{};
        assert(setup::draw_menu(&out, 0, reinterpret_cast<uintptr_t>(&paths),
                                reinterpret_cast<uintptr_t>(warning_board.data()), action, row, 0) == &out);
        if (rendered) {
            *rendered = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        }
        ImGui::Render();
        return out.action;
    };
    const auto click_start = [&] {
        draw();
        const auto* popup = ImGui::FindWindowByName("##dt_new_save");
        assert(popup && popup->Active);
        const float x = popup->DC.CursorStartPos.x + ImGui::CalcTextSize("Cancel").x + 27.f;
        const float y = popup->DC.CursorMaxPos.y - ImGui::GetFrameHeight() * 0.5f;
        io.AddMousePosEvent(x, y);
        draw();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        draw();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        return draw();
    };
    const auto cash_settings = []() -> cash_control::CashDraft& {
        assert(setup::draft && !setup::draft->sections.empty());
        for (const auto& section : setup::draft->sections) {
            if (section.provider == &cash_control::cash_provider)
                return *static_cast<cash_control::CashDraft*>(section.state);
        }
        throw std::runtime_error("Missing Cash Control section");
    };

    assert(draw(2) == 2 && !setup::draft && !setup::approved); // Host an existing save.
    assert(draw(4) == 4 && !setup::draft);
    std::string rendered;
    warning = true;
    for (const uint8_t hosted : {0, 1}) {
        warning_board[0x2CC] = hosted;
        assert(draw() == 0 && setup::draft);
        const unsigned fresh = hosted ? 3 : 1;
        assert(setup::draft->action == fresh && click_start() == fresh && setup::approved);
    }
    warning = false;
    assert(draw(3, 1) == 0 && setup::draft && !cash_settings().isolated);
    draw(0, 0, &rendered);
    assert(rendered.find("Host New Save") != rendered.npos);
    assert(click_start() == 3 && !setup::draft && setup::approved && setup::approved->row == 1);
    assert(draw(2, 1) == 2 && !setup::approved && !setup::draft); // Hosting canceled before launch.
    assert(draw(3) == 0 && setup::draft && cash_settings().isolated);
    io.AddKeyEvent(ImGuiKey_Escape, true);
    assert(draw() == 0 && !setup::approved && !setup::draft);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();
    assert(draw(1, 1, &rendered) == 0 && setup::draft && !cash_settings().isolated);
    draw(0, 1, &rendered);
    assert(rendered.find("New Save Settings") != rendered.npos && rendered.find("Starting Cash") != rendered.npos);
    assert(rendered.find("Cash Control") == rendered.npos && rendered.find("Start New Save") != rendered.npos);
    assert(std::string_view(cash_settings().amount.data()) == "0");
    io.AddKeyEvent(ImGuiKey_Escape, true);
    assert(draw() == 0 && !setup::draft && !setup::approved);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();
    assert(draw(1) == 0 && setup::draft && cash_settings().isolated);
    assert(std::string_view(cash_settings().amount.data()) == "720");
    io.AddKeyEvent(ImGuiKey_Escape, true);
    assert(draw() == 0 && !setup::draft && !setup::approved);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();

    struct OtherSettings { int32_t value = 0; };
    static int released = 0;
    static ImVec2 details_button;
    static ImRect details_bounds;
    static bool details_visible = false;
    static bool outline_fits = false;
    const DTNewSaveProvider other{
        DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), "another_mod", "Another Mod",
        +[](const wchar_t*) -> void* { return new OtherSettings; },
        +[](void* draft, const DTNewSaveWidgets* ui) -> int32_t {
            auto& settings = *static_cast<OtherSettings*>(draft);
            ui->checkbox("Other mod setting", &settings.value);
            details_visible = ui->begin_settings("Advanced setup", "Advanced setup") != 0;
            if (details_visible) {
                ui->text("Advanced configuration");
                ui->end_settings();
            } else {
                const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                details_bounds = {min, max};
                details_button = {(min.x + max.x) * .5f, (min.y + max.y) * .5f};
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride)) {
                    const float outset = framework::gui::paper_button_outset();
                    const auto* draw_list = ImGui::GetWindowDrawList();
                    const auto clip_min = draw_list->GetClipRectMin(), clip_max = draw_list->GetClipRectMax();
                    outline_fits = clip_min.x <= min.x - outset && clip_min.y <= min.y - outset &&
                                   clip_max.x >= max.x + outset && clip_max.y >= max.y + outset;
                }
                ui->tooltip("Advanced setup tooltip");
            }
            return settings.value;
        },
        +[](void* draft) { ++released; delete static_cast<OtherSettings*>(draft); },
        nullptr, nullptr
    };
    setup::registered.clear();
    setup::discovery_complete = false;
    assert(setup::runtime.register_section(&other, 200));
    assert(setup::runtime.register_section(&other, 200));
    assert(!setup::runtime.register_section(&other, 50));
    assert(setup::registered.size() == 1);
    setup::discovery_complete = true;
    assert(draw(1) == 0 && setup::draft && setup::draft->sections.size() == 1);
    draw(0, 0, &rendered);
    assert(rendered.find("New Save Settings") != rendered.npos && rendered.find("Other mod setting") != rendered.npos);
    assert(rendered.find("Starting Cash") == rendered.npos);
    io.AddKeyEvent(ImGuiKey_Escape, true);
    assert(draw() == 0 && !setup::draft && !setup::approved && released == 1);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();

    setup::discovery_complete = false;
    DTRegisterNewSaveSettings(&setup::runtime);
    setup::sort_sections();
    assert(setup::registered.size() == 2 && setup::registered.front().provider == cash);
    setup::discovery_complete = true;
    assert(draw(1) == 0 && setup::draft && setup::draft->sections.size() == 2);
    draw(0, 0, &rendered);
    assert(rendered.find("Cash Control") != rendered.npos && rendered.find("Another Mod") != rendered.npos);
    assert(rendered.find("Other mod setting") != rendered.npos && rendered.find("Starting Cash") != rendered.npos);
    assert(rendered.find("Use the linked run's cash account") == rendered.npos);
    assert(rendered.find("Advanced configuration") == rendered.npos);
    const float original_delta = io.DeltaTime;
    io.DeltaTime = .1f;
    for (int frame = 0; frame < 10; ++frame) {
        io.AddMousePosEvent(details_button.x, details_button.y);
        draw();
    }
    io.DeltaTime = original_delta;
    assert(outline_fits);
    const auto& windows = ImGui::GetCurrentContext()->Windows;
    const auto tooltip = std::find_if(windows.begin(), windows.end(), [](const ImGuiWindow* window) {
        return window->Active && (window->Flags & ImGuiWindowFlags_Tooltip);
    });
    assert(tooltip != windows.end() && !(*tooltip)->Rect().Overlaps(details_bounds));
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    draw();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    draw();
    draw(0, 0, &rendered);
    assert(details_visible && rendered.find("Advanced configuration") != rendered.npos);
    io.AddKeyEvent(ImGuiKey_Escape, true);
    assert(draw() == 0 && setup::draft && !setup::approved);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();
    assert(!details_visible);
    io.AddKeyEvent(ImGuiKey_Escape, true);
    assert(draw() == 0 && !setup::draft && !setup::approved && released == 2);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();

    assert(draw(1) == 0 && setup::draft);
    std::strcpy(cash_settings().amount.data(), "-1");
    auto& other_settings = *static_cast<OtherSettings*>(setup::draft->sections.back().state);
    other_settings.value = 1;
    assert(click_start() == 0 && setup::draft && !setup::approved);
    std::strcpy(cash_settings().amount.data(), "194.75");
    other_settings.value = 0;
    assert(click_start() == 0 && setup::draft && !setup::approved);
    other_settings.value = 1;
    assert(click_start() == 1 && !setup::draft && setup::approved);
    TestSite world;
    static std::function<void()> load_world;
    setup::original_run = reinterpret_cast<void*>(+[](uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
        uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
        uintptr_t, uintptr_t, uintptr_t) {
        load_world();
        return 1;
    });
    const auto launch = [&](const fs::path& map) {
        const auto map_name = map.u8string();
        const NativeString native{map_name.c_str(), map_name.size(), {}};
        assert(setup::run_site(0, 0, reinterpret_cast<uintptr_t>(&native), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0) == 1);
    };
    load_world = [&] {
        const auto* extra = static_cast<OtherSettings*>(panel::launch_settings(other.module_id));
        assert(extra && extra->value == 1);
        world.open(workshop);
        assert(account.scope == SM_PLAYTHROUGH && !cash_control::take_new_save_cash());
    };
    launch(workshop);
    assert(released == 3 && !panel::launch_settings(other.module_id) && !setup::approved);
    assert(world.cash() == 194.75 && account.revision == 1);
    world.cash() = 210.25;
    assert(flush_balance() == SM_OK && account.revision == 2);
    assert(cash_control::read_cash(native_path(&destination)).legacy == 4500.25);
    linked_installed = joining_group = true;
    assert(draw(1) == 0 && setup::draft);
    draw();
    if constexpr (framework::release_features::linked_maps) {
        assert(cash_settings().linked_map && cash_settings().share_linked);
        static_cast<OtherSettings*>(setup::draft->sections.back().state)->value = 1;
        assert(click_start() == 1 && setup::approved);
        const auto run = linked_saves::new_id();
        load_world = [&] {
            world.open(workshop,run);
            assert(account.scope == SM_RUN && world.cash() == 720);
        };
        launch(workshop);
        world.cash() = 37.75;
        assert(flush_balance() == SM_OK);
        world.open(ordinary_map,run);
        assert(world.cash() == 37.75);
        world.open(ordinary_map,linked_saves::new_id());
        assert(world.cash() == 0);
        // A legacy linked checkpoint must identify this exact run and have
        // a real balance. It must not seed a replacement if the reference is broken.
        const auto old_run = linked_saves::new_id();
        const auto import_run = [&](const std::string& reference, int expected) {
            sm::close();
            const auto root = player.parent_path();
            sm::start(root);
            sm::active_site = world.site();
            sm::live.records[{"cash_control","account"}] = {"cash_control","account",1,"cash_control:2:run:"+reference};
            sm::resolve(SM_SOLO,old_run,old_run,old_run);
            world.cash() = 4500.25;
            assert(sm::wallet->open(&sm::ctx,root.c_str(),&world.cash()) == expected);
        };
        import_run(run,SM_CONFLICT);
        import_run(old_run,SM_MISSING);
        write_text(player / "cash-control-balances.toml","version = 1\n[balances]\n'run/"+old_run+"' = 87.75\n");
        import_run(old_run,SM_OK);
        assert(world.cash() == 87.75 && account.scope == SM_RUN);
        world.cash() = 30;
        assert(flush_balance() == SM_OK);
        import_run(old_run,SM_OK);
        assert(world.cash() == 30);
    } else {
        assert(!(provider.scope_mask & (1u<<SM_RUN)));
        rendered.clear();
        draw(0, 0, &rendered);
        assert(!cash_settings().linked_map && !cash_settings().share_linked);
        assert(rendered.find("linked") == rendered.npos && rendered.find("shared account") == rendered.npos);
        assert(rendered.find("Isolate this save") != rendered.npos);
        setup::resolve_draft(setup::Choice::cancel);
        for (const auto prefix : {"run/", "legacy:cash_control:2:run:"}) {
            auto id = prefix + linked_saves::new_id();
            SMRecord record{};
            record.version = data_version;
            record.scope = SM_CHECKPOINT;
            record.key = "account";
            record.bytes = id.data();
            record.length = id.size();
            assert(validate_wallet(&record,nullptr) == SM_INVALID);
        }
    }
    linked_installed = joining_group = false;
    load_world = {};
    ImGui::DestroyContext();
    setup::registered.clear();
    setup::discovery_complete = false;
    sm::close();
}

fs::path make_map(const fs::path& sites, std::wstring_view name) {
    auto path = sites / name / name;
    path += L".toml";
    fs::create_directories(path.parent_path());
    write_text(path, "name = 'Fixture'\n");
    return path;
}

fs::path make_map(std::wstring_view name) { return make_map(player.parent_path() / L"sites", name); }

fs::path install_map(const fs::path& source, const fs::path& sites) {
    const auto folder = sites / source.parent_path().filename();
    fs::create_directories(folder);
    fs::copy_file(source, folder / source.filename());
    return folder / source.filename();
}

fs::path subscribe_to_map(const fs::path& source, std::wstring_view id, bool add_author = false) {
    const auto folder = player.parent_path() / L"workshop" / id;
    fs::create_directories(folder);
    const auto installed = folder / source.filename();
    if (add_author) {
        const auto text = read_text(source);
        const auto begin = text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
        write_text(installed, "author = \"Publisher\"\n" + text.substr(begin));
    } else {
        fs::copy_file(source, installed);
    }
    return installed;
}

void configure_cash(fs::path map, std::string_view settings) {
    map.replace_extension(L".cash-control.toml");
    write_text(map, settings);
}

struct GameImage {
    HANDLE file;
    HANDLE mapping;
    uint8_t* base;

    explicit GameImage(const wchar_t* filename) {
        file = CreateFileW(filename, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(file != INVALID_HANDLE_VALUE);
        mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE, 0, 0, nullptr);
        assert(mapping);
        base = static_cast<uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        assert(base);
    }

    ~GameImage() {
        UnmapViewOfFile(base);
        CloseHandle(mapping);
        CloseHandle(file);
    }

    template<class T> void write(uintptr_t rva, const T& value) const {
        DWORD before = 0;
        assert(VirtualProtect(base + rva, sizeof(value), PAGE_EXECUTE_WRITECOPY, &before));
        std::memcpy(base + rva, &value, sizeof(value));
        DWORD ignored = 0;
        assert(VirtualProtect(base + rva, sizeof(value), before, &ignored));
    }

    void prepare() const {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        const auto& directories = pe->OptionalHeader.DataDirectory;
        const auto preferred = pe->OptionalHeader.ImageBase;
        const auto actual = reinterpret_cast<uintptr_t>(base);
        const auto& relocations = directories[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        for (size_t offset = 0; actual != preferred && offset < relocations.Size;) {
            const auto* block = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(base + relocations.VirtualAddress + offset);
            if (!block->SizeOfBlock) break;
            const auto* entries = reinterpret_cast<const WORD*>(block + 1);
            for (size_t i = 0; i < (block->SizeOfBlock - sizeof(*block)) / sizeof(WORD); ++i) {
                if (entries[i] >> 12 != IMAGE_REL_BASED_DIR64) continue;
                const auto rva = block->VirtualAddress + (entries[i] & 0xfff);
                const auto old = *reinterpret_cast<const uintptr_t*>(base + rva);
                if (old >= preferred && old < preferred + pe->OptionalHeader.SizeOfImage)
                    write(rva, actual + (old - preferred));
            }
            offset += block->SizeOfBlock;
        }

        auto* imports = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directories[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
        for (; imports->Name; ++imports) {
            const char* name = reinterpret_cast<const char*>(base + imports->Name);
            if (std::strncmp(name, "api-ms-win-crt-", 15) && _stricmp(name, "KERNEL32.dll")) continue;
            const auto module = GetModuleHandleA(name) ? GetModuleHandleA(name) : LoadLibraryA(name);
            assert(module);
            auto* thunk = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + imports->OriginalFirstThunk);
            auto slot = imports->FirstThunk;
            for (; thunk->u1.AddressOfData; ++thunk, slot += sizeof(IMAGE_THUNK_DATA64)) {
                const auto* by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + thunk->u1.AddressOfData);
                const auto symbol = IMAGE_SNAP_BY_ORDINAL64(thunk->u1.Ordinal)
                    ? GetProcAddress(module, MAKEINTRESOURCEA(IMAGE_ORDINAL64(thunk->u1.Ordinal)))
                    : GetProcAddress(module, by_name->Name);
                if (symbol) write(slot, symbol);
            }
        }

        // Route the native writer's fwrite through the hook in this private game image only.
        constexpr uintptr_t call = 0x8AD9F5;
        constexpr uintptr_t relay = 0x1AFF7A0;
        write<uint8_t>(0x1AFF790, 0xC3); // Stub the game-loop logger.
        std::array<uint8_t, 12> jump{0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
        const auto target = reinterpret_cast<uintptr_t>(&write_scoped_bytes);
        std::memcpy(jump.data() + 2, &target, sizeof(target));
        write(relay, jump);
        write(call + 1, static_cast<int32_t>(relay - (call + 5)));
        assert(FlushInstructionCache(GetCurrentProcess(), nullptr, 0));
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    assert(argc == 2);
    constexpr bool sharing = framework::release_features::linked_maps;
    wchar_t executable[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr, executable, MAX_PATH));
    const auto fixture = fs::path(executable).parent_path() / (L"cash-wallets-" + std::to_wstring(GetCurrentProcessId()));
    assert(SetEnvironmentVariableW(L"APPDATA", fixture.c_str()));
    player = fixture / L"Dirt Town/123/player";
    fs::create_directories(player);
    const auto file = player / L"owned.toml";
    const auto file_utf8 = file.u8string();
    const NativeString destination{file_utf8.c_str(), file_utf8.size(), {}};
    write_text(file, stock);

    original_write = reinterpret_cast<void*>(&test_write);
    original_bytes = reinterpret_cast<void*>(&test_bytes);
    installed = true;
    assert(!SMGetProvider(nullptr) && !SMGetWallet(2));
    assert(sm::register_provider(SMGetProvider(&sm::api)) == SM_OK);
    sm::wallet = SMGetWallet(SM_API_VERSION);
    double* inactive = nullptr;
    assert(balance_slot(1,&inactive) == CC_CASH_UNAVAILABLE);
    TestSite game;
    const auto valley = make_map(L"Valley");
    const auto quarry = make_map(L"Quarry");
    const auto depot = make_map(L"Depot");
    const auto port = make_map(L"Port");
    const auto unconfigured = make_map(L"Unconfigured");
    const auto old_group = make_map(L"Old Group");
    const auto invalid = make_map(L"Invalid Settings");
    configure_cash(valley, "version = 1\nenabled = true\nstarting_cash = 500.25\n");
    configure_cash(quarry, "version = 1\nenabled = true\n");
    configure_cash(depot, "version = 1\nenabled = true\ngroup = 'rail-career'\nstarting_cash = 120.50\n");
    configure_cash(port, "version = 1\nenabled = true\ngroup = 'rail-career'\nstarting_cash = 900\n");
    configure_cash(old_group, "version = 1\ngroup = 'rail-career'\n");
    configure_cash(invalid, "version = 1\nenabled = true\nstarting_cash = -10\n");
    const auto key = cash_control::group_key("rail-career", "0123456789abcdef0123456789abcdef");
    assert(key == "group/rail-career");
    assert(cash_control::group_key({}, "0123456789abcdef0123456789abcdef") == "paid-vehicles/0123456789abcdef0123456789abcdef");

    const auto save = [&](const char* amount) {
        const auto data = std::string("start = 1\ncredits = ") + amount +
            "\nclasses = ['native', 'paid_vehicles:group1:x:dozer:1']\n";
        game.cash() = std::stod(amount);
        return save_profile(&destination, data.data(), data.size());
    };
    const auto* api = CCGetCashApi(CC_CASH_API_V1);
    assert(api && api->size == sizeof(CCCashApi) && !CCGetCashApi(2));
    double* balance = nullptr;
    for (const auto& map : {unconfigured, old_group, invalid}) {
        game.open(map);
        assert(game.cash() == 4500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_UNMANAGED && !balance);
    }

    // Another profile installs each map from its own directory, without the author's registry.
    const auto author_sites = fixture / L"Dirt Town/author/sites";
    const auto west = make_map(author_sites, L"West Harbor");
    const auto wharf = make_map(author_sites, L"Wharf");
    const auto old_dock = make_map(author_sites, L"Old Dock");
    const std::string west_native = "\xef\xbb\xbf# Author's comment\r\nname = 'West Harbor'\r\n"
                                    "description = '''\r\n# cash-control: enabled = false\r\n'''\r\n";
    write_text(west, west_native);
    configure_cash(west, "version = 1\nenabled = true\ngroup = 'harbor-career'\nstarting_cash = 725\n");
    configure_cash(wharf, "version = 1\nenabled = true\ngroup = 'harbor-career'\nstarting_cash = 825\n");
    configure_cash(old_dock, "version = 1\nenabled = true\ngroup = 'harbor-career'\nstarting_cash = 925\n");
    const auto harbor_key = cash_control::group_key("harbor-career", {});
    const auto west_settings = cash_control::read_map_cash(west);
    cash_control::save_map_cash(west, west_settings, west_settings,
                                {harbor_key, cash_control::read_group_cash(west, harbor_key), 1750});
    const auto integrated = read_text(west);
    assert(integrated.find("\xef\xbb\xbf# cash-control:") == 0);
    assert(integrated.find("# cash-control: enabled = true\r\n") != std::string::npos);
    assert(integrated.compare(integrated.size() - west_native.size() + 3, std::string::npos, west_native.substr(3)) == 0);
    const auto archived_dock = install_map(old_dock, fixture / L"downloads");
    const auto player_sites = player.parent_path() / L"sites";
    const auto player_west = subscribe_to_map(west, L"4200000001", true);
    assert(!fs::exists(player_sites / L"Wharf") && !fs::exists(player_sites / L"Old Dock"));
    assert(!fs::exists(player_sites / L"cash-control-groups.toml"));
    game.open(player_west);
    assert(game.cash() == (sharing ? 1750 : 725) && save("1234"));

    const auto wharf_settings = cash_control::read_map_cash(wharf);
    cash_control::save_map_cash(wharf, wharf_settings, wharf_settings, {harbor_key, 1750, 2600});
    const auto player_wharf = subscribe_to_map(wharf, L"4200000002");
    game.open(player_wharf);
    assert(game.cash() == (sharing ? 1234 : 825) && cash_control::read_group_cash(player_west, harbor_key) == 2600);
    const auto player_old_dock = subscribe_to_map(archived_dock, L"4200000003");
    game.open(player_old_dock);
    assert(game.cash() == (sharing ? 1234 : 925) && cash_control::read_group_cash(player_old_dock, harbor_key) == 2600);
    game.open(player_west);
    assert(game.cash() == 1234);

    const auto separately_installed_west = install_map(west, fixture / L"Dirt Town/other-player/sites");
    assert(cash_control::read_group_cash(separately_installed_west, harbor_key) == 2600);

    const auto workshop_solo = make_map(author_sites, L"Solo");
    const auto solo_settings = cash_control::read_map_cash(workshop_solo);
    cash_control::save_map_cash(workshop_solo, solo_settings, {true, {}, 720});
    const auto subscribed_solo = subscribe_to_map(workshop_solo, L"4200000004");
    const auto subscribed_same_name = subscribe_to_map(workshop_solo, L"4200000005");
    game.open(subscribed_solo);
    assert(game.cash() == 720 && save("123"));
    game.open(subscribed_same_name);
    assert(game.cash() == 720);

    cash_control::save_map_cash(workshop_solo, cash_control::read_map_cash(workshop_solo), {false, {}, 720});
    configure_cash(workshop_solo, "version = 1\nenabled = true\nstarting_cash = 999\n");
    const auto subscribed_disabled = subscribe_to_map(workshop_solo, L"4200000006");
    game.open(subscribed_disabled);
    assert(game.cash() == 4500.25 && !cash_control::read_map_cash(workshop_solo).enabled);

    game.open(valley);
    assert(game.cash() == 500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_ACTIVE && balance == &game.cash());
    {
        std::ifstream seeded(file, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(seeded)), {});
        assert(contents.find("paid_vehicles:group1:x:dozer:1") != std::string::npos);
    }
    *balance = 625.5;
    reject_write = true;
    assert(!save("625.50") && !cash_control::read_cash(file).balance("local/Valley") && account.persisted == 625.5);
    reject_write = false;
    assert(save("625.50"));
    assert(cash_control::read_cash(file).legacy == 4500.25);
    assert(staged.find("paid_vehicles:group1:x:dozer:1") != std::string::npos);
    game.open(quarry);
    assert(game.cash() == 0);
    assert(save("15"));
    configure_cash(valley, "version = 1\nenabled = true\nstarting_cash = 1800\n");
    game.open(valley);
    assert(game.cash() == 625.5);
    game.open(port);
    assert(game.cash() == (sharing ? 120.5 : 900));
    if constexpr (!sharing) assert(!cash_control::read_cash(file).balance(key));
    game.open(depot);
    assert(game.cash() == 120.5);
    assert(save("0"));
    const auto settings = cash_control::read_map_cash(port);
    cash_control::save_map_cash(port, settings, settings, {key, 120.5, 450});
    assert(cash_control::read_group_cash(depot, key) == 450 && cash_control::read_group_cash(port, key) == 450);
    game.open(depot);
    assert(game.cash() == 0 && save("320"));
    game.open(port);
    assert(game.cash() == (sharing ? 320 : 900));

    // A failed group write must leave the map's membership and shared amount as they were.
    const auto registry = port.parent_path().parent_path() / L"cash-control-groups.toml";
    const auto locked = CreateFileW(registry.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(locked != INVALID_HANDLE_VALUE);
    bool rejected_change = false;
    try {
        cash_control::save_map_cash(port, settings, {false, settings.group, settings.starting_cash}, {key, 450, 500});
    } catch (const std::system_error&) {
        rejected_change = true;
    }
    CloseHandle(locked);
    assert(rejected_change && cash_control::read_map_cash(port).enabled && cash_control::read_group_cash(port, key) == 450);

    const auto vehicle_map_a = make_map(L"Vehicle Depot");
    const auto vehicle_map_b = make_map(L"Vehicle Port");
    configure_cash(vehicle_map_a, "version = 1\nenabled = true\nstarting_cash = 725\n");
    configure_cash(vehicle_map_b, "version = 1\nenabled = true\nstarting_cash = 999\n");
    const std::string_view vehicle_id = "0123456789abcdef0123456789abcdef";
    for (auto map : {vehicle_map_a, vehicle_map_b}) {
        map.replace_extension(L".paid-vehicles.toml");
        write_text(map, "version = 1\nmap_only_ownership = true\nownership_group = '" + std::string(vehicle_id) + "'\n");
    }
    const auto linked = cash_control::group_key({}, vehicle_id);
    assert(cash_control::read_group_cash(vehicle_map_b, linked) == 725);
    const auto linked_map = cash_control::read_map_cash(vehicle_map_b);
    cash_control::save_map_cash(vehicle_map_b, linked_map, linked_map, {linked, 725, 1850});
    assert(cash_control::read_group_cash(vehicle_map_a, linked) == 1850);
    const auto published_vehicle_map = subscribe_to_map(vehicle_map_b, L"4200000007");
    game.open(published_vehicle_map);
    assert(game.cash() == (sharing ? 1850 : 999));

    // A native balance save on an opted-out map can omit the wallet table.
    configure_cash(valley, "version = 1\nenabled = false\n");
    game.open(valley);
    assert(game.cash() == 4500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_UNMANAGED && !balance);
    assert(save("4500.25") && staged == stock);
    configure_cash(valley, "version = 1\nenabled = true\n");
    game.open(valley);
    assert(game.cash() == 625.5);
    game.open(port);
    assert(game.cash() == (sharing ? 320 : 900));

    const GameImage image(argv[1]);
    image.prepare();
    original_write = image.base + 0x8AD9A0;
    original_bytes = image.base + 0x19CFED0;
    game.cash() = 287.25;
    assert(save("287.25"));
    game.open(depot);
    assert(game.cash() == (sharing ? 287.25 : 320));
    game.open(port);
    assert(game.cash() == 287.25);
    std::ifstream input(file, std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(input)), {});
    input.close();
    const NativeString contents{written.c_str(), written.size(), {}};
    using ReadBalance = double (*)(const NativeString*);
    assert(reinterpret_cast<ReadBalance>(image.base + 0xDE630)(&contents) == 4500.25);

    game.memory[native_build::online_offset] = game.memory[native_build::host_offset] = 1;
    game.open(port);
    assert(game.cash() == 287.25 && api->balance_slot(game.site(), &balance) == CC_CASH_ACTIVE);
    game.memory[native_build::host_offset] = 0;
    assert(api->balance_slot(game.site(), &balance) == CC_CASH_UNAVAILABLE && !save("20"));
    game.open(port);
    assert(game.cash() == 4500.25 && api->balance_slot(game.site(), &balance) == CC_CASH_UNMANAGED && !balance);
    original_write = reinterpret_cast<void*>(&test_write);
    original_bytes = reinterpret_cast<void*>(&test_bytes);
    test_new_save(subscribed_same_name, unconfigured, destination);
    std::puts("Save Manager launch UI, Workshop defaults, playthrough wallets, release settings, role changes and native profile I/O passed.");
}
