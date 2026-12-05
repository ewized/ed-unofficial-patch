#pragma once

#include "../common/native_fg_multiplier.h"
#include <string>
#include <string_view>
#include <vector>

namespace edvr {
// These are offered actions, independent of the saved selection. Reading the
// list never clamps a preference or asks the settings writer to change it.
inline std::vector<std::string> nativeFgMenuChoices(unsigned maximum) {
    std::vector<std::string> choices{"off"};
    if (!nativeFgOptionEnabled("auto", maximum)) return choices;
    choices.push_back("auto");
    const unsigned limit = maximum < kNativeFgMaxMultiplier ? maximum : kNativeFgMaxMultiplier;
    for (unsigned multiplier = 2; multiplier <= limit; ++multiplier)
        choices.push_back(std::to_string(multiplier) + "x");
    return choices;
}

// A saved mode retains its label even while it is absent from the choices.
inline std::string nativeFgMenuLabel(std::string_view value) {
    if (native_fg_detail::equalSetting(value, "off")) return "Off";
    const auto selection = nativeFgSelection(value);
    if (selection.automatic) return "Auto";
    if (selection.enabled()) return std::to_string(selection.multiplier) + "x";
    return value.empty() ? "(empty)" : std::string(value);
}

inline std::string nativeFgMenuHint(unsigned maximum, std::string_view value) {
    std::string text;
    if (maximum == 0)
        text = "Frame Generation capability is not known yet. Only Off is available while checking the GPU and driver.";
    else if (maximum == 1)
        text = "Frame Generation is unavailable with this GPU and driver. Only Off is available.";
    else {
        text = "Verified GPU and driver Frame Generation limit: " + std::to_string(maximum) + "x.";
        if (maximum > kNativeFgMaxMultiplier)
            text += " ED-UP supports up to " + std::to_string(kNativeFgMaxMultiplier) + "x.";
    }
    if (!nativeFgOptionEnabled(value, maximum) && nativeFgSelection(value).enabled())
        text += maximum == 0 ? " The saved selection is retained until capability is known."
                             : " The saved selection is unsupported and is retained until you change it.";
    return text;
}

inline bool nativeFgMenuMaximumChanged(unsigned& previous, unsigned maximum) noexcept {
    if (previous == maximum) return false;
    previous = maximum;
    return true;
}
} // namespace edvr
