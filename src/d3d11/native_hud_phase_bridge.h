#pragma once
#include "../common/native_frame_generation.h"
#include "../common/native_temporal.h"
#include <atomic>

namespace edvr::native_hud_phase {
// One immutable source pair, announced before the game's draws. Physical XR
// views and the exact game head/eye transforms remain distinct: world scale
// changes game eye offsets, not head translation. No later pose query is used.
struct Source {
    EdvrFgSource previous{}, current{};
    EdvrNativeTemporalFrame temporalPrevious{}, temporalCurrent{};
    uint64_t historyGeneration = 0;
    uint32_t multiplier = 0;
};
using SourceProvider = bool (*)(uint64_t sequence, Source&) noexcept;
using QualityObserver = void (*)(float factor) noexcept;

// These callbacks join two owners in the graphics module without making UI
// extraction fixtures depend on the NGX worker. They perform CPU metadata work
// only. The graphics module remains pinned for the paired runtime's lifetime.
inline std::atomic<SourceProvider> sourceProvider{nullptr};
inline std::atomic<QualityObserver> qualityObserver{nullptr};
inline std::atomic<float> qualityFactor{0.f};
inline std::atomic<bool> enabled{false};

inline void configure(float factor) noexcept {
    if (qualityFactor.exchange(factor, std::memory_order_acq_rel) == factor) return;
    if (const auto observer = qualityObserver.load(std::memory_order_acquire)) observer(factor);
}
inline bool source(uint64_t sequence, Source& result) noexcept {
    result = {};
    const auto provider = sourceProvider.load(std::memory_order_acquire);
    return provider && provider(sequence, result);
}
} // namespace edvr::native_hud_phase
