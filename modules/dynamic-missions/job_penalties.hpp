#pragma once

#include "../land-ownership/package/land_ownership/land_ownership_api.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace dynamic_missions {

struct JobPenaltyRates {
    double base = 25.0;
    double tenfold_volume = 4.0;
    double maximum = 100'000.0;
};

struct JobPenaltySetting {
    const char* key;
    const char* label;
    const char* help;
    double JobPenaltyRates::*value;
    double minimum;
    double maximum;
};

inline constexpr double job_penalty_limit = 100'000.0;
inline constexpr int max_mission_cash_penalty = 100'000;

struct MissionCashPenalties {
    std::optional<int> violation_base;
    int abandon = 0;
    std::optional<double> tenfold_volume;
    std::optional<double> maximum;
};

inline bool valid_mission_cash_penalty(int64_t amount) {
    return amount >= 0 && amount <= max_mission_cash_penalty;
}
inline constexpr std::array job_penalty_settings{
    JobPenaltySetting{"base", "Base fine ($)",
                      "Fine for a small violation at submission. Set to 0 to waive the map's default cash fine.",
                      &JobPenaltyRates::base, 0, job_penalty_limit},
    JobPenaltySetting{"tenfold_volume_m3", "Volume for 10× fine (m³)",
                      "Additional volume that multiplies the fine by ten after the first cubic metre above the allowance.",
                      &JobPenaltyRates::tenfold_volume, 0.01, 10'000},
    JobPenaltySetting{"maximum", "Maximum penalty ($)",
                      "Maximum charge per job. Set to 0 to waive the cash fine wherever this cap applies.",
                      &JobPenaltyRates::maximum, 0, job_penalty_limit},
};

struct MissionPenaltySetting {
    const JobPenaltySetting& rate;
    std::optional<double> MissionCashPenalties::*value;
};

inline constexpr std::array mission_penalty_settings{
    MissionPenaltySetting{job_penalty_settings[1], &MissionCashPenalties::tenfold_volume},
    MissionPenaltySetting{job_penalty_settings[2], &MissionCashPenalties::maximum},
};

inline JobPenaltyRates submission_penalty_rates(JobPenaltyRates rates, const MissionCashPenalties& penalties) {
    if (penalties.violation_base) rates.base = *penalties.violation_base;
    for (const auto& field : mission_penalty_settings) {
        if (const auto amount = penalties.*field.value) rates.*field.rate.value = *amount;
    }
    return rates;
}

inline bool valid_job_penalty_rate(double value, const JobPenaltySetting& setting) {
    return std::isfinite(value) && value >= setting.minimum && value <= setting.maximum;
}

inline std::string_view trim_penalty_setting(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

inline std::optional<double> parse_job_penalty_setting(std::string_view text, const JobPenaltySetting& setting) {
    text = trim_penalty_setting(text);
    if (text.empty()) return {};
    double value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !valid_job_penalty_rate(value, setting)) return {};
    return value;
}

inline std::optional<int> parse_mission_cash_penalty(std::string_view text) {
    text = trim_penalty_setting(text);
    if (text.empty()) return {};
    int value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !valid_mission_cash_penalty(value)) return {};
    return value;
}

using JobPenaltyText = std::array<char, 32>;

inline JobPenaltyText job_penalty_text(double value) {
    JobPenaltyText text{};
    const auto parsed = std::to_chars(text.data(), text.data() + text.size() - 1, value);
    if (parsed.ec != std::errc{}) text[0] = '\0';
    return text;
}

inline double job_penalty_base(const JobPenaltyRates& rates) {
    return (std::min)(std::round(rates.base), std::round(rates.maximum));
}

inline int64_t job_penalty_at_volume(double excess, const JobPenaltyRates& rates) {
    const double base = job_penalty_base(rates);
    if (base == 0) return 0;
    const double maximum = std::round(rates.maximum);
    const double growth = (std::max)(0.0, excess - 1.0) / rates.tenfold_volume;
    const double capped_growth = (std::min)(growth, std::log10(maximum / base));
    return static_cast<int64_t>(std::round(base * std::pow(10.0, capped_growth)));
}

inline int64_t price_job_penalty(const LO_JobRepair* repairs, uint32_t count, double volume_allowance, void* user) {
    const auto& rates = *static_cast<const JobPenaltyRates*>(user);
    if (!count || job_penalty_base(rates) == 0) return 0;
    struct Volumes { double remove = 0; double refill = 0; };
    std::map<int32_t, Volumes> volumes;
    for (uint32_t index = 0; index < count; ++index) {
        const auto& repair = repairs[index];
        auto& parcel = volumes[repair.parcel];
        parcel.remove += repair.remove_m3;
        parcel.refill += repair.refill_m3;
    }
    double excess = 0;
    for (const auto& [parcel, volume] : volumes) {
        excess += (std::max)(0.0, volume.remove - volume_allowance);
        excess += (std::max)(0.0, volume.refill - volume_allowance);
    }
    return job_penalty_at_volume(excess, rates);
}

}
