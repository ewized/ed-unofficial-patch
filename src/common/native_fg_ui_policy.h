#pragma once

#include <cmath>

namespace edvr {
enum class NativeFgUiRoute { Existing, NativeHud };

// Takes the HUD Panels factor already parsed by uiQualityParse (1.0 = 100%).
// Only finite factors at least 100% select native HUD composition after world
// frame generation. Off, smaller factors and invalid values keep the existing
// route and its existing capture admission; they do not enable HUD extraction.
inline NativeFgUiRoute nativeFgUiRoute(float factor) noexcept {
    return std::isfinite(factor) && factor >= 1.0f ? NativeFgUiRoute::NativeHud
                                                : NativeFgUiRoute::Existing;
}
} // namespace edvr
