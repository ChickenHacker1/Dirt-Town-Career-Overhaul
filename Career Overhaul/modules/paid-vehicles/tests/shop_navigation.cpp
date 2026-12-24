#include <cassert>
#include <cstdlib>
#include <map>
#include "../shop.cpp"

static Catalog quotes{{{"tool_pack", "workshop_bucket", "Mod bucket", "test", "bucket", 6500}},
                      {}, {{"trailer", 17500}}};
static double checkout_scale;
const Catalog& refresh_price_catalog(uintptr_t) {
    if (checkout_scale > 0) {
        quotes.tuning.values[static_cast<size_t>(PriceControl::scale)] = std::exchange(checkout_scale, 0.0);
        ++quotes.revision;
    }
    return quotes;
}
const Catalog& current_price_catalog(uintptr_t) { return quotes; }

static bool purchasing_enabled;
static bool awaiting_checkpoint;
bool fleet_needs_checkpoint(uintptr_t) { return awaiting_checkpoint; }
static bool online_station, owner_only, site_owned;
static int requested_sales;
static int automatic_returns;
bool submit_sale_return(uintptr_t, const EquipmentOffer& offer, const SaleQuote& quote) {
    assert(online_station && offer.id == "dozer" && quote.vehicle_slot == 3 && quote.network_return);
    ++automatic_returns;
    return true;
}
bool request_vehicle_sale(uintptr_t, const EquipmentOffer&, const SaleQuote& quote, uint32_t selected_slot) {
    assert(selected_slot == 3);
    assert(quote.network_return && quote.vehicle_slot == 3);
    ++requested_sales;
    return true;
}
bool multiplayer_station(uintptr_t) { return online_station; }
bool can_return_machine(uintptr_t, uint32_t, uint32_t slot) { return slot == 3; }
static std::map<std::string, int, std::less<>> purchases;
static unsigned extra_dozers;
static int purchase_calls;
static int sale_calls;
static bool deployed;
static bool block_despawn;
static int expected_dozer_price = 100000;
static double balance = 120000;
int vehicle_resale_percentage(uintptr_t) { return default_resale_percentage; }
bool ownership_active(uintptr_t site) { return purchasing_enabled && site != 0; }
bool owns_vehicle(uintptr_t, std::string_view id) { return purchases.count(id) != 0; }
unsigned owned_units(uintptr_t site, std::string_view id) { return owns_vehicle(site, id) ? 1 + (id == "dozer" ? extra_dozers : 0) : 0; }
std::optional<unsigned> deployed_units(uintptr_t, std::string_view) { return deployed ? 1 : 0; }
std::optional<double> vehicle_balance(uintptr_t) { return balance; }
PurchaseResult buy_vehicle(uintptr_t site, std::string_view id, int price) {
    assert(site == 1);
    if (id == "dozer") assert(price == expected_dozer_price);
    else if (id == "bucket") assert(price == 3000);
    else if (id == "trailer") assert(price == 15000);
    else assert(false);
    if (id == "dozer" && purchases.count("dozer")) ++extra_dozers;
    else assert(purchases.emplace(std::string(id), price).second);
    ++purchase_calls;
    return PurchaseResult::bought;
}
SaleQuote equipment_sale_quote(uintptr_t site, std::string_view id, int price, uint32_t slot,
                               const std::vector<EquipmentOffer>&) {
    assert((site == 1 || online_station) && owns_vehicle(site, id));
    SaleQuote quote;
    quote.status = block_despawn ? EquipmentSaleResult::despawn_blocked : EquipmentSaleResult::ready;
    quote.cents = vehicle_sale_cents(price, vehicle_resale_percentage(site));
    if (online_station && deployed && id == "dozer" && (slot != UINT32_MAX || !extra_dozers)) {
        quote.network_return = true;
        quote.vehicle_slot = slot == UINT32_MAX ? 3 : slot;
        return quote;
    }
    if (id == "dozer" && purchases.count("bucket") && deployed && (slot != UINT32_MAX || !extra_dozers)) {
        quote.tools.push_back({"bucket", 7, 1, ToolRemoval::separate, 3000});
        quote.cents += vehicle_sale_cents(3000, vehicle_resale_percentage(site));
    }
    return quote;
}
EquipmentSaleResult sell_equipment(uintptr_t site, std::string_view id, int price, uint32_t slot,
                                   const std::vector<EquipmentOffer>& catalog, const SaleQuote* expected) {
    const auto sale = equipment_sale_quote(site, id, price, slot, catalog);
    assert(!sale.network_return);
    assert(expected && sale == *expected && sale.status == EquipmentSaleResult::ready);
    for (const auto& tool : sale.tools) purchases.erase(tool.id);
    if (id == "dozer") assert(price == expected_dozer_price);
    else assert(price == purchases.find(id)->second);
    if (id == "dozer" && extra_dozers) {
        assert(slot == UINT32_MAX);
        --extra_dozers;
    } else {
        purchases.erase(std::string(id));
        deployed = false;
    }
    balance += sale.cents / 100.;
    ++sale_calls;
    return EquipmentSaleResult::sold;
}
std::string_view deployed_equipment_model(uintptr_t, size_t) { return {}; }

