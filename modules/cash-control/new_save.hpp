#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct MLApi;

namespace cash_control {

struct SaveCash {
    std::string wallet_id;
    double starting_cash = 0;

    bool isolated() const { return !wallet_id.empty(); }
};

inline constexpr std::string_view save_cash_prefix = "cash_control:";
std::string encode_save_cash(const SaveCash& cash);
SaveCash decode_save_cash(std::string_view record);

void enable_new_save_settings();
std::optional<SaveCash> take_new_save_cash();

} // namespace cash_control
