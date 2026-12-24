#include "../mod.cpp"

#include <cassert>
#include <fstream>
#include <iostream>

namespace {

struct FixtureEdit {
    uint64_t unused{};
    const char* tool = "machine";
    uint8_t prefix[0x50 - 0x10]{};
    float x = 74.9f, z = 79.7f;
    uint8_t pose[0x1F8 - 0x58]{};
    const char* model = "dozer";
    float yaw = -176.22f;
};

static_assert(offsetof(FixtureEdit, tool) == edit_tool_name_offset);
static_assert(offsetof(FixtureEdit, model) == edit_item_name_offset);

const framework::StationRow rows[]{
    {"dozer", "Dozer", 0, framework::station_vehicle_kind},
    {"hauler_l60d", "L60D", 0, framework::station_vehicle_kind},
    {"mod_bucket", "Bucket", 0, 0x101},
};

void set_field(void* field, const char* value) {
    *static_cast<const char**>(field) = value;
}

bool stock_comparison(const NativeString* item, const char* stock) {
    return std::string_view(item->data, item->size) == stock;
}

void submit_fixture(uintptr_t site, uint8_t* buffer) {
    const auto& edit = *reinterpret_cast<const FixtureEdit*>(buffer);
    assert(site == 1 && edit.x == 74.9f && edit.z == 79.7f && edit.yaw == -176.22f);
    if (click_model) {
        assert(std::strcmp(edit.tool, "attachment") == 0);
        assert(std::strcmp(edit.model, "hauler_l60d") == 0);
        const NativeString item{edit.model, std::strlen(edit.model)};
        assert(validate_item(&item, "bucket") && replay_item(&item, "bucket"));
    } else {
        assert(std::strcmp(edit.tool, "machine") == 0);
        assert(std::strcmp(edit.model, "dozer") == 0);
    }
}

void native_ground_click(uintptr_t site, uintptr_t, uintptr_t editor, uintptr_t, const void*, float) {
    assert(field(editor, vehicle_choice_offset) == 0);
    FixtureEdit edit;
    submit_machine(site, reinterpret_cast<uint8_t*>(&edit));
}

struct FixturePreview {
    uint8_t prefix[placed_item_id_offset]{};
    NativeString id{"hauler_l60d", 11};
};

struct FixtureMod {
    NativeString id{"fixture_mod", 11};
    uint8_t prefix[installed_mod_root_offset - sizeof(NativeString)]{};
    NativeString root{};
    uint8_t suffix[installed_mod_stride - installed_mod_root_offset - sizeof(NativeString)]{};
};

struct FixtureMesh {
    uint8_t prefix[vehicle_paint_colors_offset]{};
    float body_and_trim[6]{0.875f, 0.525f, 0.02f, 0.27f, 0.29f, 0.3f};
    uint8_t before_palette[vehicle_paint_list_offset - vehicle_paint_colors_offset - sizeof(body_and_trim)]{};
    PaintList palette{};
    uint8_t before_file[model_file_offset - vehicle_paint_list_offset - sizeof(PaintList)]{};
    NativeString file{"preview-fixture.mesh", 20};
};

struct FixturePreviewModel {
    uint8_t prefix[preview_paint_offset]{};
    PreviewPaint paint{{1.f, 0.f, 0.f, 0.2f, 0.2f, 0.2f}, {0.3f, 0.4f, 0.5f}, 0, {}};
};

struct FixtureItem {
    uint8_t prefix[item_mod_id_offset]{};
    NativeString owner{"fixture_mod", 11};
    uint8_t data[item_definition_offset - item_mod_id_offset - sizeof(NativeString)]{};
    const uint8_t* definition{};
};

static_assert(offsetof(FixturePreview, id) == placed_item_id_offset);
static_assert(offsetof(FixtureMod, root) == installed_mod_root_offset);
static_assert(sizeof(FixtureMod) == installed_mod_stride);
static_assert(offsetof(FixtureMesh, file) == model_file_offset);
static_assert(offsetof(FixtureMesh, body_and_trim) == vehicle_paint_colors_offset);
static_assert(offsetof(FixtureMesh, palette) == vehicle_paint_list_offset);
static_assert(offsetof(FixturePreviewModel, paint) == preview_paint_offset);
static_assert(offsetof(FixtureItem, owner) == item_mod_id_offset);
static_assert(offsetof(FixtureItem, definition) == item_definition_offset);

FixtureItem registry_item;
InstalledMods registry;
std::string rendered_path;
int preview_mesh_index;
PreviewPaint rendered_paint;

int native_mesh_loader(uintptr_t site, const NativeString* mesh) {
    assert(site == 1);
    rendered_path = mesh->view(32767);
    return rendered_path.empty() ? -1 : 7;
}

void native_preview(uintptr_t site, const uint8_t*, const NativeString* stock_mesh) {
    preview_mesh_index = load_preview_mesh(site, stock_mesh);
    FixturePreviewModel source, destination;
    auto* source_bytes = reinterpret_cast<uint8_t*>(&source);
    copy_preview_model(reinterpret_cast<uint8_t*>(&destination), source_bytes);
    assert(source.paint.body_and_trim[1] == 0.f && !source.paint.named_colors.begin);
    rendered_paint = destination.paint;
}

void native_model_copy(uint8_t* destination, const uint8_t* source) {
    std::memcpy(destination, source, sizeof(FixturePreviewModel));
}

void test_workshop_preview() {
    namespace fs = std::filesystem;
    const auto folder = fs::absolute("build").lexically_normal();
    const auto mesh_file = folder / "preview-fixture.mesh";
    std::ofstream(mesh_file) << "Preview test fixture";
    const auto root = folder.generic_u8string();
    FixtureMod mod;
    mod.root = {root.c_str(), root.size()};
    registry = {reinterpret_cast<uintptr_t>(&mod), 1};
    FixtureMesh mesh;
    const std::array<uint8_t, 0x30> named_paint{};
    mesh.palette = {named_paint.data(), 1, 1};
    registry_item.definition = reinterpret_cast<const uint8_t*>(&mesh);
    read_loaded_mods = []() -> const InstalledMods* { return &registry; };
    find_item = [](const InstalledMods* mods, const NativeString* id) -> const uint8_t* {
        assert(mods == &registry && id->view(20) == "hauler_l60d");
        return reinterpret_cast<const uint8_t*>(&registry_item);
    };
    original_create_preview = reinterpret_cast<void*>(&native_preview);
    original_load_mesh = reinterpret_cast<void*>(&native_mesh_loader);
    original_copy_preview_model = reinterpret_cast<void*>(&native_model_copy);
    const FixturePreview placement;
    const auto* definition = reinterpret_cast<const uint8_t*>(&placement);
    const NativeString no_stock_mesh{"", 0};
    const NativeString stock_mesh{"stock.mesh", 10};

    create_item_preview(1, definition, &no_stock_mesh);
    assert(preview_mesh_index == 7 && rendered_path == mesh_file.generic_u8string());
    assert(std::equal(std::begin(mesh.body_and_trim), std::end(mesh.body_and_trim), rendered_paint.body_and_trim));
    assert(rendered_paint.named_colors.begin == mesh.palette.begin &&
           rendered_paint.named_colors.count == mesh.palette.count);
    assert(rendered_paint.accent[1] == 0.4f);
    assert(!preview_build && load_preview_mesh(1, &no_stock_mesh) == -1);

    create_item_preview(1, definition, &stock_mesh);
    assert(preview_mesh_index == 7 && rendered_path == "stock.mesh");
    assert(rendered_paint.body_and_trim[1] == 0.f && !rendered_paint.named_colors.begin);

    fs::remove(mesh_file);
    create_item_preview(1, definition, &no_stock_mesh);
    assert(preview_mesh_index == -1 && rendered_path.empty());
    assert(rendered_paint.body_and_trim[1] == 0.f && !rendered_paint.named_colors.begin);
}

void test_preview_orientation() {
    uint8_t vehicle[model_axes_offset + 3 * 4 * sizeof(float)]{};
    const float dozer_axes[3][4]{{0.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}};
    std::memcpy(vehicle + model_axes_offset, dozer_axes, sizeof dozer_axes);
    assert((model_axis_order(vehicle) == Axes{3, 1, 2}));

    original_preview_bounds = reinterpret_cast<void*>(+[](uintptr_t, uint8_t*) {});
    draw_static_preview = [](const PreviewCapture*, const void*, const int*, const DrawTransform* transform,
                             void* output) { *static_cast<DrawTransform*>(output) = *transform; };
    manage_static_preview = [](PreviewCapture* dest, const PreviewCapture* source, int operation) {
        assert(operation == 2);
        dest->model = source->model;
        return false;
    };
    struct Record {
        uint8_t prefix[preview_draw_offset]{};
        PreviewDraw draw{{nullptr, {}}, manage_static_preview, draw_static_preview};
    };
    static_assert(offsetof(Record, draw) == preview_draw_offset);
    Record record;
    PreviewBuild build{nullptr, vehicle};
    preview_build = &build;
    build_preview_bounds(1, reinterpret_cast<uint8_t*>(&record));
    preview_build = nullptr;
    assert(record.draw.draw == &draw_oriented_preview);

    // Clone the native capture and draw with a 90-degree placement heading.
    PreviewCapture cloned{};
    record.draw.manage(&cloned, &record.draw.capture, 2);
    const DrawTransform placement{{{0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}}, {},
                                  {61.5, 2.0, 69.5}};
    DrawTransform drawn{};
    record.draw.draw(&cloned, nullptr, nullptr, &placement, &drawn);
    assert(std::memcmp(drawn.axes[0], placement.axes[2], sizeof drawn.axes[0]) == 0);
    assert(std::memcmp(drawn.axes[1], placement.axes[0], sizeof drawn.axes[1]) == 0);
    assert(std::memcmp(drawn.axes[2], placement.axes[1], sizeof drawn.axes[2]) == 0);
    assert(std::equal(std::begin(drawn.position), std::end(drawn.position), placement.position));

    Record stock;
    build_preview_bounds(1, reinterpret_cast<uint8_t*>(&stock));
    assert(stock.draw.draw == draw_static_preview);
}

} // namespace