namespace {
constexpr ImU32 teal = IM_COL32(17, 155, 136, 255);
constexpr ImU32 boxed_ink = IM_COL32(42, 35, 24, 255);
constexpr ImU32 boxed_gold = IM_COL32(205, 182, 128, 255);
constexpr ImU32 boxed_orange = IM_COL32(232, 100, 30, 255);
constexpr ImU32 boxed_red = IM_COL32(179, 58, 43, 255);
constexpr ImU32 boxed_disabled_face = IM_COL32(220, 216, 202, 255);
constexpr char quote_window[] = "##paid_vehicles_quote";

StationRow rows[]{
    {"dozer", "Crawler dozer", 0, 0x100},
    {"feeder", "Track feeder", 0, 0x100},
    {"new_stock_model", nullptr, 0, 0x100},
    {"bucket", "Bucket", 0, 0x101},
    {"tiltrotator", "Tiltrotator", 0, 0x001},
    {"trailer", "Tipping trailer", 0, 0x102},
    {"forward_station", "Forward Station", 0, 0x002},
    {"pipe", "Creek pipe", 0, 0x103},
    {"workshop_model", "Workshop model", 0, 0x100},
    {"workshop_bucket", "Mod bucket", 0, 0x101},
    {"workshop_trailer", "Mod trailer", 0, 0x102},
    {"bandvagn", "Tracked carrier", 0, 0x100},
    {"unreleased_attachment", "Unreleased attachment", 0, 0x101},
    {"unreleased_trailer", "Unreleased trailer", 0, 0x102},
};
unsigned char boards[2][0x8a]{};
std::vector<std::string> visible_thumbnails;

void* read_catalog(StationCatalog* catalog) {
    *catalog = {rows, std::size(rows)};
    return catalog;
}

void* test_alloc(size_t bytes, void*) { return std::malloc(bytes); }
void test_free(void* memory, void*) { std::free(memory); }

int test_imgui(MLImGui* gui) {
    gui->context = ImGui::GetCurrentContext();
    gui->alloc = &test_alloc;
    gui->free = &test_free;
    gui->font_bold = gui->font_regular = ImGui::GetFont();
    return 1;
}

void draw_thumbnail(uintptr_t, ImDrawList*, const char* id, uint64_t packed_min, uint64_t packed_max,
                    float rounding, int corners) {
    const auto min = unpack(packed_min);
    const auto max = unpack(packed_max);
    assert(min.x < max.x && min.y < max.y);
    assert(rounding > 0.f && corners == ImDrawFlags_RoundCornersTop);
    visible_thumbnails.emplace_back(id);
}

uint8_t stock_card_category(const char*, size_t) { return 1; }
int stock_offer_match(const char*, const char*, size_t) { return 0; }
bool stock_tab_pressed(const char*, uint64_t, uint8_t*, int) { return true; }
void stock_tab_text(void*, int, uint64_t, const char*, float, ImU32) {}
const char* stock_translate(const char* text) { return text; }
float despawn_width;
bool stock_despawn_button(const char*, const char* caption, int, int, uint64_t, uint64_t size,
                          int enabled, uintptr_t, int, uint16_t, const char*) {
    owner_only = std::string_view(caption) == "OWNER ONLY";
    site_owned = std::string_view(caption) == "SITE OWNED";
    if (owner_only || site_owned) assert(!enabled);
    despawn_width = unpack(size).x;
    return false;
}
void stock_selection_copy(NativeSelection* selection, const char* key) {
    selection->data = key;
    selection->size = std::strlen(key);
}

std::vector<ImDrawVert> draw_vertices(const char* window = "##paid_vehicles_tabs") {
    const auto* strip = ImGui::FindWindowByName(window);
    assert(strip && strip->DrawList->VtxBuffer.Size > 0);
    const auto& vertices = strip->DrawList->VtxBuffer;
    return {vertices.begin(), vertices.end()};
}

bool same_vertices(const std::vector<ImDrawVert>& expected, const std::vector<ImDrawVert>& actual) {
    return std::equal(expected.begin(), expected.end(), actual.begin(), actual.end(),
        [](const ImDrawVert& a, const ImDrawVert& b) {
            return a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.uv.x == b.uv.x &&
                   a.uv.y == b.uv.y && a.col == b.col;
        });
}

bool same_drawing(const std::vector<ImDrawVert>& expected, const char* window = "##paid_vehicles_tabs") {
    return same_vertices(expected, draw_vertices(window));
}

size_t color_count(const std::vector<ImDrawVert>& vertices, ImU32 color) {
    return std::count_if(vertices.begin(), vertices.end(), [&](const ImDrawVert& v) { return v.col == color; });
}

void verify_tab_palette(const char* window, ImFont& font, station_ui::TabPalette palette, ImU32 expected_underline) {
    const station_ui::Tabs tabs{font, 1.f};
    const char* labels[]{"VEHICLES", "TRAILERS"};
    const ImVec2 captions[]{{45, 30}, {tabs.after({45, 30}, labels[0]), 30}};
    const Rect areas[]{tabs.bounds(captions[0], labels[0]), tabs.bounds(captions[1], labels[1])};
    int chosen = -1;
    const auto draw = [&](ImVec2 mouse, bool down) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        {
            const station_ui::Overlay strip(window, {areas[0].min, areas[1].max});
            assert(strip);
            station_ui::Tabs::State states[2];
            for (int i = 0; i < 2; ++i) {
                states[i] = tabs.interact(labels[i], areas[i]);
                if (states[i].activated) chosen = i;
            }
            for (int i = 0; i < 2; ++i)
                tabs.paint(labels[i], captions[i], areas[i], states[i], chosen == i, palette);
        }
        ImGui::Render();
    };

    draw({20, 15}, false);
    assert(color_count(draw_vertices(window), palette.muted) > 0);
    draw(captions[0], false);
    const auto hovered = draw_vertices(window);
    assert(color_count(hovered, palette.ink) > 0 && color_count(hovered, expected_underline) == 0);
    draw(captions[0], true);
    assert(chosen == -1 && same_drawing(hovered, window));
    draw(captions[0], true);
    assert(chosen == -1 && same_drawing(hovered, window));
    draw(captions[0], false);
    assert(chosen == 0 && color_count(draw_vertices(window), expected_underline) == 4);
    const auto selected = draw_vertices(window);
    draw(captions[0], true);
    assert(chosen == 0 && same_drawing(selected, window));
    draw(captions[0], false);
    draw(captions[1], false);
    const auto other_hovered = draw_vertices(window);
    draw(captions[1], true);
    assert(chosen == 0 && same_drawing(other_hovered, window));
    draw(captions[1], false);
    const auto other_selected = draw_vertices(window);
    assert(chosen == 1 && color_count(other_selected, expected_underline) == 4);
    for (const auto& v : other_selected)
        if (v.col == expected_underline) assert(v.pos.x >= captions[1].x);
}

void verify_boxed_tab(ImFont& font) {
    constexpr char window[] = "##boxed_station_tab";
    const station_ui::BoxedTab tab{font, 1.f};
    const Rect area{{65, 25}, {165, 57}};
    const ImVec2 over{115, 41};
    const ImVec2 outside{185, 41};
    constexpr auto ink = IM_COL32(42, 35, 24, 255);
    constexpr auto gold = IM_COL32(205, 182, 128, 255);
    constexpr auto orange = IM_COL32(232, 100, 30, 255);
    constexpr auto red = IM_COL32(179, 58, 43, 255);
    const auto draw = [&](ImVec2 mouse, bool down, bool selected) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        bool activated;
        {
            const station_ui::Overlay container(window, {{60, 20}, {170, 62}});
            assert(container);
            activated = tab.draw("##dispatch_book", "DISPATCH BOOK", area, selected);
        }
        ImGui::Render();
        return activated;
    };
    const auto has_shadow = [&](const std::vector<ImDrawVert>& vertices) {
        return std::any_of(vertices.begin(), vertices.end(), [&](const ImDrawVert& v) {
            return v.col == ink && (v.pos.x > area.max.x + 1.f || v.pos.y > area.max.y + 1.f);
        });
    };

    assert(!draw(outside, false, false));
    const auto idle = draw_vertices(window);
    assert(color_count(idle, gold) == 4 && color_count(idle, ink) > 4 && has_shadow(idle));
    assert(color_count(idle, red) == 0 && color_count(idle, orange) == 0);
    assert(!draw(over, false, false));
    const auto hovered = draw_vertices(window);
    assert(color_count(hovered, gold) == 4 && color_count(hovered, red) > 0 && has_shadow(hovered));
    assert(!draw(over, true, false) && same_drawing(hovered, window));
    assert(!draw(over, true, false) && same_drawing(hovered, window));
    assert(draw(over, false, false));

    assert(!draw(outside, false, true));
    const auto selected = draw_vertices(window);
    assert(color_count(selected, orange) == 4 && color_count(selected, ink) > 4 && !has_shadow(selected));
    assert(color_count(selected, red) == 0 && color_count(selected, gold) == 0);
    assert(!draw(over, false, true));
    const auto selected_hovered = draw_vertices(window);
    assert(color_count(selected_hovered, orange) == 4 && color_count(selected_hovered, red) > 0);
    assert(color_count(selected_hovered, ink) > 0 && !has_shadow(selected_hovered));
    assert(!draw(over, true, true) && same_drawing(selected_hovered, window));
    assert(!draw(over, true, true) && same_drawing(selected_hovered, window));
    assert(draw(over, false, true));
    assert(!draw(over, true, true));
    assert(!draw(outside, true, true) && same_drawing(selected, window));
    assert(!draw(outside, false, true));
}

