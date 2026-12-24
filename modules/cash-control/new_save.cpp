#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "new_save.hpp"
#include "linked_saves.hpp"
#include "framework/release_features.hpp"
#include "wallets.hpp"
#include "framework/gui/new_save_client.hpp"
#include "framework/native_site.hpp"
#include "framework/session_log.hpp"

#include <array>
#include <charconv>
#include <memory>
#include <stdexcept>


namespace cash_control {
namespace {
namespace panel = framework::gui::new_save;
constexpr char mod_id[] = "cash_control";
constexpr std::string_view record_version = "cash_control:1:";
constexpr std::string_view linked_record = "cash_control:2:run:";
constexpr size_t amount_capacity = 64;
bool section_ready;

std::optional<double> parse_amount(std::string_view text) {
    double amount = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, amount);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !valid_starting_cash(amount)) return {};
    return amount;
}

std::array<char, amount_capacity> format_amount(double amount) {
    std::array<char, amount_capacity> text{};
    const auto result = std::to_chars(text.data(), text.data() + text.size() - 1, amount);
    if (result.ec != std::errc{}) throw std::runtime_error("Could not format starting cash");
    return text;
}

struct CashDraft {
    int32_t isolated = 0;
    int32_t share_linked = 0;
    bool linked_map = false;
    const LSApi* linked_settings = nullptr;
    std::array<char, amount_capacity> amount{};
    bool used = false;
};

void* begin_cash(const wchar_t* site_file) {
    MapCash defaults;
    try {
        defaults = read_map_cash(cash_map_path(site_file, pricing_site::local_root()));
    } catch (const std::exception& error) {
        framework::log(framework::LogLevel::warning, "new save", "Could not read cash defaults: %s", error.what());
    }
    auto settings = std::make_unique<CashDraft>();
    settings->isolated = defaults.enabled;
    settings->amount = format_amount(defaults.starting_cash);
    if constexpr (framework::release_features::linked_maps) if (const auto* linked = linked_saves::api()) {
        if (linked->size >= sizeof(LSApi) && linked->new_save_linked) {
            settings->linked_settings = linked;
            settings->share_linked = 1;
        } else {
            LSEntry member{};
            settings->linked_map = linked->map_member(site_file, &member) == LS_OK;
            settings->share_linked = settings->linked_map;
        }
    }
    return settings.release();
}

int32_t draw_cash(void* draft, const DTNewSaveWidgets* ui) {
    auto& settings = *static_cast<CashDraft*>(draft);
    if constexpr (framework::release_features::linked_maps) {
        if (settings.linked_settings) settings.linked_map = settings.linked_settings->new_save_linked() != 0;
        if (settings.linked_map) ui->checkbox("Use the linked run's cash account", &settings.share_linked);
    }
    const bool active_share = framework::release_features::linked_maps && settings.linked_map && settings.share_linked;
    if (!active_share) ui->checkbox("Isolate this save's cash account", &settings.isolated);
    const auto flags = DT_NEW_SAVE_TEXT_NUMBER | (active_share || settings.isolated ? 0 : DT_NEW_SAVE_TEXT_DISABLED);
    ui->text_field("Starting Cash", settings.amount.data(), settings.amount.size(), flags);
    if (active_share) {
        ui->text("Starting cash applies only when the run opens its shared account.");
        if (parse_amount(settings.amount.data())) return 1;
        ui->text("Enter a starting amount of zero or more.");
        return 0;
    }
    if (!settings.isolated) return 1;
    if (parse_amount(settings.amount.data())) return 1;
    ui->text("Enter a starting amount of zero or more.");
    return 0;
}

constexpr DTNewSaveProvider cash_provider{
    DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), mod_id, "Cash Control", &begin_cash, &draw_cash,
    +[](void* draft) { delete static_cast<CashDraft*>(draft); }, nullptr, nullptr
};
} // namespace

SaveCash decode_save_cash(std::string_view record) {
    if (record.substr(0, linked_record.size()) == linked_record) {
        const auto run = record.substr(linked_record.size());
        if (valid_wallet_id(run)) return {std::string(run), 0, true};
        throw std::runtime_error("Invalid cash account");
    }
    if (record.substr(0, record_version.size()) != record_version)
        throw std::runtime_error("Unsupported save cash settings");
    record.remove_prefix(record_version.size());
    if (record == "global") return {};
    if (record.size() > 33 && record[32] == ':' && valid_wallet_id(record.substr(0, 32))) {
        if (const auto amount = parse_amount(record.substr(33))) return {std::string(record.substr(0, 32)), *amount, false, true};
    }
    throw std::runtime_error("Invalid save cash settings");
}

void enable_new_save_settings() { section_ready = true; }

std::optional<SaveCash> take_new_save_cash() {
    auto* settings = static_cast<CashDraft*>(panel::launch_settings(mod_id));
    if (!settings || settings->used) return {};
    settings->used = true;
    if (framework::release_features::linked_maps && settings->linked_map && settings->share_linked) {
        if (const auto amount = parse_amount(settings->amount.data())) return SaveCash{{}, *amount, true};
        return {};
    }
    if (!settings->isolated) return SaveCash{};
    if (const auto amount = parse_amount(settings->amount.data()))
        return SaveCash{{}, *amount, false, true};
    return {};
}
} // namespace cash_control

extern "C" __declspec(dllexport) void DTRegisterNewSaveSettings(const DTNewSaveRuntime* runtime) {
    if (cash_control::section_ready)
        framework::gui::new_save::register_section(runtime, cash_control::cash_provider, 100);
}
