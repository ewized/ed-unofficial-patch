#pragma once
// Read-only CPU evidence, not camera admission or a mismatch verdict. The
// mapped scene layout is owned by temporalPassNoteSceneWrite: FLOATS
// 928..939 (three measured view rows). The scene projection layout also
// identifies b1 constants 269..272 (four clip columns).
// A bound buffer alone does not prove that a shader consumes either span.
#include "../common/temporal_math.h"
#include "scene_projection_capture.h"
#include <cstdint>
#include <cstring>
#include <cmath>

namespace edvr::ui_fg_camera_probe {
constexpr uint32_t kViewFloatOffset = 928, kViewFloats = 12;
constexpr uint32_t kClipConstantOffset = kSceneProjectionClipRow, kClipFloats = 16;
constexpr uint32_t kViewByteOffset = kViewFloatOffset * sizeof(float);
constexpr uint32_t kClipByteOffset = kClipConstantOffset * 16;
enum class Rows { Known, Unbound, UnknownBuffer, WrongSequence, OffsetUnsupported,
                  RangeTooShort, ShortWrite, InvalidRows };
inline const char* name(Rows reason) noexcept {
    switch (reason) {
    case Rows::Known: return "exact-bound-cpu-write";
    case Rows::Unbound: return "unbound";
    case Rows::UnknownBuffer: return "no-write-for-bound-buffer";
    case Rows::WrongSequence: return "write-sequence-unavailable-or-stale";
    case Rows::OffsetUnsupported: return "nonzero-first-constant-unsupported";
    case Rows::RangeTooShort: return "binding-range-too-short";
    case Rows::ShortWrite: return "mapped-write-too-short";
    default: return "nonfinite-or-invalid-rows";
    }
}
struct Binding {
    const void* identity = nullptr; // identity only, never dereferenced/retained
    uint32_t firstConstant = 0, constantCount = 0;
};
struct Evidence {
    Binding binding;
    uint64_t writeSequence = 0, writeOrdinal = 0;
    uint32_t writeBytes = 0;
    Rows view = Rows::Unbound, clip = Rows::Unbound;
    float viewRows[kViewFloats]{}, clipRows[kClipFloats]{};
};
class Cache {
    struct Write {
        const void* identity = nullptr;
        uint64_t sequence = 0, ordinal = 0;
        uint32_t bytes = 0;
        Rows view = Rows::ShortWrite, clip = Rows::ShortWrite;
        float viewRows[kViewFloats]{}, clipRows[kClipFloats]{};
    };
    Write writes_[16]{};
    uint32_t next_ = 0;
    uint64_t ordinal_ = 0;
    template<size_t N> static bool finite(const float (&rows)[N]) noexcept {
        for (float value : rows) if (!std::isfinite(value)) return false;
        return true;
    }
public:
    void reset() noexcept { for (auto& w : writes_) w = {}; next_ = 0; ordinal_ = 0; }
    void note(const void* identity, const void* data, uint32_t bytes, uint64_t sequence) noexcept {
        if (!identity) return;
        Write* found = nullptr;
        for (auto& w : writes_) if (w.identity == identity) { found = &w; break; }
        if (!found) { found = &writes_[next_]; next_ = (next_ + 1) % 16; }
        // An invalid overwrite must hide the earlier good value too.
        *found = {}; found->identity = identity; found->sequence = sequence;
        found->ordinal = ++ordinal_; found->bytes = bytes;
        const auto* source = static_cast<const unsigned char*>(data);
        if (source && bytes >= kViewByteOffset + sizeof(found->viewRows)) {
            std::memcpy(found->viewRows, source + kViewByteOffset, sizeof(found->viewRows));
            found->view = finite(found->viewRows) && temporalRowsAreRotation(found->viewRows) ? Rows::Known : Rows::InvalidRows;
        }
        if (source && bytes >= kClipByteOffset + sizeof(found->clipRows)) {
            std::memcpy(found->clipRows, source + kClipByteOffset, sizeof(found->clipRows));
            found->clip = finite(found->clipRows) ? Rows::Known : Rows::InvalidRows;
        }
    }
    Evidence read(Binding binding, uint64_t sequence) const noexcept {
        Evidence out; out.binding = binding;
        if (!binding.identity) return out;
        const Write* found = nullptr;
        for (const auto& w : writes_) if (w.identity == binding.identity) { found = &w; break; }
        if (!found) { out.view = out.clip = Rows::UnknownBuffer; return out; }
        out.writeSequence = found->sequence; out.writeOrdinal = found->ordinal; out.writeBytes = found->bytes;
        if (!sequence || found->sequence != sequence) out.view = out.clip = Rows::WrongSequence;
        else if (binding.firstConstant) out.view = out.clip = Rows::OffsetUnsupported;
        else {
            out.view = binding.constantCount < (kViewFloatOffset + kViewFloats) / 4 ? Rows::RangeTooShort : found->view;
            out.clip = binding.constantCount < kClipConstantOffset + kClipFloats / 4 ? Rows::RangeTooShort : found->clip;
            if (out.view == Rows::Known) std::memcpy(out.viewRows, found->viewRows, sizeof(out.viewRows));
            if (out.clip == Rows::Known) std::memcpy(out.clipRows, found->clipRows, sizeof(out.clipRows));
        }
        return out;
    }
};

enum class Event { None, Armed, Expired };
class Window {
    uint64_t generation_ = 0, baseline_ = 0, started_ = 0, now_ = 0, bucket_ = 0;
    bool enabled_ = false, waiting_ = false, active_ = false;
    uint64_t keys_[2][4]{};
    unsigned used_[2]{};
public:
    static constexpr unsigned kSamples = 128;
    static constexpr uint64_t kDurationMs = 60000;
    unsigned samples = 0;
    const char* expiry = "not-armed";
    void reset() noexcept { *this = Window{}; }
    bool active() const noexcept { return active_; }
    uint64_t generation() const noexcept { return generation_; }
    uint64_t deadline() const noexcept { return started_ + kDurationMs; }
    Event tick(bool gate, uint64_t now, uint64_t generation, bool enabled,
               uint64_t generatedPairs, bool ready, bool known = true) noexcept {
        now_ = now;
        if (known && (generation != generation_ || (enabled && !enabled_))) {
            generation_ = generation; baseline_ = generatedPairs; waiting_ = enabled && gate;
            active_ = false; samples = 0; started_ = 0; expiry = "waiting-for-new-generated-output";
        }
        if (known) enabled_ = enabled;
        if (active_ && (!gate || !enabled_ || samples >= kSamples || now - started_ >= kDurationMs)) {
            expiry = !gate ? "diagnostic-gate-closed" : !enabled_ ? "fg-off" : samples >= kSamples ? "sample-limit" : "time-limit";
            active_ = waiting_ = false; return Event::Expired;
        }
        // Missing/stale telemetry cannot invent an Off/On activation edge.
        if (!known) return Event::None;
        if (!gate || !enabled) { waiting_ = false; return Event::None; }
        if (waiting_ && ready && generatedPairs > baseline_) {
            waiting_ = false; active_ = true; started_ = bucket_ = now;
            used_[0] = used_[1] = 0; expiry = "armed"; return Event::Armed;
        }
        if (active_ && now - bucket_ >= 1000) { bucket_ = now; used_[0] = used_[1] = 0; }
        return Event::None;
    }
    bool take(unsigned eye, uint32_t family, unsigned site) noexcept {
        if (!active_ || samples >= kSamples || now_ - started_ >= kDurationMs || eye > 1 || used_[eye] >= 4) return false;
        const uint64_t key = (uint64_t(family) << 32) | site;
        for (unsigned i = 0; i < used_[eye]; ++i) if (keys_[eye][i] == key) return false;
        keys_[eye][used_[eye]++] = key; ++samples; return true;
    }
};
} // namespace edvr::ui_fg_camera_probe