void verify_equipment_card(ImFont& font) {
    constexpr char window[] = "##station_equipment_card";
    const station_ui::EquipmentCard card{font, 1.f};
    const Rect area{{65, 25}, {220, 125}};
    const ImVec2 hover{130, 62};
    const ImVec2 outside{240, 62};
    constexpr float photo_height = 70.f;
    constexpr float footer_y = 95.f;
    constexpr ImU32 photo = IM_COL32(92, 122, 163, 255);
    constexpr ImU32 ink = IM_COL32(43, 38, 28, 255);
    constexpr ImU32 teal = IM_COL32(22, 160, 138, 255);
    constexpr ImU32 pale = IM_COL32(228, 244, 241, 255);
    constexpr ImU32 badge = IM_COL32(244, 229, 182, 255);
    const auto draw = [&](ImVec2 mouse, bool down, bool selected) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        bool activated;
        {
            const station_ui::Overlay container(window, {{60, 20}, {230, 135}});
            assert(container);
            const auto state = card.interact("##stock_dumper", area);
            activated = state.activated;
            card.paint(area, photo_height, "Small dumper", "$2,500", state, selected,
                [&](ImDrawList& list, Rect image, float radius, ImDrawFlags flags) {
                    assert(image.min.x == area.min.x && image.min.y == area.min.y &&
                           image.max.x == area.max.x && image.max.y == footer_y);
                    assert(radius == 4.f && flags == ImDrawFlags_RoundCornersTop);
                    list.AddRectFilled(image.min, image.max, photo, radius, flags);
                });
        }
        ImGui::Render();
        return activated;
    };
    const auto has_title_color = [&](const std::vector<ImDrawVert>& vertices, ImU32 color) {
        return std::any_of(vertices.begin(), vertices.end(), [&](const ImDrawVert& v) {
            return v.col == color && v.pos.y > footer_y + 3.f && v.pos.y < area.max.y - 3.f &&
                   v.pos.x > area.min.x + 3.f && v.pos.x < area.max.x - 3.f;
        });
    };
    const auto picture_and_price = [&](const std::vector<ImDrawVert>& vertices) {
        std::vector<ImDrawVert> result;
        for (const auto& v : vertices)
            if (v.col == photo || v.col == badge || (v.col == ink && v.pos.y < footer_y))
                result.push_back(v);
        return result;
    };
    const auto outline_right = [&](const std::vector<ImDrawVert>& vertices) {
        float right = area.min.x;
        for (const auto& v : vertices)
            if (v.col == teal) right = std::max(right, v.pos.x);
        return right;
    };

    assert(!draw(outside, false, false));
    const auto idle = draw_vertices(window);
    assert(color_count(idle, IM_COL32_WHITE) > 0 && color_count(idle, IM_COL32(0, 0, 0, 45)) > 0);
    assert(color_count(idle, pale) == 0 && color_count(idle, teal) == 0 && has_title_color(idle, ink));
    const auto fixed_content = picture_and_price(idle);
    assert(color_count(fixed_content, photo) > 0 && color_count(fixed_content, badge) > 0 &&
           color_count(fixed_content, ink) > 0);

    assert(!draw(hover, false, false));
    const auto hovered = draw_vertices(window);
    assert(color_count(hovered, pale) > 0 && color_count(hovered, teal) == 0 && has_title_color(hovered, ink));
    for (const auto& v : hovered)
        if (v.col == pale) assert(v.pos.y >= footer_y - 1.f);
    assert(same_vertices(fixed_content, picture_and_price(hovered)));
    assert(!draw(hover, true, false) && same_drawing(hovered, window));
    assert(!draw(hover, true, false) && same_drawing(hovered, window));
    assert(draw(hover, false, false));

    assert(!draw(hover, false, true));
    const auto selected_hover = draw_vertices(window);
    assert(color_count(selected_hover, pale) > 0 && has_title_color(selected_hover, teal));
    assert(same_vertices(fixed_content, picture_and_price(selected_hover)));
    assert(!draw(hover, true, true) && same_drawing(selected_hover, window));
    assert(draw(hover, false, true));

    assert(!draw(outside, false, true));
    const auto selected_idle = draw_vertices(window);
    assert(color_count(selected_idle, pale) == 0 && color_count(selected_idle, IM_COL32_WHITE) > 0);
    assert(has_title_color(selected_idle, teal) && !has_title_color(selected_idle, ink));
    assert(outline_right(selected_hover) == outline_right(selected_idle));
    assert(same_vertices(fixed_content, picture_and_price(selected_idle)));

    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Tab, true);
    assert(!draw(outside, false, false));
    io.AddKeyEvent(ImGuiKey_Tab, false);
    assert(!draw(outside, false, false) && same_drawing(hovered, window));
    assert(!draw(outside, false, true) && same_drawing(selected_hover, window));
    io.AddKeyEvent(ImGuiKey_Enter, true);
    assert(draw(outside, false, false));
    io.AddKeyEvent(ImGuiKey_Enter, false);
    assert(!draw(outside, false, true));
}

