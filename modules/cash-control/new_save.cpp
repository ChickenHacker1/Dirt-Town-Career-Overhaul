#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>

#include "new_save.hpp"
#include "wallets.hpp"
#include "framework/gui/new_save_client.hpp"
#include "framework/native_site.hpp"
#include "framework/session_log.hpp"

#include <array>
#include <charconv>
#include <memory>
#include <stdexcept>

#pragma comment(lib, "Ole32.lib")

namespace cash_control {
namespace {
namespace panel = framework::gui::new_save;
constexpr char mod_id[] = "cash_control";
constexpr std::string_view record_version = "cash_control:1:";
constexpr size_t amount_capacity = 64;
bool section_ready;

bool valid_wallet_id(std::string_view id) {
    return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos;
}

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

std::string new_wallet_id() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("Could not assign a cash account ID");
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    id.reserve(2 * sizeof(guid));
    const auto* bytes = reinterpret_cast<const unsigned char*>(&guid);
    for (size_t i = 0; i < sizeof(guid); ++i) {
        id.push_back(hex[bytes[i] >> 4]);
        id.push_back(hex[bytes[i] & 15]);
    }
    return id;
}

struct CashDraft {
    int32_t isolated = 0;
    std::array<char, amount_capacity> amount{};
    std::string wallet_id;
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
    try {
        settings->wallet_id = new_wallet_id();
    } catch (const std::exception& error) {
        framework::log(framework::LogLevel::error, "new save", "%s", error.what());
    }
    return settings.release();
}

int32_t draw_cash(void* draft, const DTNewSaveWidgets* ui) {
    auto& settings = *static_cast<CashDraft*>(draft);
    ui->checkbox("Isolate this save's cash account", &settings.isolated);
    const auto flags = DT_NEW_SAVE_TEXT_NUMBER | (settings.isolated ? 0 : DT_NEW_SAVE_TEXT_DISABLED);
    ui->text_field("Starting Cash", settings.amount.data(), settings.amount.size(), flags);
    if (!settings.isolated) return 1;
    if (settings.wallet_id.empty()) {
        ui->text("Could not prepare the cash account. Cancel and choose New again.");
        return 0;
    }
    if (parse_amount(settings.amount.data())) return 1;
    ui->text("Enter a starting amount of zero or more.");
    return 0;
}

constexpr DTNewSaveProvider cash_provider{
    DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), mod_id, "Cash Control", &begin_cash, &draw_cash,
    +[](void* draft) { delete static_cast<CashDraft*>(draft); }, nullptr, nullptr
};
} // namespace

std::string encode_save_cash(const SaveCash& cash) {
    if (!cash.isolated()) return std::string(record_version) + "global";
    if (!valid_wallet_id(cash.wallet_id) || !valid_starting_cash(cash.starting_cash))
        throw std::runtime_error("Invalid save cash account");
    return std::string(record_version) + cash.wallet_id + ':' + format_amount(cash.starting_cash).data();
}

SaveCash decode_save_cash(std::string_view record) {
    if (record.substr(0, record_version.size()) != record_version)
        throw std::runtime_error("Unsupported save cash settings");
    record.remove_prefix(record_version.size());
    if (record == "global") return {};
    if (record.size() > 33 && record[32] == ':' && valid_wallet_id(record.substr(0, 32))) {
        if (const auto amount = parse_amount(record.substr(33))) return {std::string(record.substr(0, 32)), *amount};
    }
    throw std::runtime_error("Invalid save cash settings");
}

void enable_new_save_settings() { section_ready = true; }

std::optional<SaveCash> take_new_save_cash() {
    auto* settings = static_cast<CashDraft*>(panel::launch_settings(mod_id));
    if (!settings || settings->used) return {};
    settings->used = true;
    if (!settings->isolated) return SaveCash{};
    if (const auto amount = parse_amount(settings->amount.data()); amount && !settings->wallet_id.empty())
        return SaveCash{std::move(settings->wallet_id), *amount};
    return {};
}
} // namespace cash_control

extern "C" __declspec(dllexport) void DTRegisterNewSaveSettings(const DTNewSaveRuntime* runtime) {
    if (cash_control::section_ready)
        framework::gui::new_save::register_section(runtime, cash_control::cash_provider, 100);
}
