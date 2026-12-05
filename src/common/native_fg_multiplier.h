#pragma once

#include <string_view>

namespace edvr {
// Synthetic phases use one bit each in the native output's uint32_t phase mask.
constexpr unsigned kNativeFgMaxMultiplier = 32;
// Temporary menu/Auto ceiling from the current UI-recomposition GPU witness.
// Parsing explicit settings retains the wider native/driver-supported range.
constexpr unsigned kNativeFgVerifiedUiMultiplier = 3;
constexpr bool nativeFgVerifiedUiMultiplier(unsigned multiplier) noexcept {
    return multiplier >= 2 && multiplier <= kNativeFgVerifiedUiMultiplier;
}
// Fixed native VR modes represent the native endpoint plus its intermediate
// frames. The NGX runtime must support at least multiplier minus one
// generated frames for the requested mode.
constexpr bool nativeFgFixedMultiplier(unsigned multiplier) noexcept {
    return multiplier >= 2 && multiplier <= kNativeFgMaxMultiplier;
}

struct NativeFgSelection {
    bool automatic = false;
    unsigned multiplier = 0;

    constexpr bool enabled() const noexcept { return automatic || nativeFgFixedMultiplier(multiplier); }
};

namespace native_fg_detail {
constexpr bool equalSetting(std::string_view value, std::string_view lower) noexcept {
    if (value.size() != lower.size()) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if ((ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch) != lower[i]) return false;
    }
    return true;
}
}

// A saved selection, independent of current cadence, backend availability,
// or temporary suspension. Unknown values keep native presentation.
constexpr NativeFgSelection nativeFgSelection(std::string_view value) noexcept {
    if (native_fg_detail::equalSetting(value, "auto")) return {true, 0};
    if (value.size() < 2 || (value.back() != 'x' && value.back() != 'X')) return {};
    unsigned multiplier = 0;
    for (std::size_t i = 0; i + 1 < value.size(); ++i) {
        if (value[i] < '0' || value[i] > '9') return {};
        const unsigned digit = unsigned(value[i] - '0');
        if (multiplier > (kNativeFgMaxMultiplier - digit) / 10) return {};
        multiplier = multiplier * 10 + digit;
    }
    if (nativeFgFixedMultiplier(multiplier)) return {false, multiplier};
    return {};
}
// A zero maximum means the session has not reported its capability yet.
// Only Off is selectable until the session reports support.
constexpr bool nativeFgOptionEnabled(std::string_view value, unsigned maximum) noexcept {
    if (native_fg_detail::equalSetting(value, "off")) return true;
    const auto selection = nativeFgSelection(value);
    if (!selection.enabled()) return false;
    const unsigned limit = maximum < kNativeFgMaxMultiplier ? maximum : kNativeFgMaxMultiplier;
    return (selection.automatic ? 2u : selection.multiplier) <= limit;
}
} // namespace edvr