void draw_frame(int board, ImVec2 mouse, bool down, bool expect_custom, bool show_tabs = true,
                int native_switch = -1, ImGuiKey key = ImGuiKey_None, bool key_down = false) {
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(mouse.x, mouse.y);
    io.AddMouseButtonEvent(0, down);
    if (key != ImGuiKey_None) io.AddKeyEvent(key, key_down);
    ImGui::NewFrame();
    begin_vehicle_shop(1, 1, reinterpret_cast<uintptr_t>(boards[board]));
    assert((native_card_category("pipe", 4) == 0xff) == expect_custom);
    assert((native_offer_match("pipe", "pipe", 4) != 0) == expect_custom);
    if (native_switch >= 0) {
        uint8_t hovered{};
        native_tab("Machines", 0, &hovered, 0);
        boards[board][native_category_offset] = static_cast<unsigned char>(native_switch);
        assert((native_card_category("pipe", 4) == 0xff) == (native_switch == 0 && purchasing_enabled));
    }
    if (show_tabs) {
        tab_text(nullptr, 1, pack({580, 125}), translate_tab("ATTACHMENTS"), 0, 0);
        tab_text(nullptr, 1, pack({755, 125}), "MACHINES", 0, 0);
    }
    frame.paper = {{45, 95}, {540, 855}};
    frame.footer = {1430, 870};
    frame.has_paper = frame.has_footer = true;
    visible_thumbnails.clear();
    end_vehicle_shop();
    ImGui::Render();
}

void verify_spawn_button() {
    static int native_count;
    static int button_enabled;
    original_count = reinterpret_cast<void*>(+[](uintptr_t, const CountKey*) { return native_count; });
    original_spawn_button = reinterpret_cast<void*>(+[](const char*, const char*, int, int, uint64_t, uint64_t,
                                                         int enabled, uintptr_t, int, uint16_t, const char*) {
        button_enabled = enabled;
        return true;
    });
    frame.site = 1;
    purchases.emplace("dozer", expected_dozer_price);
    const CountKey key{5, "dozer"};
    const auto press = [&] {
        assert(count_for_spawn(0, &key) == native_count);
        return station_spawn_button("##spawn", "Spawn", 0, 0, 0, 0, 1, 0, 0, 0, nullptr);
    };
    native_count = 1;
    assert(!press() && !button_enabled);
    extra_dozers = 1;
    assert(press() && button_enabled);
    native_count = 2;
    assert(!press() && !button_enabled);
    extra_dozers = 0;
    purchases.clear();
    frame = {};
}

void verify_owned_badges() {
    original_card_images[0] = original_card_images[1] = reinterpret_cast<void*>(&draw_thumbnail);
    boards[1][shop_open_offset] = 0;
    purchases.emplace("dozer", expected_dozer_price);
    purchases.emplace("workshop_model", 7500);
    purchases.emplace("bucket", 3000);
    const auto check = [](NativeThumbnail hook, const char* id, const char* label) {
        ImGui::NewFrame();
        begin_vehicle_shop(1, 1, reinterpret_cast<uintptr_t>(boards[1]));
        auto& draw = *ImGui::GetBackgroundDrawList();
        const Rect image{{100, 120}, {380, 240}};
        visible_thumbnails.clear();
        hook(1, &draw, id, pack(image.min), pack(image.max), 4.f, ImDrawFlags_RoundCornersTop);
        assert(visible_thumbnails.size() == 1 && visible_thumbnails.front() == id);
        const auto& v = draw.VtxBuffer;
        if (!label) assert(v.empty());
        else {
            assert(v.Size > 4);
            const std::vector<ImDrawVert> actual(v.begin(), v.end());
            for (const auto& vertex : actual)
                assert(image.contains(vertex.pos) && vertex.pos.x < 240 && vertex.pos.y < 160);
            station_ui::thumbnail_badge(draw, image, *ImGui::GetFont(), station_scale({}), label);
            assert(same_vertices(actual, {v.begin() + actual.size(), v.end()}));
        }
        end_vehicle_shop();
        ImGui::Render();
    };
    for (auto hook : {station_card_image<0>, station_card_image<1>}) {
        extra_dozers = 0;
        check(hook, "dozer", "Owned 1");
        extra_dozers = 19;
        check(hook, "dozer", "Owned 20");
        check(hook, "workshop_model", "Owned 1");
        check(hook, "bucket", nullptr);
        check(hook, "feeder", nullptr);
        boards[1][shop_open_offset] = 1;
        check(hook, "dozer", nullptr);
        boards[1][shop_open_offset] = 0;
        purchasing_enabled = false;
        check(hook, "dozer", nullptr);
        purchasing_enabled = true;
    }
    extra_dozers = 0;
    purchases.clear();
}

void verify_vehicles_sale() {
    auto& io = ImGui::GetIO();
    static float width;
    static int spawn_enabled;
    static bool spawn_pressed;
    original_count = reinterpret_cast<void*>(+[](uintptr_t, const CountKey*) { return deployed ? 1 : 0; });
    original_spawn_button = reinterpret_cast<void*>(+[](const char*, const char*, int, int, uint64_t, uint64_t size,
                                                         int enabled, uintptr_t detail, int, uint16_t, const char*) {
        assert(detail == 42);
        width = unpack(size).x;
        spawn_enabled = enabled;
        return spawn_pressed;
    });
    boards[1][shop_open_offset] = 0;
    const auto draw = [&](const char* model, bool down, bool show_sell, int enabled = 1) {
        io.AddMousePosEvent(615, 398);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        begin_vehicle_shop(1, 1, reinterpret_cast<uintptr_t>(boards[1]));
        frame.selected_slot = 7; // An On Site selection must never target a Vehicles sale.
        std::string borrowed(model);
        const CountKey key{borrowed.size(), borrowed.data()};
        assert(count_for_spawn(0, &key) == int(deployed));
        borrowed.clear();
        assert(station_spawn_button("##spawn", "SPAWN", 0, 0, pack({440, 380}),
                                    pack({250, 36}), enabled, 42, 0, 0, nullptr) == spawn_pressed);
        assert((width < 250) == show_sell && frame.has_sale_action == (show_sell && !spawn_pressed));
        end_vehicle_shop();
        ImGui::Render();
    };
    const auto click = [&] {
        draw("dozer", false, true);
        draw("dozer", true, true);
        draw("dozer", false, true);
    };
    const auto before = balance;
    const auto proceeds = vehicle_sale_value(expected_dozer_price, default_resale_percentage);
    const auto initial_sales = sale_calls;
    deployed = false;
    purchases.emplace("dozer", expected_dozer_price);
    purchases.emplace("bucket", 3000);
    draw("bucket", false, false);
    draw("dozer", false, true, 0);
    assert(!spawn_enabled);
    click();
    assert(spawn_enabled && station_sale && station_sale->slot == UINT32_MAX && balance == before);
    draw("feeder", false, false);
    assert(!station_sale);
    click();
    spawn_pressed = true;
    draw("dozer", false, true);
    spawn_pressed = false;
    assert(!station_sale && sale_calls == initial_sales);
    click();
    assert(station_sale && balance == before);
    click();
    assert(!station_sale && !purchases.count("dozer") && purchases.count("bucket"));
    assert(balance == before + proceeds && sale_calls == initial_sales + 1);
    draw("dozer", false, false);

    purchases.emplace("dozer", expected_dozer_price);
    deployed = true;
    extra_dozers = 1;
    click();
    assert(station_sale && station_sale->quote.tools.empty() && spawn_enabled);
    click();
    assert(!station_sale && deployed && owned_units(1, "dozer") == 1 && purchases.count("bucket"));
    assert(balance == before + 2 * proceeds && sale_calls == initial_sales + 2);
    draw("dozer", false, true);
    assert(!spawn_enabled);
    online_station = true;
    const auto initial_returns = automatic_returns;
    click();
    assert(station_sale && station_sale->quote.network_return && automatic_returns == initial_returns);
    click();
    assert(!station_sale && automatic_returns == initial_returns + 1 && sale_calls == initial_sales + 2);
    assert(deployed && balance == before + 2 * proceeds);
    online_station = false;
    purchases.clear();
    deployed = false;
}

