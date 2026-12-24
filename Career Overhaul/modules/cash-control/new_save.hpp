#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct MLApi;

namespace cash_control {

struct SaveCash {
    std::string wallet_id; // Only pre-manager checkpoint references carry an ID.
    double starting_cash = 0;
    bool linked = false;
    bool isolated = false;
};

inline constexpr std::string_view save_cash_prefix = "cash_control:";
inline bool valid_wallet_id(std::string_view id) {
    return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos;
}
SaveCash decode_save_cash(std::string_view record);

void enable_new_save_settings();
std::optional<SaveCash> take_new_save_cash();

} // namespace cash_control
