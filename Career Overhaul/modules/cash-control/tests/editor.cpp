#include <cassert>
#include <fstream>
#include <vector>

#include "../editor.cpp"

namespace cash_control {
namespace {
constexpr char panel_title[] = "Cash Control###cash_control_editor";
constexpr char save_label[] = "Save cash settings";
bool open_requested;
int toolbar_buttons;
int pricing_buttons;
SameLine toolbar_spacing = &insert_button;
SameLine pricing_previous = &ImGui::SameLine;

struct Site {
    alignas(uintptr_t) std::array<uint8_t, pricing_site::filename_offset + 32> data{};
    std::string filename;

    uintptr_t address() const { return reinterpret_cast<uintptr_t>(data.data()); }
    void select(const fs::path& map) {
        filename = map.u8string();
        struct NativeString { const char* data; size_t length; };
        const NativeString native{filename.c_str(), filename.size()};
        std::memcpy(data.data() + pricing_site::filename_offset, &native, sizeof native);
    }
};

void write_text(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    file.close();
    assert(file);
}

int capture_imgui(MLImGui* data) {
    data->context = ImGui::GetCurrentContext();
    ImGui::GetAllocatorFunctions(&data->alloc, &data->free, &data->user);
    return 1;
}

bool draw_button(const char* label, int, bool, float, uintptr_t, int) {
    assert(std::string_view(label) == "Cash Control");
    ++toolbar_buttons;
    ImGui::Button(label);
    return std::exchange(open_requested, false);
}

// Paid Vehicles chains through the same hook before and after its Pricing button.
void insert_pricing(float offset, float spacing) {
    pricing_previous(offset, spacing);
    ImGui::Button("Pricing");
    ++pricing_buttons;
    pricing_previous(offset, spacing);
}

bool stock_toolbar(uintptr_t, uintptr_t, uintptr_t, float) {
    ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({600, 45}, ImGuiCond_Always);
    ImGui::Begin("Stock toolbar", nullptr, ImGuiWindowFlags_NoTitleBar);
    ImGui::Button("Mission");
    toolbar_spacing(0.f, 6.f);
    ImGui::Button("Stock action");
    ImGui::End();
    return false;
}

bool stock_input(uint32_t*, uintptr_t, uintptr_t, uintptr_t) { return true; }

void frame(const Site& site, bool open = false, std::string* rendered = nullptr) {
    open_requested = open;
    ImGui::NewFrame();
    if (rendered) ImGui::LogToBuffer();
    assert(!draw_toolbar(site.address(), 0, 1, 0.f));
    if (rendered) {
        *rendered = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    }
    ImGui::Render();
}

void click(const Site& site, ImVec2 point) {
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(point.x, point.y);
    frame(site);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame(site);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame(site);
}

void click_panel_control(const Site& site, const char* label) {
    auto& io = ImGui::GetIO();
    auto* window = ImGui::FindWindowByName(panel_title);
    assert(window);
    const auto button = window->GetID(label);
    const auto& style = ImGui::GetStyle();
    const float save_width = ImGui::CalcTextSize(save_label).x + 2 * style.FramePadding.x;
    const float x = window->DC.CursorStartPos.x + 5.f + (std::strcmp(label, "Cancel") == 0 ? save_width + style.ItemSpacing.x : 0.f);
    for (float y = window->DC.CursorStartPos.y; y < window->InnerRect.Max.y; y += 4.f) {
        io.AddMousePosEvent(x, y);
        frame(site);
        if (ImGui::GetHoveredID() == button) {
            click(site, {x, y});
            return;
        }
    }
    assert(false && "Could not find the panel control");
}

void test_editor() {
    assert(!GetModuleHandleW(L"paid_vehicles.dll"));
    wchar_t path[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr, path, MAX_PATH));
    const auto fixture = fs::path(path).parent_path() / (L"cash-editor-" + std::to_wstring(GetCurrentProcessId()));
    assert(SetEnvironmentVariableW(L"APPDATA", fixture.c_str()));
    const auto sites = fixture / L"Dirt Town/123/sites";
    const auto first = sites / L"Quarry/Quarry.toml";
    const auto second = sites / L"Port/Port.toml";
    write_text(second, "name = 'Port'\n");

    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1080, 750};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    std::vector<uint8_t> image(imgui_context_rva + sizeof context);
    std::memcpy(image.data() + imgui_context_rva, &context, sizeof context);
    MLApi api{};
    api.game = image.data();
    api.ImGui = &capture_imgui;
    loader = &api;
    installed = true;
    stock_button = &draw_button;
    push_style = [] {};
    pop_style = [] {};
    original_toolbar = reinterpret_cast<void*>(&stock_toolbar);
    original_same_line = reinterpret_cast<void*>(static_cast<SameLine>(&ImGui::SameLine));
    original_input = reinterpret_cast<void*>(&stock_input);

    Site site;
    site.select(first);
    frame(site, true);
    assert(toolbar_buttons == 0 && !editor.open);
    write_text(first, "name = 'Quarry'\n");
    frame(site, true);
    frame(site);
    assert(toolbar_buttons == 2 && editor.open && !editor.enabled && editor.group.front() == '\0');
    assert(editor.starting_cash == 0 && !read_map_cash(first).enabled);

    toolbar_spacing = &insert_pricing;
    pricing_previous = &insert_button;
    frame(site);
    assert(toolbar_buttons == 3 && pricing_buttons == 1);