void verify_station_sale() {
    auto& io = ImGui::GetIO();
    uint32_t selected_slot = 3;
    bool site_vehicle = false;
    std::vector<uint8_t> online_site(native_machines::local_player_offset + 8);
    const auto address = reinterpret_cast<uintptr_t>(online_site.data());
    bool returned = false;
    const auto draw = [&](const char* model, bool down, bool show_sell) {
        io.AddMousePosEvent(615, 398);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        begin_vehicle_shop(1, 1, reinterpret_cast<uintptr_t>(boards[1]));
        NativeSelection selection{};
        stock_selection_copy(&selection, model);
        frame.station_selection = &selection;
        frame.selected_slot = selected_slot;
        frame.site_vehicle = site_vehicle;
        if (online_station || site_vehicle) frame.site = address;
        returned = station_despawn_button("##despawn", "DESPAWN", 0, 0, pack({440, 380}),
                                          pack({250, 36}), 1, 0, 0, 0, nullptr);
        if (!online_station) assert(!returned);
        assert((despawn_width < 250) == show_sell);
        assert(frame.has_sale_action == show_sell);
        end_vehicle_shop();
        ImGui::Render();
    };
    const auto click_sale = [&](const char* id = "dozer") {
        draw(id, false, true);
        draw(id, true, true);
        draw(id, false, true);
    };
    boards[1][shop_open_offset] = 0;
    purchases.emplace("dozer", expected_dozer_price);
    deployed = true;
    purchases.emplace("bucket", 3000);
    const auto proceeds = vehicle_sale_value(expected_dozer_price + 3000, default_resale_percentage);
    const auto before = balance;
    block_despawn = true;
    click_sale();
    assert(!station_sale && deployed && balance == before);
    block_despawn = false;
    click_sale();
    assert(station_sale && deployed && balance == before);
    assert(station_sale->quote.cents == proceeds * 100 && station_sale->quote.tools.size() == 1);
    selected_slot = 4;
    draw("dozer", false, true);
    assert(!station_sale);
    site_vehicle = true;
    std::array<uint8_t, native_machines::loadout_stride> service{};
    const native_machines::Slots loadout{reinterpret_cast<uintptr_t>(service.data()), 1};
    std::memcpy(service.data() + native_machines::loadout_truck_offset, &selected_slot, sizeof selected_slot);
    std::memcpy(online_site.data() + native_machines::loadout_rows_offset, &loadout, sizeof loadout);
    draw("hooklift", false, false);
    assert(site_owned && !returned && !station_sale);
    std::memset(online_site.data() + native_machines::loadout_rows_offset, 0, sizeof loadout);
    draw("dozer", false, false);
    online_station = true;
    draw("dozer", false, false);
    assert(owner_only && !station_sale && !returned);
    site_vehicle = false;
    draw("dozer", false, false); // Stale row, the live slot still belongs to someone else.
    assert(owner_only && !returned);
    selected_slot = 3;
    click_sale();
    assert(station_sale && !owner_only && !returned);
    click_sale();
    assert(!station_sale && returned && requested_sales == 1 && balance == before && deployed);
    online_station = false;
    site_vehicle = false;
    draw("feeder", false, false);
    assert(!station_sale && deployed);
    click_sale();
    assert(station_sale && deployed);
    click_sale();
    assert(!station_sale && !deployed && !purchases.count("dozer") && balance == before + proceeds);
    assert(!purchases.count("bucket"));
    draw("dozer", false, false);
    for (const auto* id : {"bucket", "trailer"}) {
        const int price = id == std::string_view("bucket") ? 3000 : 15000;
        purchases.emplace(id, price);
        const double before_equipment_sale = balance;
        block_despawn = true;
        click_sale(id);
        assert(!station_sale && purchases.count(id) && balance == before_equipment_sale);
        block_despawn = false;
        click_sale(id);
        assert(station_sale && station_sale->offer.id == id && balance == before_equipment_sale);
        click_sale(id);
        assert(!station_sale && !purchases.count(id));
        assert(balance == before_equipment_sale + vehicle_sale_value(price, default_resale_percentage));
        draw(id, false, false);
    }
}

void verify_shop_filters(const station_ui::Tabs& tabs) {
    constexpr char grid[] = "##paid_vehicles_grid";
    const float s = tabs.scale;
    const ImVec2 all{580 + 5 * s, 125 + 25 * s};
    const ImVec2 dozers{tabs.after(all, "All") + 5 * s, all.y + 4 * s};
    const ImVec2 outside{100, 100};

    draw_frame(0, outside, false, true);
    const auto idle = draw_vertices(grid);
    assert(active_category == 0 && visible_thumbnails.size() == 4);
    assert(color_count(idle, muted) > 0 && color_count(idle, ink) > 0 && color_count(idle, teal) == 4);
    assert(std::all_of(idle.begin(), idle.end(), [](const ImDrawVert& v) {
        return v.col == ink || v.col == muted || v.col == teal || v.col == sheet ||
               (v.col & ~IM_COL32_A_MASK) == (rule & ~IM_COL32_A_MASK);
    }));

    draw_frame(0, dozers, false, true);
    const auto hovered = draw_vertices(grid);
    assert(hovered.size() == idle.size() && color_count(hovered, ink) > color_count(idle, ink));
    assert(color_count(hovered, teal) == 4);
    draw_frame(0, dozers, true, true);
    assert(ImGui::GetActiveID() != 0 && active_category == 0 && same_drawing(hovered, grid));
    draw_frame(0, dozers, true, true);
    assert(active_category == 0 && same_drawing(hovered, grid));
    draw_frame(0, dozers, false, true);
    assert(std::string_view(categories[active_category].key) == "dozer");
    assert((visible_thumbnails == std::vector<std::string>{"dozer"}));
    const auto chosen = draw_vertices(grid);
    assert(color_count(chosen, teal) == 4);
    for (const auto& v : chosen)
        if (v.col == teal) assert(v.pos.x >= tabs.after(all, "All") - 1.f);
    draw_frame(0, dozers, true, true);
    assert(same_drawing(chosen, grid));
    draw_frame(0, dozers, false, true);
    draw_frame(0, outside, false, true);
    assert(same_drawing(chosen, grid));

    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Shift, true);
    draw_frame(0, outside, false, true, true, -1, ImGuiKey_Tab, true);
    draw_frame(0, outside, false, true, true, -1, ImGuiKey_Tab, false);
    assert(std::string_view(categories[active_category].key) == "dozer");
    assert(color_count(draw_vertices(grid), teal) > 4);
    io.AddKeyEvent(ImGuiMod_Shift, false);
    draw_frame(0, outside, false, true, true, -1, ImGuiKey_Enter, true);
    assert(active_category == 0 && visible_thumbnails.size() == 4);
    draw_frame(0, outside, false, true, true, -1, ImGuiKey_Enter, false);
}