int main() {
    enabled = true;
    stock_count = 1;
    read_catalog = [](framework::StationCatalog* catalog) -> void* {
        *catalog = {rows, std::size(rows)};
        return catalog;
    };
    set_edit_tool = assign_string = &set_field;
    original_submit = reinterpret_cast<void*>(&submit_fixture);
    original_click = reinterpret_cast<void*>(&native_ground_click);
    original_validate_item = original_replay_item = reinterpret_cast<void*>(&stock_comparison);

    alignas(int) uint8_t editor[vehicle_choice_offset + sizeof(int)]{};
    const auto address = reinterpret_cast<uintptr_t>(editor);
    field(address, editor_tool_offset) = spawn_tool;
    field(address, attachment_choice_offset) = -1;
    field(address, vehicle_choice_offset) = -1;
    state.site = 1;
    state.editor = address;
    state.armed_id = "hauler_l60d";
    apply_ground_click(1, 0, address, 0, nullptr, 1.f);
    assert(state.armed_id.empty() && !click_model && field(address, vehicle_choice_offset) == -1);

    field(address, vehicle_choice_offset) = 0;
    apply_ground_click(1, 0, address, 0, nullptr, 1.f);
    assert(field(address, vehicle_choice_offset) == 0);

    const NativeString bucket{"bucket", 6};
    const NativeString mod_bucket{"mod_bucket", 10};
    const NativeString missing{"missing", 7};
    assert(replay_item(&bucket, "bucket"));
    assert(!validate_item(&mod_bucket, "bucket"));
    assert(!replay_item(&missing, "bucket"));
    test_workshop_preview();
    test_preview_orientation();
    std::cout << "Placement and preview checks pass.\n";
}