    toolbar_spacing = &insert_button;
    pricing_previous = &ImGui::SameLine;
    original_same_line = reinterpret_cast<void*>(&insert_pricing);
    frame(site);
    assert(toolbar_buttons == 4 && pricing_buttons == 2);
    original_same_line = reinterpret_cast<void*>(static_cast<SameLine>(&ImGui::SameLine));

    auto* window = ImGui::FindWindowByName(panel_title);
    assert(window && window->Active);
    const auto origin = window->DC.CursorStartPos;
    uint32_t mouse = 0x401;
    assert(filter_input(&mouse, 0, 0, 0) && mouse == 0);

    click(site, {origin.x + 5.f, origin.y + 5.f});
    assert(editor.enabled);
    if constexpr (!framework::release_features::linked_maps) {
        std::string rendered;
        frame(site, false, &rendered);
        assert(rendered.find("Cash group") == std::string::npos);
        assert(rendered.find("when this map's wallet is first created") != std::string::npos);
        click_panel_control(site, "##starting_cash");
        io.AddInputCharactersUTF8("1250.50");
        frame(site);
        assert(editor.starting_cash == 1250.5);
        click_panel_control(site, save_label);
        assert(!editor.open && read_map_cash(first).enabled && read_map_cash(first).starting_cash == 1250.5);
        assert(!read_map_cash(second).enabled);

        write_text(second, "# cash-control: version = 1\n# cash-control: enabled = true\n"
                           "# cash-control: group = 'pilot'\n# cash-control: starting_cash = 875\n"
                           "# cash-control: [group_settings]\n# cash-control: key = 'group/pilot'\n"
                           "# cash-control: revision = 1\n# cash-control: starting_cash = 3500\nname = 'Depot'\n");
        site.select(second);
        frame(site, true);
        frame(site);
        assert(editor.enabled && editor.starting_cash == 875);
        click_panel_control(site, "##starting_cash");
        io.AddInputCharactersUTF8("975");
        frame(site);
        click_panel_control(site, save_label);
        assert(!editor.open && read_map_cash(second).starting_cash == 975);
        assert(read_map_cash(second).group == "pilot" && read_group_cash(second, "group/pilot") == 3500);
        assert(read_map_cash(first).starting_cash == 1250.5);
        frame(site, true);
        frame(site);
        click(site, {origin.x + 5.f, origin.y + 5.f});
        click_panel_control(site, "Cancel");
        assert(!editor.open && read_map_cash(second).enabled);
        ImGui::DestroyContext();
        std::puts("Cash Control editor opt-in, map starting cash, legacy metadata preservation, and cancel passed.");
        return;
    }
    const float group_y = origin.y + ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing();
    click(site, {origin.x + 10.f, group_y + 5.f});
    io.AddInputCharactersUTF8("Harbor_Career-1");
    frame(site);
    assert(std::string_view(editor.group.data()) == "Harbor_Career-1" && io.WantTextInput);
    uint32_t key = 0x300;
    assert(filter_input(&key, 0, 0, 0) && key == 0);
    click_panel_control(site, "##starting_cash");
    io.AddInputCharactersUTF8("1250.50");
    frame(site);
    assert(editor.starting_cash == 1250.5);
    std::string rendered;
    frame(site, false, &rendered);
    assert(rendered.find("changes it for all maps in this group") != std::string::npos);
    click_panel_control(site, save_label);
    const auto enabled = read_map_cash(first);
    const auto shared = group_key(enabled.group, {});
    assert(!editor.open && enabled.enabled && enabled.group == "Harbor_Career-1" && read_group_cash(first, shared) == 1250.5);
    mouse = 0x401;
    assert(filter_input(&mouse, 0, 0, 0) && mouse == 0x401);

    frame(site, true);
    frame(site);
    assert(editor.enabled && std::string_view(editor.group.data()) == enabled.group && editor.starting_cash == 1250.5);
    click(site, {origin.x + 5.f, origin.y + 5.f});
    click_panel_control(site, save_label);
    const auto disabled = read_map_cash(first);
    assert(!disabled.enabled && disabled.group == enabled.group && disabled.starting_cash == enabled.starting_cash);
    frame(site, true);
    frame(site);
    click(site, {origin.x + 5.f, origin.y + 5.f});
    click_panel_control(site, "Cancel");
    assert(!editor.open && !read_map_cash(first).enabled);

    site.select(second);
    frame(site, true);
    frame(site);
    assert(editor.readable && !editor.enabled && editor.group.front() == '\0' && editor.starting_cash == 0);
    click(site, {origin.x + 5.f, origin.y + 5.f});
    click_panel_control(site, "##cash_group");
    io.AddInputCharactersUTF8("Harbor_Career-1");
    frame(site);
    assert(editor.starting_cash == 1250.5);
    click_panel_control(site, "##starting_cash");
    io.AddInputCharactersUTF8("2750");
    frame(site);
    click_panel_control(site, save_label);
    assert(!editor.open && read_group_cash(second, shared) == 2750);

    site.select(first);
    frame(site, true);
    frame(site);
    assert(editor.starting_cash == 2750);
    const auto second_map = read_map_cash(second);
    save_map_cash(second, second_map, second_map, {shared, 2750, 4200});
    click_panel_control(site, save_label);
    assert(editor.open && !editor.error.empty() && read_group_cash(first, shared) == 4200);
    site.select(second);
    frame(site);
    assert(!editor.open);
    frame(site, true);
    assert(editor.readable && editor.enabled && editor.starting_cash == 4200);

    ImGui::DestroyContext();
    std::puts("Standalone editor, shared starting cash and notice, save, cancel, and concurrent group edit protection passed.");
}
} // namespace
} // namespace cash_control

int main() { cash_control::test_editor(); }
