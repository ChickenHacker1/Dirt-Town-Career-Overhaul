#define NOMINMAX
#include <windows.h>
#include "modloader.h"
#include "shop.hpp"
#include "station.hpp"
#include "ownership.hpp"
#include "native_machines.hpp"
#include "framework/gui/forward_station.hpp"
#include "framework/session_log.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <utility>

const Catalog& refresh_price_catalog(uintptr_t site);
const Catalog& current_price_catalog(uintptr_t site);

namespace {
using framework::LogLevel;
using framework::gui::Rect;
namespace station_ui = framework::gui::station;
constexpr char mod_id[] = "paid_vehicles";
constexpr ImU32 ink = IM_COL32(43, 38, 28, 255);
constexpr ImU32 muted = IM_COL32(101, 89, 67, 255);
constexpr ImU32 sheet = IM_COL32(244, 242, 237, 255);
constexpr ImU32 rule = IM_COL32(190, 183, 167, 255);

struct Category {
    const char* key;
    const char* label;
};

constexpr Category categories[] = {
    {"", "All"}, {"hauler", "Haulers"}, {"dozer", "Dozers"}, {"excavator", "Excavators"},
    {"roller", "Rollers"}, {"loader", "Loaders"}, {"carrier", "Carriers"}, {"vehicle", "Other"}
};

struct ShopSection {
    EquipmentKind kind;
    const char* tab;
    const char* heading;
    const char* buy;
};

constexpr ShopSection sections[] = {
    {EquipmentKind::vehicle, "VEHICLES", "THE SHOP  /  VEHICLES", "Buy one vehicle"},
    {EquipmentKind::trailer, "TRAILERS", "THE SHOP  /  TRAILERS", "Buy one trailer"},
    {EquipmentKind::attachment, "ATTACHMENTS", "THE SHOP  /  ATTACHMENTS", "Buy one attachment"},
};

struct NativeSelection {
    const char* data;
    size_t size;
    char storage[16];
};
static_assert(sizeof(NativeSelection) == 0x20);

struct ShopFrame {
    uintptr_t ui, site, board;
    ImVec2 first_tab, last_tab;
    char last_tab_label[96];
    Rect paper;
    ImVec2 footer;
    unsigned tabs;
    bool has_paper, has_footer, has_attachments_tab;
    const NativeSelection* station_selection;
    bool has_sale_action, sale_confirmed;
    uint32_t selected_slot = UINT32_MAX;
    bool site_vehicle = false;
    bool no_spare = false;
    char spawn_model[framework::station_item_id_limit + 1]{};
};

using NativeText = void (*)(void*, int, uint64_t, const char*, float, ImU32);
using NativeRect = void (*)(void*, const ImVec2*, const ImVec2*, ImU32, float, int);
using NativeGradient = void (*)(void*, const ImVec2*, const ImVec2*, ImU32, ImU32, ImU32, ImU32);
using NativeButton = bool (*)(const char*, uint64_t, uint8_t*, int);
using NativeThumbnail = void (*)(uintptr_t, ImDrawList*, const char*, uint64_t, uint64_t, float, int);
static_assert(ImDrawFlags_RoundCornersTop == 0x30);
using NativeCardCategory = uint8_t (*)(const char*, size_t);
using NativeCompare = int (*)(const char*, const char*, size_t);
using NativeTranslate = const char* (*)(const char*);
using NativeMeasure = uint64_t (*)(int, const char*, float);
using NativeStationAction = bool (*)(const char*, const char*, int, int, uint64_t, uint64_t,
                                    int, uintptr_t, int, uint16_t, const char*);
using NativeStationSlot = int32_t (*)(uintptr_t, uint32_t, const NativeSelection*);

const MLApi* loader;
ReadStationCatalog read_station;
size_t stock_rows;
NativeThumbnail thumbnail;
NativeMeasure measure_caption;
void* original_text;
void* original_footer;
void* original_paper;
void* original_tab;
void* original_card_category;
void* original_offer_match;
void* original_translate_tab;
void* original_details;
void* original_return_help;
void* original_away_help;
void* original_despawn_button;
void* original_count;
void* original_spawn_button;
void* original_card_images[2]{};
NativeStationSlot station_slot;
std::atomic<bool> ready{false};
ShopFrame frame{};
uintptr_t last_site;
EquipmentKind active;
EquipmentKind displayed;
size_t active_category;
std::string selected;
bool confirming_purchase;
std::optional<SaleQuote> confirming_sale;
bool reset_scroll;
const char* purchase_message;
std::vector<EquipmentOffer> offers;
uint64_t displayed_revision;

struct StationSale {
    uintptr_t site, board;
    EquipmentOffer offer;
    SaleQuote quote;
    std::string description;
    uint32_t slot;
    int frame_number;
};
std::optional<StationSale> station_sale;
const char* station_sale_error = nullptr;

ImVec2 unpack(uint64_t packed) {
    ImVec2 point;
    std::memcpy(&point, &packed, sizeof(point));
    return point;
}

uint64_t pack(ImVec2 point) {
    uint64_t packed;
    std::memcpy(&packed, &point, sizeof(point));
    return packed;
}

float tab_width(const char* caption) { return unpack(measure_caption(1, caption, 0)).x; }

void tab_text(void* draw, int font, uint64_t position, const char* text, float wrap, ImU32 color) {
    if (frame.board) {
        if (!frame.tabs) frame.first_tab = unpack(position);
        frame.last_tab = unpack(position);
        strncpy_s(frame.last_tab_label, text, _TRUNCATE);
        ++frame.tabs;
    }
    reinterpret_cast<NativeText>(original_text)(draw, font, position, text, wrap, color);
}

void footer_rect(void* draw, const ImVec2* a, const ImVec2* b, ImU32 color, float rounding, int flags) {
    if (frame.board) {
        frame.has_footer = true;
        frame.footer = {b->x, a->y};
    }
    reinterpret_cast<NativeRect>(original_footer)(draw, a, b, color, rounding, flags);
}

void paper_rect(void* draw, const ImVec2* a, const ImVec2* b, ImU32 ul, ImU32 ur, ImU32 br, ImU32 bl) {
    if (frame.board) {
        frame.has_paper = true;
        frame.paper = {*a, *b};
    }
    reinterpret_cast<NativeGradient>(original_paper)(draw, a, b, ul, ur, br, bl);
}

bool native_tab(const char* id, uint64_t size, uint8_t* hovered, int flags) {
    bool pressed = reinterpret_cast<NativeButton>(original_tab)(id, size, hovered, flags);
    if (frame.board && pressed) {
        active = EquipmentKind::none;
        displayed = EquipmentKind::none;
    }
    return pressed;
}

const char* translate_tab(const char* text) {
    if (frame.board && std::strcmp(text, "ATTACHMENTS") == 0) frame.has_attachments_tab = true;
    return reinterpret_cast<NativeTranslate>(original_translate_tab)(text);
}

constexpr uintptr_t shop_open_offset = 0x88;
constexpr uintptr_t native_category_offset = 0x89;

bool native_shop_open() {
    return frame.board && *reinterpret_cast<const uint8_t*>(frame.board + shop_open_offset);
}

// This is the same per-model count used by the Vehicles work order. Leave
// the number alone and disable only its new-copy action when fully deployed.
struct CountKey {
    size_t length;
    const char* name;
};

int count_for_spawn(uintptr_t rows, const CountKey* key) {
    int count = reinterpret_cast<decltype(&count_for_spawn)>(original_count)(rows, key);
    frame.no_spare = false;
    frame.spawn_model[0] = '\0';
    if (key && key->name && key->length <= framework::station_item_id_limit && ownership_active(frame.site)) {
        const std::string_view id(key->name, key->length);
        if (station_equipment_kind(id) == EquipmentKind::vehicle) {
            const auto units = owned_units(frame.site, id);
            if (multiplayer_station(frame.site) || id == "hooklift") {
                const auto local = deployed_units(frame.site, id);
                if (local) count = static_cast<int>(*local);
                else frame.no_spare = true;
            }
            frame.no_spare = frame.no_spare || count >= static_cast<int>(units);
            // The work order's key is borrowed only for this count call.
            if (units) {
                std::memcpy(frame.spawn_model, id.data(), id.size());
                frame.spawn_model[id.size()] = '\0';
            }
        }
    }
    return count;
}

// The stock On Site captions already include the owner's name. Replace
// only the two hints which promise that another player can send it back.
uintptr_t station_return_help(uintptr_t out, const char* text, int seconds) {
    if (multiplayer_station(frame.site)) text = "You can share vehicles. Only their owners can despawn or sell them.";
    return reinterpret_cast<decltype(&station_return_help)>(original_return_help)(out, text, seconds);
}

uintptr_t station_away_help(uintptr_t out, const char* text, const char* player, size_t length) {
    if (multiplayer_station(frame.site)) text = "{0} is away. Only the owner can send this machine back.";
    return reinterpret_cast<decltype(&station_away_help)>(original_away_help)(out, text, player, length);
}

// The Station passes the selected row to a separate details draw now.
// Its key is a borrowed string view, valid only during that call.
void station_details(uintptr_t ui, uintptr_t draw, uintptr_t site, uintptr_t board, uintptr_t row,
                     uintptr_t bounds, int mode, uintptr_t a, uintptr_t b, uintptr_t c) {
    const auto previous = frame.station_selection;
    const auto previous_slot = frame.selected_slot;
    const auto previous_owner = frame.site_vehicle;
    if (frame.board == board && row) {
        frame.station_selection = reinterpret_cast<const NativeSelection*>(row + 8);
        frame.selected_slot = *reinterpret_cast<const uint32_t*>(row);
        frame.site_vehicle = *reinterpret_cast<const uint8_t*>(row + 0x28) != 0;
    }
    reinterpret_cast<decltype(&station_details)>(original_details)(ui, draw, site, board, row, bounds, mode, a, b, c);
    frame.station_selection = previous;
    frame.selected_slot = previous_slot;
    frame.site_vehicle = previous_owner;
}

std::string_view selected_station_equipment() {
    const auto* key = frame.station_selection;
    if (!key || !key->data || !key->size || key->size > framework::station_item_id_limit) return {};
    const std::string_view id(key->data, key->size);
    if (station_equipment_kind(id) != EquipmentKind::none) return id;
    if (!station_slot) return {};
    const NativeSelection lookup{key->data, key->size, {}};
    const auto slot = station_slot(frame.site, native_machines::local_player(frame.site), &lookup);
    if (slot < 0 || !native_machines::roster(frame.site).at(slot)) return {};
    const auto model = deployed_equipment_model(frame.site, static_cast<size_t>(slot));
    return station_equipment_kind(model) != EquipmentKind::none ? model : std::string_view{};
}

EquipmentKind current_section() {
    if (!native_shop_open()) return EquipmentKind::none;
    if (active == EquipmentKind::vehicle) return active;
    if (!ownership_active(frame.site)) return EquipmentKind::none;
    if (active != EquipmentKind::none) return active;
    const auto native_category = *reinterpret_cast<const uint8_t*>(frame.board + native_category_offset);
    return native_category == 0 ? EquipmentKind::attachment : EquipmentKind::none;
}

bool uses_paid_shop(const char* item, size_t length) {
    return native_shop_open() && ownership_active(frame.site) &&
           station_equipment_kind(std::string_view(item, length)) != EquipmentKind::none;
}

uint8_t native_card_category(const char* item, size_t length) {
    // The Shop still needs its native offer list to decide which tabs to draw.
    // This call is only used to match an offer to the card grid's active tab.
    if (current_section() != EquipmentKind::none || uses_paid_shop(item, length)) return 0xff;
    return reinterpret_cast<NativeCardCategory>(original_card_category)(item, length);
}

int native_offer_match(const char* offer, const char* selection, size_t length) {
    // Skip the native purchase details while our own quote panel is visible.
    if (current_section() != EquipmentKind::none || uses_paid_shop(offer, length)) return 1;
    return reinterpret_cast<NativeCompare>(original_offer_match)(offer, selection, length);
}

void select_offer(std::string_view id) {
    selected = id;
    confirming_purchase = false;
    confirming_sale.reset();
    purchase_message = nullptr;
}

bool shop_offer_visible(const EquipmentOffer& offer) {
    return offer.dispatchable || owns_vehicle(frame.site, offer.id);
}

std::vector<EquipmentOffer> latest_offers() {
    StationCatalog station{};
    read_station(&station);
    return shop_offers(station, stock_rows, refresh_price_catalog(frame.site), &station_equipment_dispatchable);
}

bool price_still_current(const EquipmentOffer& item, const std::vector<EquipmentOffer>& latest) {
    return std::any_of(latest.begin(), latest.end(), [&](const EquipmentOffer& offer) {
        return offer.id == item.id && offer.kind == item.kind && offer.price == item.price &&
               offer.dispatchable == item.dispatchable;
    });
}

constexpr auto checkpoint_notice = "Save once before trading with an isolated fleet or wallet.";

const char* sale_block_reason(EquipmentSaleResult status) {
    switch (status) {
    case EquipmentSaleResult::ready:
    case EquipmentSaleResult::sold: return nullptr;
    case EquipmentSaleResult::despawn_blocked: return "The Forward Station cannot despawn this vehicle right now.";
    case EquipmentSaleResult::changed: return "Equipment or price changed. Review the new quote.";
    case EquipmentSaleResult::tool_blocked: return "The attachment cannot be released safely right now.";
    case EquipmentSaleResult::return_required: return "Return this equipment to the depot before selling it.";
    case EquipmentSaleResult::select_copy: return "Choose the vehicle to sell in On Site.";
    case EquipmentSaleResult::excess: return "Return or buy the extra copies before selling.";
    case EquipmentSaleResult::station_busy: return "Wait for the Forward Station operation to finish.";
    case EquipmentSaleResult::checkpoint_required: return checkpoint_notice;
    case EquipmentSaleResult::unowned: return "You no longer own this item.";
    case EquipmentSaleResult::unavailable: return "Sale unavailable.";
    }
    return "Sale unavailable.";
}

const char* sell_caption(EquipmentKind kind) {
    switch (kind) {
    case EquipmentKind::attachment: return "Sell attachment";
    case EquipmentKind::trailer: return "Sell trailer";
    default: return "Sell vehicle";
    }
}

std::string resale_total(int64_t cents) {
    return format_shop_price(cents / 100, static_cast<int>(cents % 100));
}

std::string sale_description(const EquipmentOffer& item, const SaleQuote& quote,
                             const std::vector<EquipmentOffer>& catalog) {
    if (item.kind == EquipmentKind::attachment && !quote.tools.empty())
        return quote.tools.size() == 1 ? "Removes the attachment. You keep the vehicle." :
            "Removes all " + std::to_string(quote.tools.size()) + " of your deployed copies for one payout.";
    if (item.kind != EquipmentKind::vehicle) return "Selling removes this item from your fleet.";
    if (quote.network_return) return "Selling automatically despawns this vehicle. You keep your attachments.";
    if (quote.tools.empty()) return quote.vehicle ? "Sell this vehicle." : "Sell one spare vehicle.";
    std::string description = "Includes ";
    for (const auto& tool : quote.tools) {
        if (&tool != &quote.tools.front()) description += " and ";
        const auto match = std::find_if(catalog.begin(), catalog.end(),
            [&](const auto& row) { return row.id == tool.id; });
        description += match == catalog.end() ? tool.id : match->name;
    }
    return description;
}

void complete_sale(const EquipmentOffer& item, const SaleQuote& quote, uint32_t slot = UINT32_MAX) {
    const auto latest = latest_offers();
    if (!price_still_current(item, latest)) {
        loader->Toast("Quote updated. Review the current resale value.");
        return;
    }
    if (quote.network_return) {
        if (!submit_sale_return(frame.site, item, quote))
            loader->Toast("Equipment or price changed. Review the sale again.");
        return;
    }
    const auto result = sale_block_reason(sell_equipment(frame.site, item.id, item.price, slot, latest, &quote));
    loader->Toast(result ? result : "Sale complete.");
    if (!result && !item.dispatchable && selected == item.id) select_offer({});
}

float station_scale(const MLImGui& gui) {
    return gui.scale > 0.f && std::isfinite(gui.scale) ? gui.scale :
        std::clamp(ImGui::GetIO().DisplaySize.y / 1080.0f, 0.6f, 4.0f);
}

// Both native card loops draw a thumbnail immediately before the deployment
// counter. Keep that counter intact and annotate only owned vehicle images.
template<int Index>
void station_card_image(uintptr_t ui, ImDrawList* draw, const char* id, uint64_t a, uint64_t b,
                        float rounding, int corners) {
    reinterpret_cast<NativeThumbnail>(original_card_images[Index])(ui, draw, id, a, b, rounding, corners);
    if (!frame.board || native_shop_open() || !draw || !id || !ownership_active(frame.site)) return;
    const auto units = owned_units(frame.site, id);
    if (!units || station_equipment_kind(id) != EquipmentKind::vehicle) return;
    const auto gui = framework::gui::capture(*loader);
    const framework::gui::FrameScope gui_frame(gui);
    if (!gui_frame || !gui.font_bold) return;
    char label[24];
    std::snprintf(label, sizeof label, "Owned %u", units);
    station_ui::thumbnail_badge(*draw, {unpack(a), unpack(b)}, *static_cast<ImFont*>(gui.font_bold),
                                station_scale(gui), label);
}

void draw_station_sale(std::string_view id, EquipmentKind kind, uint32_t slot, Rect bounds, ImFont& font, float scale) {
    const int frame_number = ImGui::GetFrameCount();
    if (station_sale && (station_sale->site != frame.site || station_sale->board != frame.board ||
                         station_sale->offer.id != id || station_sale->slot != slot ||
                         station_sale->frame_number < frame_number - 1)) station_sale.reset();
    if (station_sale) station_sale->frame_number = frame_number;
    const station_ui::Overlay overlay("##paid_vehicles_station_sale", bounds);
    if (!overlay) return;
    frame.has_sale_action = true;
    const auto caption = station_sale
        ? "Sell for " + resale_total(station_sale->quote.cents) : sell_caption(kind);
    const float label_width = framework::gui::text_size(font, 12.5f * scale, caption.c_str()).x;
    const float caption_pixels = 12.5f * scale * std::min(1.0f,
        (bounds.max.x - bounds.min.x - 8.f * scale) / std::max(1.f, label_width));
    const station_ui::BoxedTab sale{font, scale, caption_pixels};
    if (sale.draw("##sell_station_equipment", caption.c_str(), bounds, station_sale.has_value())) {
        if (station_sale) {
            frame.sale_confirmed = true;
        } else {
            const auto current = latest_offers();
            const auto item = std::find_if(current.begin(), current.end(), [id, kind](const EquipmentOffer& offer) {
                return offer.id == id && offer.kind == kind;
            });
            const auto quote = item == current.end() ? SaleQuote{} :
                equipment_sale_quote(frame.site, id, item->price, slot, current);
            if (const auto reason = sale_block_reason(quote.status)) {
                framework::log(LogLevel::info, "shop", "Sale blocked for %.*s: %s",
                               static_cast<int>(id.size()), id.data(), reason);
                loader->Toast(reason);
                station_sale_error = reason;
            } else station_sale = StationSale{frame.site, frame.board, *item, quote,
                                             sale_description(*item, quote, current), slot, frame_number};
        }
    }
    if (!ImGui::IsItemHovered() || station_sale) station_sale_error = nullptr;
    if (station_sale && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", station_sale->description.c_str());
    else if (station_sale_error)
        ImGui::SetTooltip("%s", station_sale_error);
}

template<class DrawNative>
bool station_action_with_sale(std::string_view model, EquipmentKind kind, uint32_t slot,
                              uint64_t packed_pos, uint64_t packed_size, DrawNative draw_native) {
    if (model.empty() || !frame.board || native_shop_open()) return draw_native(packed_size);
    const auto gui = framework::gui::capture(*loader);
    const framework::gui::FrameScope gui_frame(gui);
    if (!gui_frame || !gui.font_bold) return draw_native(packed_size);

    const float scale = station_scale(gui);
    auto size = unpack(packed_size);
    Rect sale{};
    if (!station_ui::split_action_row(unpack(packed_pos), size, sale, scale)) return draw_native(packed_size);
    if (draw_native(pack(size))) return true;
    try {
        draw_station_sale(model, kind, slot, sale, *static_cast<ImFont*>(gui.font_bold), scale);
    } catch (const std::exception& e) {
        framework::log(LogLevel::error, "shop", "Unable to draw Station sale: %s", e.what());
    }
    return false;
}

bool station_spawn_button(const char* id, const char* caption, int font, int flags, uint64_t pos,
                          uint64_t size, int enabled, uintptr_t detail, int style,
                          uint16_t options, const char* reason) {
    const auto native = reinterpret_cast<NativeStationAction>(original_spawn_button);
    // Vehicles selects a model, never an individual On Site slot. Use the
    // Shop's spare-first quote even when the station has disabled delivery.
    return station_action_with_sale(frame.spawn_model, EquipmentKind::vehicle, UINT32_MAX, pos, size,
        [&](uint64_t bounds) {
            if (frame.no_spare && enabled) {
                native(id, "NO SPARE VEHICLE", font, flags, pos, bounds, 0, detail, style, options,
                       "Return one or buy another in the Shop.");
                return false;
            }
            return native(id, caption, font, flags, pos, bounds, enabled, detail, style, options, reason);
        });
}

bool station_despawn_button(const char* id, const char* caption, int font, int flags, uint64_t pos,
                            uint64_t size, int enabled, uintptr_t detail, int style,
                            uint16_t options, const char* reason) {
    const auto native = reinterpret_cast<NativeStationAction>(original_despawn_button);
    if (frame.board && !native_shop_open() && frame.site_vehicle &&
        native_machines::loadout_machine(frame.site, frame.selected_slot)) {
        native(id, "SITE OWNED", font, flags, pos, size, 0, detail, style, options,
               "This equipment belongs to the site's ore load-out.");
        return false;
    }
    // Keep the native owner name, including the disconnected-player label.
    // A sale in multiplayer is a depot transaction after the network return.
    if (frame.board && !native_shop_open() && multiplayer_station(frame.site)) {
        if (frame.site_vehicle || frame.selected_slot == UINT32_MAX ||
            !can_return_machine(frame.site, native_machines::local_player(frame.site), frame.selected_slot)) {
            native(id, "OWNER ONLY", font, flags, pos, size, 0, detail, style, options,
                   "Only the owner can despawn or sell this equipment.");
            return false;
        }
        if (!enabled) return native(id, caption, font, flags, pos, size, 0, detail, style, options, reason);
    }
    auto model = frame.board && !native_shop_open() && ownership_active(frame.site) ?
        selected_station_equipment() : std::string_view{};
    const auto kind = station_equipment_kind(model);
    const auto slot = kind == EquipmentKind::vehicle ? frame.selected_slot : UINT32_MAX;
    if ((!model.empty() && !owns_vehicle(frame.site, model)) ||
        (kind == EquipmentKind::vehicle && (frame.site_vehicle || slot == UINT32_MAX))) model = {};
    if (multiplayer_station(frame.site) && kind != EquipmentKind::vehicle) model = {};
    const auto pressed = station_action_with_sale(model, kind, slot, pos, size, [&](uint64_t bounds) {
        return native(id, caption, font, flags, pos, bounds, enabled, detail, style, options, reason);
    });
    if (!frame.sale_confirmed || !station_sale || !station_sale->quote.network_return) return pressed;
    // Return true to let Dirt Town construct the same order as Despawn.
    frame.sale_confirmed = false;
    const auto sale = std::exchange(station_sale, std::nullopt);
    try {
        if (price_still_current(sale->offer, latest_offers()) &&
            request_vehicle_sale(frame.site, sale->offer, sale->quote, sale->slot)) return true;
    } catch (const std::exception& e) {
        framework::log(LogLevel::error, "shop", "Could not request vehicle return: %s", e.what());
    }
    loader->Toast("Equipment or price changed. Review the sale again.");
    return false;
}

bool checkout_button(const char* id, const char* label, const char* confirm_label, bool confirming,
                     bool enabled, ImFont& bold, float s, ImVec2& position, float width) {
    const station_ui::BoxedTab tab{bold, s, 0.f, true};
    width = std::min(width, 172 * s);
    const float height = std::max({27 * s, tab.minimum_height(label, width),
                                  tab.minimum_height(confirm_label, width)});
    const Rect button{position, {position.x + width, position.y + height}};
    position.y += height + 6 * s;
    return tab.draw(id, confirming ? confirm_label : label, button, confirming, enabled);
}

bool draw_sale(const EquipmentOffer& item, const SaleQuote& sale, ImFont& body, ImFont& bold, float s, ImVec2& a, float width) {
    const auto reason = sale_block_reason(sale.status);
    if (reason || (confirming_sale && !(*confirming_sale == sale))) confirming_sale.reset();
    if (checkout_button("##sell", sell_caption(item.kind), "Confirm sale", confirming_sale.has_value(), !reason, bold, s, a, width)) {
        if (!confirming_sale) {
            confirming_purchase = false;
            purchase_message = nullptr;
            confirming_sale = sale;
        } else {
            confirming_sale.reset();
            complete_sale(item, sale);
            return true;
        }
    }
    const auto confirmation = sale_description(item, sale, offers);
    const auto text = reason ? reason : (confirming_sale || !sale.tools.empty()) ? confirmation.c_str() : nullptr;
    if (text) ImGui::GetWindowDrawList()->AddText(&body, 12 * s, a, muted, text, nullptr, width);
    a.y += std::max(28 * s, text ? framework::gui::text_size(body, 12 * s, text, width).y : 0.f) + 6 * s;
    return false;
}

void draw_left(const ShopSection& section, ImFont* body, ImFont* bold, float s, float right) {
    auto a = frame.paper.min;
    auto b = frame.paper.max;
    b.x = right;
    if (b.x <= a.x + 50 * s || b.y <= a.y) return;
    const station_ui::Overlay paper("##paid_vehicles_quote", {a, b});
    if (!paper) return;
    auto& dl = *ImGui::GetWindowDrawList();
    dl.AddRectFilled(a, b, IM_COL32(243, 239, 226, 255));
    dl.AddRect(a, b, rule);
    dl.PushClipRect(a, b, true);
    a.x += 16 * s;
    a.y += 14 * s;
    dl.AddText(bold, 10 * s, a, muted, section.heading);
    a.y += 15 * s;
    dl.AddLine(a, {b.x - 16 * s, a.y}, rule, s);
    a.y += 16 * s;
    auto item = std::find_if(offers.begin(), offers.end(),
        [&](const EquipmentOffer& offer) {
            return offer.kind == section.kind && offer.id == selected && shop_offer_visible(offer);
        });
    if (item == offers.end()) {
        dl.AddText(body, 13 * s, a, ink, "Select an item to view its quote.", nullptr, b.x - a.x - 16 * s);
    } else {
        dl.AddText(bold, 17 * s, a, ink, item->name.c_str(), nullptr, b.x - a.x - 16 * s);
        a.y += 41 * s;
        const auto units = owned_units(frame.site, item->id);
        const bool selling = units != 0;
        const bool vehicle = item->kind == EquipmentKind::vehicle;
        const int percentage = vehicle_resale_percentage(frame.site);
        const auto sale = selling ? equipment_sale_quote(frame.site, item->id, item->price, UINT32_MAX, offers) : SaleQuote{};
        const auto quote = selling ? "Resale value (" + std::to_string(percentage) + "%)   " +
                                        resale_total(sale.status == EquipmentSaleResult::ready ? sale.cents :
                                                     vehicle_sale_cents(item->price, percentage))
                                   : "Quoted price   " + format_shop_price(item->price);
        const float width = b.x - a.x - 16 * s;
        dl.AddText(body, 14 * s, a, ink, quote.c_str(), nullptr, selling ? width : 0.f);
        a.y += 24 * s;
        if (selling) a.y += std::max(0.f, framework::gui::text_size(*body, 14 * s, quote.c_str(), width).y - 14 * s);
        if (!selling) confirming_sale.reset();
        if (selling && !vehicle) confirming_purchase = false;
        if (!item->dispatchable) {
            const char* notice = "This item is unavailable to dispatch in this game build.";
            dl.AddText(body, 12 * s, a, muted, notice, nullptr, width);
            a.y += framework::gui::text_size(*body, 12 * s, notice, width).y + 8 * s;
        }
        if (!ownership_active(frame.site)) {
            dl.AddText(body, 12 * s, a, muted, "Purchase preview. Equipment ownership is unavailable.",
                       nullptr, width);
        } else if ((!selling || !draw_sale(*item, sale, *body, *bold, s, a, width)) &&
                   (!selling || (vehicle && item->dispatchable))) {
            if (selling) {
                const auto deployed = deployed_units(frame.site, item->id);
                auto summary = "Owned   " + std::to_string(units);
                if (deployed) summary += "     Yours on site   " + std::to_string(*deployed);
                dl.AddText(body, 14 * s, a, ink, summary.c_str(), nullptr, width);
                a.y += framework::gui::text_size(*body, 14 * s, summary.c_str(), width).y + 9 * s;
                const auto price = "Unit price   " + format_shop_price(item->price);
                dl.AddText(body, 14 * s, a, ink, price.c_str(), nullptr, width);
                a.y += framework::gui::text_size(*body, 14 * s, price.c_str(), width).y + 9 * s;
            }
            const auto funds = vehicle_balance(frame.site);
            const bool affordable = funds && can_afford_vehicle(*funds, item->price);
            const bool full = units >= max_vehicle_units;
            const bool needs_save = item->price > 0 && fleet_needs_checkpoint(frame.site);
            if (needs_save) confirming_purchase = false;
            if (checkout_button("##buy", selling ? "Buy another" : section.buy, "Confirm purchase",
                                confirming_purchase, affordable && !full && !needs_save, *bold, s, a, width)) {
                if (!confirming_purchase) {
                    confirming_sale.reset();
                    purchase_message = nullptr;
                    confirming_purchase = true;
                } else if (!price_still_current(*item, latest_offers())) {
                    confirming_purchase = false;
                    loader->Toast("Quote updated. Review the current price.");
                } else {
                    switch (buy_vehicle(frame.site, item->id, item->price)) {
                    case PurchaseResult::bought:
                        loader->Toast("Purchase complete.");
                        break;
                    case PurchaseResult::owned: break;
                    case PurchaseResult::insufficient_funds: purchase_message = "Insufficient funds."; break;
                    case PurchaseResult::unavailable: purchase_message = "Purchase unavailable."; break;
                    }
                    confirming_purchase = false;
                }
            }
            const auto text = needs_save ? (sale.status == EquipmentSaleResult::checkpoint_required ? nullptr : checkpoint_notice) :
                full ? "You own the maximum of 20 vehicles of this model." :
                purchase_message ? purchase_message : !affordable ? "Insufficient funds." :
                confirming_purchase ? "Buy one copy at the quoted price." : nullptr;
            if (text) dl.AddText(body, 12 * s, a, muted, text, nullptr, b.x - a.x - 16 * s);
        }
    }
    dl.PopClipRect();
}

void draw_offers(EquipmentKind kind, ImFont* bold, float s, Rect area) {
    std::vector<const EquipmentOffer*> shown;
    for (const auto& offer : offers)
        if (offer.kind == kind && (active_category == 0 || offer.category == categories[active_category].key) &&
            shop_offer_visible(offer))
            shown.push_back(&offer);

    ImGui::SetCursorScreenPos(area.min);
    if (reset_scroll) ImGui::SetNextWindowScroll({0, 0});
    reset_scroll = false;
    const bool visible = ImGui::BeginChild("##equipment", {area.max.x - area.min.x, area.max.y - area.min.y},
                                          ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    if (visible) {
        auto& dl = *ImGui::GetWindowDrawList();
        const auto start = ImGui::GetCursorScreenPos();
        if (shown.empty()) {
            dl.AddText(bold, 13 * s, start, muted, "No items available.");
        } else {
            const float gap = 12 * s;
            const float width = ImGui::GetContentRegionAvail().x;
            const int cols = std::clamp(static_cast<int>((width + gap) / (160 * s)), 1, 4);
            const float card_width = (width - (cols - 1) * gap) / cols;
            const float image_height = std::min(card_width * .53f, 126 * s);
            const float card_height = image_height + 30 * s;
            const station_ui::EquipmentCard card{*bold, s};
            for (size_t i = 0; i < shown.size(); ++i) {
                const auto& offer = *shown[i];
                const ImVec2 a{start.x + (i % cols) * (card_width + gap),
                               start.y + (i / cols) * (card_height + gap)};
                const ImVec2 b{a.x + card_width, a.y + card_height};
                const auto state = card.interact(offer.id.c_str(), {a, b});
                if (state.activated && selected != offer.id) select_offer(offer.id);
                if (!ImGui::IsItemVisible()) continue;
                const auto units = owned_units(frame.site, offer.id);
                const auto price = !offer.dispatchable ? "Unavailable" : !units ? format_shop_price(offer.price) :
                    offer.kind == EquipmentKind::vehicle ? "Owned " + std::to_string(units) : "Owned";
                card.paint({a, b}, image_height, offer.name.c_str(), price.c_str(), state, selected == offer.id,
                    [&](ImDrawList& draw, Rect image, float rounding, ImDrawFlags corners) {
                        thumbnail(frame.ui, &draw, offer.id.c_str(), pack(image.min), pack(image.max), rounding, corners);
                    });
            }
        }
    }
    ImGui::EndChild();
}

float draw_categories(EquipmentKind kind, const station_ui::Tabs& tabs, float left, float right, float y) {
    if (kind != EquipmentKind::vehicle) return y;
    struct FilterTab { size_t category; ImVec2 caption; Rect bounds; station_ui::Tabs::State state; };
    FilterTab filters[std::size(categories)]{};
    size_t count = 0;
    const float s = tabs.scale;
    const float first_caption_x = left + 5 * s;
    ImVec2 caption{first_caption_x, y + 3 * s};
    for (size_t i = 0; i < std::size(categories); ++i) {
        const auto& category = categories[i];
        if (i && std::none_of(offers.begin(), offers.end(),
                [&](const EquipmentOffer& offer) { return offer.kind == kind && offer.category == category.key; })) continue;
        auto bounds = tabs.bounds(caption, category.label);
        if (bounds.max.x > right && caption.x > first_caption_x) {
            caption = {first_caption_x, caption.y + 25 * s};
            bounds = tabs.bounds(caption, category.label);
        }
        bounds.max.x = std::min(bounds.max.x, right);
        const auto state = tabs.interact(category.label, bounds);
        filters[count++] = {i, caption, bounds, state};
        if (state.activated && active_category != i) {
            active_category = i;
            select_offer({});
            reset_scroll = true;
        }
        caption.x = tabs.after(caption, category.label);
    }
    const float bottom = caption.y + 25 * s;
    auto& dl = *ImGui::GetWindowDrawList();
    dl.PushClipRect({left, y}, {right, bottom}, true);
    for (size_t i = 0; i < count; ++i) {
        const auto& filter = filters[i];
        tabs.paint(categories[filter.category].label, filter.caption, filter.bounds, filter.state,
                   active_category == filter.category, station_ui::shop_tab_palette);
    }
    dl.PopClipRect();
    return bottom;
}

void draw_extra_tabs(const station_ui::Tabs& tabs, ImVec2 first, bool paid) {
    struct ExtraTab { const ShopSection* section; ImVec2 position; Rect bounds; };
    ExtraTab extra_tabs[std::size(sections)]{};
    size_t count = 0;
    auto tab = first;
    for (const auto& section : sections) {
        if (section.kind != EquipmentKind::vehicle &&
            (!paid || (section.kind == EquipmentKind::attachment && frame.has_attachments_tab))) continue;
        const auto bounds = tabs.bounds(tab, section.tab);
        if (bounds.max.x >= frame.footer.x - 10 * tabs.scale) {
            if (active == section.kind) active = EquipmentKind::none;
            break;
        }
        extra_tabs[count++] = {&section, tab, bounds};
        tab.x = tabs.after(tab, section.tab);
    }
    if (!count) return;
    const station_ui::Overlay strip("##paid_vehicles_tabs", {extra_tabs[0].bounds.min, extra_tabs[count - 1].bounds.max});
    if (!strip) return;
    station_ui::Tabs::State states[std::size(sections)]{};
    for (size_t i = 0; i < count; ++i) {
        const auto& extra = extra_tabs[i];
        states[i] = tabs.interact(extra.section->tab, extra.bounds);
        if (states[i].activated) active = extra.section->kind;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto& extra = extra_tabs[i];
        tabs.paint(extra.section->tab, extra.position, extra.bounds, states[i],
                   current_section() == extra.section->kind, station_ui::shop_tab_palette);
    }
}

void render_shop() {
    const auto gui = framework::gui::capture(*loader);
    const framework::gui::FrameScope gui_frame(gui);
    if (!gui_frame || !gui.font_regular || !gui.font_bold) return;
    auto* bold = static_cast<ImFont*>(gui.font_bold);
    auto* body = static_cast<ImFont*>(gui.font_regular);
    const float s = station_scale(gui);
    const float caption_size = measure_caption ? unpack(measure_caption(1, frame.last_tab_label, 0)).y : 0.f;
    const station_ui::Tabs tabs{*bold, s, measure_caption ? &tab_width : nullptr, caption_size};
    const ImVec2 first_extra{tabs.after(frame.last_tab, frame.last_tab_label), frame.last_tab.y};
    draw_extra_tabs(tabs, first_extra, ownership_active(frame.site));

    const auto kind = current_section();
    if (kind == EquipmentKind::none) {
        displayed = EquipmentKind::none;
        return;
    }
    const bool switched_section = displayed != kind;
    const auto& prices = switched_section ? refresh_price_catalog(frame.site) : current_price_catalog(frame.site);
    if (switched_section || displayed_revision != prices.revision) {
        StationCatalog station{};
        read_station(&station);
        offers = shop_offers(station, stock_rows, prices, &station_equipment_dispatchable);
        displayed_revision = prices.revision;
        displayed = kind;
        const bool has_selection = std::any_of(offers.begin(), offers.end(), [&](const EquipmentOffer& offer) {
            return offer.kind == kind && offer.id == selected && shop_offer_visible(offer);
        });
        confirming_purchase = false;
        confirming_sale.reset();
        purchase_message = nullptr;
        if (switched_section) {
            active_category = 0;
            reset_scroll = true;
        }
        if (switched_section || !has_selection) select_offer({});
    }
    const float left = frame.first_tab.x;
    const float right = frame.footer.x - 22 * s;
    const float bottom = frame.footer.y - 15 * s;
    const float top = first_extra.y + 22 * s;
    if (right <= left + 60 * s || bottom <= top + 55 * s) return;

    // Cover only the stock active-category indicator in the native tab strip.
    if (active != EquipmentKind::none)
        ImGui::GetForegroundDrawList()->AddRectFilled({left - 3 * s, first_extra.y + 14 * s},
            {first_extra.x - 5 * s, first_extra.y + 17 * s}, sheet);

    const Rect body_bounds{{left - 6 * s, top - 3 * s}, {right + 8 * s, bottom + 3 * s}};
    {
        const station_ui::Overlay grid("##paid_vehicles_grid", body_bounds);
        if (grid) {
            auto& dl = *ImGui::GetWindowDrawList();
            dl.AddRectFilled(body_bounds.min, body_bounds.max, sheet);
            const float y = draw_categories(kind, tabs, left, right, top);
            dl.AddLine({left, y}, {right, y}, rule, s);
            if (y + 9 * s < bottom)
                draw_offers(kind, bold, s, {{left, y + 9 * s}, {right, bottom}});
        }
    }
    if (frame.has_paper) {
        const auto section = std::find_if(std::begin(sections), std::end(sections),
            [kind](const ShopSection& section) { return section.kind == kind; });
        draw_left(*section, body, bold, s, left - 24 * s);
    }
}

}  // namespace

bool initialize_vehicle_shop(const MLApi& api, ReadStationCatalog read_catalog, size_t stock_count) {
    loader = &api;
    read_station = read_catalog;
    stock_rows = stock_count;
    constexpr unsigned char image_prologue[]{0x57,0x56,0x53,0x48,0x81,0xec,0x10,0x01,0x00,0x00,0x4c,0x89,0x8c,0x24,0x48,0x01,0x00,0x00};
    constexpr unsigned char measure_prologue[]{0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x89, 0xD3, 0x89, 0xCA};
    constexpr uint32_t image_rva = 0x134D8F0;
    constexpr uint32_t measure_rva = 0x133C350;
    constexpr uint32_t station_slot_rva = 0xD57500;
    constexpr uint8_t station_slot_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53};
    if (std::memcmp(api.game + image_rva, image_prologue, sizeof image_prologue) != 0 ||
        std::memcmp(api.game + measure_rva, measure_prologue, sizeof measure_prologue) != 0) {
        framework::log(LogLevel::error, "shop", "Native thumbnail or Station typography entry point changed");
        return false;
    }
    thumbnail = reinterpret_cast<NativeThumbnail>(api.game + image_rva);
    measure_caption = reinterpret_cast<NativeMeasure>(api.game + measure_rva);
    if (std::memcmp(api.game + station_slot_rva, station_slot_prologue, sizeof station_slot_prologue) == 0)
        station_slot = reinterpret_cast<NativeStationSlot>(api.game + station_slot_rva);
    ready = api.HookCall(mod_id, 0x1370F65, 0x133C3B0, reinterpret_cast<void*>(&tab_text), &original_text) &&
            api.HookCall(mod_id, 0x136E7F4, 0x18A34E0, reinterpret_cast<void*>(&footer_rect), &original_footer) &&
            api.HookCall(mod_id, 0x136EBEF, 0x18A3650, reinterpret_cast<void*>(&paper_rect), &original_paper) &&
            api.HookCall(mod_id, 0x1370E47, 0x13BE2D0, reinterpret_cast<void*>(&translate_tab), &original_translate_tab) &&
            api.HookCall(mod_id, 0x1370EE0, 0x137A7B0, reinterpret_cast<void*>(&native_tab), &original_tab) &&
            api.HookCall(mod_id, 0x1370C53, 0x13411B0, reinterpret_cast<void*>(&native_card_category), &original_card_category) &&
            api.HookCall(mod_id, 0x136E20C, 0x19CFFB8, reinterpret_cast<void*>(&native_offer_match), &original_offer_match);
    if (ready)
        framework::log(LogLevel::info, "shop", "Shop hooks installed (%zu stock catalog rows)", stock_rows);
    else framework::log(LogLevel::error, "shop", "Shop unavailable: a required hook was rejected");
    if (ready && (!station_slot ||
        !api.HookCall(mod_id, 0x136FA65, 0x1360780, reinterpret_cast<void*>(&station_details), &original_details) ||
        !api.HookCall(mod_id, 0x1361158, 0x133ECA0, reinterpret_cast<void*>(&station_despawn_button), &original_despawn_button)))
        framework::log(LogLevel::error, "shop", "Forward Station equipment sale hooks unavailable");
    if (ready && (!api.HookCall(mod_id, 0x1371797, 0x13494A0, reinterpret_cast<void*>(&station_return_help), &original_return_help) ||
        !api.HookCall(mod_id, 0x1361EAC, 0x1341260, reinterpret_cast<void*>(&station_away_help), &original_away_help)))
        framework::log(LogLevel::warning, "shop", "Native station return hints unavailable");
    if (ready && (!api.HookCall(mod_id, 0x1362913, 0x13417D0, reinterpret_cast<void*>(&count_for_spawn), &original_count) ||
        !api.HookCall(mod_id, 0x13638A6, 0x133ECA0, reinterpret_cast<void*>(&station_spawn_button), &original_spawn_button)))
        framework::log(LogLevel::error, "shop", "Spawn button preview unavailable");
    if (ready) {
        const bool first = api.HookCall(mod_id, 0x1371323, image_rva, reinterpret_cast<void*>(&station_card_image<0>), &original_card_images[0]);
        const bool second = api.HookCall(mod_id, 0x13731DA, image_rva, reinterpret_cast<void*>(&station_card_image<1>), &original_card_images[1]);
        if (!first || !second) framework::log(LogLevel::error, "shop", "Vehicle ownership badge hook unavailable");
    }
    return ready;
}

void begin_vehicle_shop(uintptr_t ui, uintptr_t site, uintptr_t board) {
    if (!ready) return;
    frame = {ui, site, board};
    if (site != last_site) active = displayed = EquipmentKind::none;
    last_site = site;
}

int end_vehicle_shop(int native_result) {
    if (!frame.has_sale_action || native_shop_open()) {
        station_sale.reset();
        station_sale_error = nullptr;
    }
    if (frame.sale_confirmed && station_sale) {
        const auto sale = std::exchange(station_sale, std::nullopt);
        try {
            complete_sale(sale->offer, sale->quote, sale->slot);
        } catch (const std::exception& e) {
            framework::log(LogLevel::error, "shop", "Unable to complete Station sale: %s", e.what());
        }
    }
    if (native_shop_open() && frame.tabs && frame.has_footer) {
        try {
            render_shop();
        } catch (const std::exception& e) {
            active = displayed = EquipmentKind::none;
            framework::log(LogLevel::error, "shop", "Unable to draw the Shop: %s", e.what());
        }
    } else if (!native_shop_open()) {
        active = displayed = EquipmentKind::none;
    }
    frame = {};
    return native_result;
}
