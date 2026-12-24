#include "shop_catalog.hpp"
#include <algorithm>
#include <iterator>
#include <map>

namespace {
struct BuiltIn {
    std::string_view id;
    const char* category;
    int default_price;
};
constexpr BuiltIn stock_equipment[] = {
    {"excavator", "excavator", 120000},
    {"large_loader", "loader", 75000},
    {"medium_loader", "loader", 52000},
    {"dozer", "dozer", 100000},
    {"compactor", "roller", 42000},
    {"hauler", "hauler", 85000},
    {"truck", "carrier", 28000},
    {"hooklift", "carrier", 48000},
    {"bandvagn", "carrier", 34000},
    {"dirtbike", "vehicle", 4500},
    {"snowmobile", "vehicle", 7000},
    {"feeder", "vehicle", 70000},
    {"excavator_bucket", "bucket", 4500},
    {"planing_bucket", "bucket", 3850},
    {"rock_bucket", "bucket", 4200},
    {"large_bucket", "bucket", 4500},
    {"bucket", "bucket", 3000},
    {"loader_rock_bucket", "bucket", 24000},
    {"loader_planing_bucket", "bucket", 9000},
    {"breaker", "attachment", 30000},
    {"rock_claw", "attachment", rock_claw_price},
    {"tiltrotator", "attachment", 45000},
    {"forks", "attachment", 5000},
    {"plow", "attachment", 3500},
    {"flipper", "attachment", 6500},
    {"jib", "attachment", 3500},
    {"flatrack", "attachment", 4500},
    {"tipper", "attachment", 9500},
    {"trailer", "trailer", tipping_trailer_price},
    {"bale_trailer", "trailer", 12500},
    {"wheeled_crusher", "trailer", wheeled_crusher_price},
    {"screener", "trailer", 80000},
};

int read_price(const Catalog& quotes, const std::string& key, int fallback) {
    auto it = quotes.prices.find(key);
    return it == quotes.prices.end() ? fallback : it->second;
}
}  // namespace

std::string format_shop_price(int64_t value, int cents) {
    auto digits = std::to_string(value);
    for (int pos = static_cast<int>(digits.size()) - 3; pos > 0; pos -= 3)
        digits.insert(pos, ",");
    if (cents) digits += (cents < 10 ? ".0" : ".") + std::to_string(cents);
    return "$" + digits;
}

EquipmentKind station_row_kind(uint16_t native_kind) {
    switch (native_kind) {
    case framework::station_vehicle_kind: return EquipmentKind::vehicle;
    case 0x001:
    case 0x101: return EquipmentKind::attachment;
    case 0x102: return EquipmentKind::trailer;
    default: return EquipmentKind::none;
    }
}

std::vector<EquipmentOffer> shop_offers(StationCatalog station, size_t stock_count, const Catalog& quotes,
                                       StationEquipmentAvailability equipment_available) {
    std::vector<EquipmentOffer> offers;
    if (!quotes.available || !station.rows || station.count > 4096) return offers;

    // The station only supplies an item ID. Keep the fields all packs agree on.
    struct Match {
        const Quote* first;
        bool same_price = true;
    };
    std::map<std::string_view, Match> by_item;
    for (const auto& q : quotes.entries) {
        auto [entry, inserted] = by_item.try_emplace(q.item, Match{&q});
        auto& match = entry->second;
        if (inserted || !match.first) continue;
        if (match.first->category != q.category) match.first = nullptr;
        else if (match.first->price != q.price) match.same_price = false;
    }

    for (size_t i = 0; i < station.count; ++i) {
        const auto& row = station.rows[i];
        const auto kind = station_row_kind(row.kind);
        if (kind == EquipmentKind::none || !row.name || !*row.name) continue;
        const char* label = row.label && *row.label ? row.label : row.name;
        const char* fallback_category = "vehicle";
        int fallback = 25000;
        if (kind == EquipmentKind::attachment) {
            fallback_category = "attachment";
            fallback = 5000;
        } else if (kind == EquipmentKind::trailer) {
            fallback_category = "trailer";
            fallback = tipping_trailer_price;
        }
        if (i < stock_count) {
            const auto v = std::find_if(std::begin(stock_equipment), std::end(stock_equipment), [&](const BuiltIn& entry) {
                return entry.id == row.name;
            });
            const bool known = v != std::end(stock_equipment);
            const char* category = known ? v->category : fallback_category;
            int baseline = known ? v->default_price : read_price(quotes, fallback_category, fallback);
            if (known && (v->id == "hauler" || v->id == "dozer" || v->id == "large_loader" || v->id == "truck"))
                baseline = read_price(quotes, v->category, baseline);
            const auto exact = quotes.prices.find("vanilla/" + std::string(row.name));
            const int price = quotes.equipment_prices.honor_external && exact != quotes.prices.end() ? exact->second :
                automatic_price(baseline, quotes.tuning);
            offers.push_back({row.name, label, category, price, kind, true});
            continue;
        }
        auto found = by_item.find(row.name);
        const Quote* quote = found != by_item.end() ? found->second.first : nullptr;
        // A shared item ID must not let a tool or vehicle price a trailer.
        const auto quote_kind = !quote ? EquipmentKind::none :
            quote->category == "trailer" ? EquipmentKind::trailer :
            (quote->category == "bucket" || quote->category == "attachment") ? EquipmentKind::attachment :
            EquipmentKind::vehicle;
        const bool matched = quote && quote_kind == kind;
        const int price = matched && found->second.same_price ? quote->price :
            automatic_price(read_price(quotes, fallback_category, fallback), quotes.tuning);
        offers.push_back({row.name, label, matched ? quote->category : fallback_category, price, kind});
    }
    for (auto& offer : offers) {
        if (const auto price = quotes.equipment_prices.price(offer.id)) offer.price = *price;
        if (equipment_available) offer.dispatchable = equipment_available(offer.id);
    }
    std::sort(offers.begin(), offers.end(), [](const EquipmentOffer& a, const EquipmentOffer& b) {
        return a.name != b.name ? a.name < b.name : a.id < b.id;
    });
    return offers;
}