void verify_narrow_shop_filters(const station_ui::Tabs& tabs) {
    constexpr char window[] = "##narrow_shop_filters";
    constexpr float left = 44, right = 106, top = 28;
    constexpr float excavators_y = top + 3 * 25 + 8;
    for (const auto& category : categories)
        if (*category.key) offers.push_back({category.key, category.label, category.key, 1, EquipmentKind::vehicle});

    const auto draw = [&](float x, bool down) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(x, excavators_y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        {
            const station_ui::Overlay container(window, {{38, 25}, {114, 240}});
            assert(container);
            assert(draw_categories(EquipmentKind::vehicle, tabs, left, right, top) ==
                   top + (std::size(categories) - 1) * 25 + 28);
            const auto& commands = ImGui::GetWindowDrawList()->CmdBuffer;
            assert(std::any_of(commands.begin(), commands.end(), [left, right](const ImDrawCmd& cmd) {
                return cmd.ElemCount && cmd.ClipRect.x == left && cmd.ClipRect.z == right;
            }));
        }
        ImGui::Render();
    };

    select_offer("hauler");
    confirming_purchase = true;
    purchase_message = "test message";
    draw(right + 3, false);
    draw(right + 3, true);
    draw(right + 3, false);
    assert(active_category == 0 && selected == "hauler" && !reset_scroll);
    draw(right - 2, false);
    draw(right - 2, true);
    assert(active_category == 0 && selected == "hauler");
    draw(right - 2, false);
    assert(std::string_view(categories[active_category].key) == "excavator");
    assert(reset_scroll && selected.empty() && !confirming_purchase && !purchase_message);
    offers.clear();
    active_category = 0;
    reset_scroll = false;
}

void verify_narrow_purchase_labels(ImFont& font) {
    const auto draw = [&](const ShopSection& section, bool confirm) {
        constexpr float right = 135.f;
        purchasing_enabled = true;
        frame.site = 1;
        frame.paper = {{45.f, 95.f}, {right, 355.f}};
        offers = {{"test_vehicle", "Test offer", "", 100, section.kind}};
        select_offer("test_vehicle");
        confirming_purchase = confirm;
        ImGui::GetIO().AddMousePosEvent(20.f, 20.f);
        ImGui::NewFrame();
        draw_left(section, &font, &font, 1.f, right);
        ImGui::Render();

        const auto vertices = draw_vertices(quote_window);
        const auto face = confirm ? boxed_orange : boxed_gold;
        float top = FLT_MAX, bottom = 0;
        for (const auto& vertex : vertices) {
            if (vertex.col != face) continue;
            top = std::min(top, vertex.pos.y);
            bottom = std::max(bottom, vertex.pos.y);
        }
        float first_y = FLT_MAX, last_y = 0;
        size_t glyph_vertices = 0;
        for (const auto& vertex : vertices) {
            // The border and shadow have vertices at the edges. The interior ink is the caption.
            if (vertex.col != boxed_ink || vertex.pos.y <= top + 4.f || vertex.pos.y >= bottom - 4.f) continue;
            assert(vertex.pos.x >= 61.f && vertex.pos.x <= right - 16.f);
            first_y = std::min(first_y, vertex.pos.y);
            last_y = std::max(last_y, vertex.pos.y);
            ++glyph_vertices;
        }
        const std::string_view label = confirm ? "Confirm purchase" : section.buy;
        assert(glyph_vertices == 4 * (label.size() - std::count(label.begin(), label.end(), ' ')));
        assert(last_y - first_y > 12.5f);
    };
    for (const auto& section : sections) {
        draw(section, false);
        draw(section, true);
    }
    select_offer({});
    offers.clear();
    frame = {};
    purchasing_enabled = false;
}

void verify_shop_purchase_visuals() {
    const ImVec2 over{100, 195};
    const ImVec2 outside{100, 245};

    balance = 99999;
    draw_frame(0, outside, false, true);
    const auto disabled = draw_vertices(quote_window);
    assert(color_count(disabled, boxed_disabled_face) == 4 && color_count(disabled, boxed_red) == 0);
    draw_frame(0, over, false, true);
    assert(same_drawing(disabled, quote_window));
    draw_frame(0, over, true, true);
    assert(same_drawing(disabled, quote_window));
    draw_frame(0, over, false, true);
    assert(!confirming_purchase && purchase_calls == 0);

    balance = 125000;
    draw_frame(0, outside, false, true);
    const auto buy = draw_vertices(quote_window);
    assert(color_count(buy, boxed_gold) == 4 && color_count(buy, boxed_red) == 0);
    assert(color_count(buy, boxed_disabled_face) == 0 && color_count(buy, boxed_orange) == 0);
    draw_frame(0, over, false, true);
    const auto hovered_buy = draw_vertices(quote_window);
    assert(color_count(hovered_buy, boxed_gold) == 4 && color_count(hovered_buy, boxed_red) > 0);
    draw_frame(0, over, true, true);
    assert(!confirming_purchase && purchase_calls == 0 && same_drawing(hovered_buy, quote_window));
    draw_frame(0, over, true, true);
    assert(!confirming_purchase && same_drawing(hovered_buy, quote_window));
    draw_frame(0, over, false, true);
    assert(confirming_purchase && purchase_calls == 0);

    balance = 99999;
    draw_frame(0, over, false, true);
    const auto disabled_confirm = draw_vertices(quote_window);
    assert(color_count(disabled_confirm, boxed_disabled_face) == 4 && color_count(disabled_confirm, boxed_orange) == 0);
    draw_frame(0, over, true, true);
    assert(same_drawing(disabled_confirm, quote_window));
    draw_frame(0, over, false, true);
    draw_frame(0, over, false, true, true, -1, ImGuiKey_Enter, true);
    assert(confirming_purchase && purchase_calls == 0);
    assert(same_drawing(disabled_confirm, quote_window));
    draw_frame(0, over, false, true, true, -1, ImGuiKey_Enter, false);

    balance = 125000;
    draw_frame(0, over, false, true);
    const auto confirm = draw_vertices(quote_window);
    assert(color_count(confirm, boxed_orange) == 4 && color_count(confirm, boxed_gold) == 0);
    assert(color_count(confirm, boxed_red) > 0);
    draw_frame(0, over, true, true);
    assert(confirming_purchase && purchase_calls == 0 && same_drawing(confirm, quote_window));
    draw_frame(0, over, true, true);
    assert(same_drawing(confirm, quote_window));
    draw_frame(0, outside, false, true);
    assert(confirming_purchase && purchase_calls == 0);
    assert(color_count(draw_vertices(quote_window), boxed_red) == 0);
}
} // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    const auto row = std::find_if(std::begin(rows), std::end(rows), [id](const StationRow& item) {
        return id == item.name;
    });
    return row == std::end(rows) ? EquipmentKind::none : station_row_kind(row->kind);
}

bool station_equipment_dispatchable(std::string_view id) {
    return id != "bandvagn" && id != "unreleased_attachment" && id != "unreleased_trailer";
}

int main() {
    assert(resale_total(vehicle_sale_cents(25813, 33)) == "$8,518.29");
    MLApi api{};
    api.ImGui = test_imgui;
    api.Toast = [](const char*) {};
    loader = &api;
    ready = true;
    thumbnail = draw_thumbnail;
    read_station = read_catalog;
    stock_rows = 8;
    original_card_category = reinterpret_cast<void*>(&stock_card_category);
    original_offer_match = reinterpret_cast<void*>(&stock_offer_match);
    original_tab = reinterpret_cast<void*>(&stock_tab_pressed);
    original_text = reinterpret_cast<void*>(&stock_tab_text);
    original_translate_tab = reinterpret_cast<void*>(&stock_translate);
    original_despawn_button = reinterpret_cast<void*>(&stock_despawn_button);
    boards[0][shop_open_offset] = boards[1][shop_open_offset] = 1;
    boards[0][native_category_offset] = boards[1][native_category_offset] = 1;

    ImGui::SetAllocatorFunctions(test_alloc, test_free);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1440, 900};
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    auto* font = io.Fonts->AddFontDefault();

    verify_tab_palette("##shop_tab_palette", *font, station_ui::shop_tab_palette, IM_COL32(17, 155, 136, 255));
    verify_tab_palette("##dispatch_tab_palette", *font, station_ui::dispatch_tab_palette, IM_COL32(232, 100, 30, 255));
    verify_boxed_tab(*font);
    verify_equipment_card(*font);
    verify_narrow_shop_filters({*font, 1.f});
    verify_narrow_purchase_labels(*font);

    const auto click = [](ImVec2 where, bool expect_paid) {
        draw_frame(0, where, false, expect_paid);
        draw_frame(0, where, true, expect_paid);
        draw_frame(0, where, false, expect_paid);
    };
    draw_frame(0, {100, 100}, false, false);
    const float scale = 900.0f / 1080.0f;
    const float last_caption = framework::gui::text_size(*font, 12.5f * scale, "MACHINES").x;
    const ImVec2 vehicles_tab{755 + last_caption + 26 * scale, 130};
    const auto idle_tab = draw_vertices();
    assert(color_count(idle_tab, muted) > 0 && color_count(idle_tab, ink) == 0);
    draw_frame(0, vehicles_tab, false, false);
    const auto hovered_tab = draw_vertices();
    assert(color_count(hovered_tab, ink) > 0 && color_count(hovered_tab, teal) == 0);
    draw_frame(0, vehicles_tab, true, false);
    assert(ImGui::GetActiveID() != 0 && active == EquipmentKind::none && same_drawing(hovered_tab));
    draw_frame(0, vehicles_tab, true, false);
    assert(active == EquipmentKind::none && same_drawing(hovered_tab));
    draw_frame(0, vehicles_tab, false, false);
    const auto selected_tab = draw_vertices();
    assert(color_count(selected_tab, teal) == 4 && !same_drawing(hovered_tab));
    assert(active == EquipmentKind::vehicle && visible_thumbnails.size() == 4);
    for (const auto* id : {"bandvagn", "unreleased_attachment", "unreleased_trailer"}) {
        const auto unreleased = std::find_if(offers.begin(), offers.end(),
            [id](const EquipmentOffer& offer) { return offer.id == id; });
        assert(unreleased != offers.end() && !unreleased->dispatchable && !shop_offer_visible(*unreleased));
        purchases.emplace(id, 34000);
        assert(shop_offer_visible(*unreleased));
        purchases.erase(id);
    }
    assert(std::any_of(offers.begin(), offers.end(), [](const EquipmentOffer& offer) {
        return offer.id == "new_stock_model" && offer.name == "new_stock_model" && offer.price > 0;
    }));
    draw_frame(0, vehicles_tab, true, true);
    assert(active == EquipmentKind::vehicle && same_drawing(selected_tab));
    draw_frame(0, vehicles_tab, false, true);
    assert(active == EquipmentKind::vehicle && same_drawing(selected_tab));
    verify_shop_filters({*font, scale});

    draw_frame(1, {100, 100}, false, true);
    assert(active == EquipmentKind::vehicle && visible_thumbnails.size() == 4);
    draw_frame(0, {100, 100}, false, true, false);
    assert(active == EquipmentKind::vehicle && visible_thumbnails.empty());
    draw_frame(0, {100, 100}, false, true);
    assert(active == EquipmentKind::vehicle && visible_thumbnails.size() == 4);

    draw_frame(0, {100, 100}, false, true, true, 1);
    assert(active == EquipmentKind::none && visible_thumbnails.empty());

    purchasing_enabled = true;
    click(vehicles_tab, false);
    draw_frame(0, {620, 230}, false, true);
    draw_frame(0, {620, 230}, true, true);
    assert(selected.empty());
    draw_frame(0, {620, 230}, false, true);
    assert(selected == "dozer");
    verify_shop_purchase_visuals();
    quotes.tuning.values[static_cast<size_t>(PriceControl::scale)] = 1.2;
    ++quotes.revision;
    expected_dozer_price = 120000;
    draw_frame(0, {100, 195}, false, true);
    assert(!confirming_purchase && purchase_calls == 0 && selected == "dozer");
    const auto current_dozer = std::find_if(offers.begin(), offers.end(),
        [](const EquipmentOffer& offer) { return offer.id == "dozer"; });
    assert(current_dozer != offers.end() && current_dozer->price == expected_dozer_price);
    awaiting_checkpoint = true;
    click({100, 195}, true);
    click({100, 195}, true);
    assert(!confirming_purchase && purchase_calls == 0);
    awaiting_checkpoint = false;
    click({100, 195}, true);
    assert(confirming_purchase && purchase_calls == 0);
    checkout_scale = 1.25; // The file changed after the frame's price lookup.
    click({100, 195}, true);
    assert(!confirming_purchase && purchase_calls == 0);
    expected_dozer_price = 125000;
    click({100, 195}, true);
    assert(confirming_purchase);
    const ImVec2 outside_purchase{100, 245};
    draw_frame(0, outside_purchase, false, true);
    assert(color_count(draw_vertices(quote_window), boxed_red) == 0);
    draw_frame(0, outside_purchase, false, true, true, -1, ImGuiKey_Tab, true);
    draw_frame(0, outside_purchase, false, true, true, -1, ImGuiKey_Tab, false);
    assert(color_count(draw_vertices(quote_window), boxed_red) > 0);
    draw_frame(0, outside_purchase, false, true, true, -1, ImGuiKey_Enter, true);
    assert(!confirming_purchase && purchase_calls == 1 && purchases.count("dozer"));
    deployed = true;
    block_despawn = true;
    draw_frame(0, {100, 195}, false, true, true, -1, ImGuiKey_Enter, false);
    assert(color_count(draw_vertices(quote_window), boxed_disabled_face) == 4);
    click({100, 195}, true);
    assert(purchase_calls == 1 && sale_calls == 0 && !confirming_sale);
    // Buy a spare while the live copy is occupied, then sell only the spare.
    draw_frame(0, {10, 10}, false, true);
    float bottom = 0;
    for (const auto& vertex : draw_vertices(quote_window))
        if (vertex.col == boxed_gold) bottom = std::max(bottom, vertex.pos.y);
    assert(bottom > 250);
    click({100, bottom - 10}, true);
    assert(confirming_purchase && !confirming_sale);
    click({100, bottom - 10}, true);
    assert(!confirming_purchase && purchase_calls == 2 && owned_units(1, "dozer") == 2);
    block_despawn = false;
    click({100, 195}, true);
    click({100, 195}, true);
    assert(owned_units(1, "dozer") == 1 && deployed && sale_calls == 1);
    online_station = true;
    const auto pending_balance = balance;
    click({100, 195}, true);
    assert(confirming_sale && confirming_sale->network_return && !automatic_returns);
    click({100, 195}, true);
    assert(!confirming_sale && automatic_returns == 1 && balance == pending_balance && deployed && sale_calls == 1);
    online_station = false;
    click({100, 195}, true);
    assert(confirming_sale && sale_calls == 1);
    checkout_scale = 1.5;
    click({100, 195}, true);
    assert(!confirming_sale && sale_calls == 1 && purchases.count("dozer"));
    expected_dozer_price = 150000;
    click({100, 195}, true);
    assert(confirming_sale && sale_calls == 1);
    const auto before_sale = balance;
    click({100, 195}, true);
    assert(!confirming_sale && sale_calls == 2 && !purchases.count("dozer"));
    assert(balance == before_sale + 112500 && !deployed);
    quotes.tuning = {};
    ++quotes.revision;

    draw_frame(0, {100, 100}, false, true, true, 0);
    assert(active == EquipmentKind::none && displayed == EquipmentKind::attachment && selected.empty());
    assert((visible_thumbnails == std::vector<std::string>{"bucket", "workshop_bucket", "tiltrotator"}));
    assert(std::any_of(offers.begin(), offers.end(), [](const EquipmentOffer& offer) {
        return offer.id == "workshop_bucket" && offer.price == 6500;
    }));
    click({620, 210}, true);
    assert(selected == "bucket");
    click({100, 195}, true);
    click({100, 195}, true);
    assert(purchase_calls == 3 && purchases.count("bucket"));
    click({100, 195}, true);
    assert(confirming_sale);
    click({100, 195}, true);
    assert(!confirming_sale && !purchases.count("bucket") && sale_calls == 3);

    const float vehicle_caption = framework::gui::text_size(*font, 12.5f * scale, "VEHICLES").x;
    const float trailer_x = 755 + last_caption + vehicle_caption + 49 * scale;
    click(vehicles_tab, true);
    assert(active == EquipmentKind::vehicle);
    draw_frame(0, {trailer_x, 130}, false, true);
    const auto other_tab_hovered = draw_vertices();
    assert(color_count(other_tab_hovered, teal) == 4);
    draw_frame(0, {trailer_x, 130}, true, true);
    assert(active == EquipmentKind::vehicle && same_drawing(other_tab_hovered));
    draw_frame(0, {trailer_x, 130}, false, true);
    const auto trailer_selected = draw_vertices();
    assert(color_count(trailer_selected, teal) == 4 && !same_drawing(other_tab_hovered));
    for (const auto& v : trailer_selected)
        if (v.col == teal) assert(v.pos.x > vehicles_tab.x + vehicle_caption);
    assert(active == EquipmentKind::trailer && displayed == EquipmentKind::trailer && selected.empty());
    assert((visible_thumbnails == std::vector<std::string>{"workshop_trailer", "trailer"}));
    assert(std::any_of(offers.begin(), offers.end(), [](const EquipmentOffer& offer) {
        return offer.id == "workshop_trailer" && offer.price == 17500;
    }));
    click({940, 210}, true);
    assert(selected == "trailer");
    click({100, 195}, true);
    click({100, 195}, true);
    assert(purchase_calls == 4 && purchases.count("trailer"));
    click({100, 195}, true);
    assert(confirming_sale);
    click({100, 195}, true);
    assert(!confirming_sale && !purchases.count("trailer") && sale_calls == 4);

    // Focus the tab strip with the pointer, then Shift+Tab to the previous tab with
    // the host's directional keyboard navigation disabled.
    click({trailer_x, 130}, true);
    draw_frame(0, {100, 100}, false, true);
    io.AddKeyEvent(ImGuiMod_Shift, true);
    draw_frame(0, {100, 100}, false, true, true, -1, ImGuiKey_Tab, true);
    draw_frame(0, {100, 100}, false, true, true, -1, ImGuiKey_Tab, false);
    assert(active == EquipmentKind::trailer && color_count(draw_vertices(), teal) > 4);
    io.AddKeyEvent(ImGuiMod_Shift, false);
    draw_frame(0, {100, 100}, false, true, true, -1, ImGuiKey_Enter, true);
    assert(active == EquipmentKind::vehicle);
    draw_frame(0, {100, 100}, false, true, true, -1, ImGuiKey_Enter, false);

    draw_frame(0, {100, 100}, false, true, true, 2);
    assert(visible_thumbnails.empty());
    expected_dozer_price = 100000;
    verify_spawn_button();
    verify_owned_badges();
    verify_vehicles_sale();
    verify_station_sale();
    ImGui::DestroyContext();
}
