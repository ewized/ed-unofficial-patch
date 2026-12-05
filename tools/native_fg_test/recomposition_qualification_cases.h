#pragma once
#include "../../src/d3d11/frame_generation_qualification_fixture.h"
#include <vector>

namespace edvr::fg_recomposition::test {
enum class PhaseFault { None, SwappedEyes, SwappedPhases, RepeatedPhase, EndpointHud, FrozenBacking, MissingRight };

// Construct exact translated RGBA rows, independently of the edge detector.
// The panel's premultiplied alpha exposes the moving world beneath it.
inline std::vector<uint8_t> qualificationRow(unsigned width, unsigned eye, int world, int panel) {
    std::vector<uint8_t> out(width * 4);
    for (unsigned x = 0; x < width; ++x) {
        auto pixel = int(x) >= world && int(x) < world + int(width / 4) ?
            fg_fixture::worldBar : fg_fixture::worldBackground(eye);
        if (int(x) >= panel && int(x) < panel + int(width * 2 / 3))
            pixel = fg_fixture::blendHud(pixel, fg_fixture::translucentHud(eye));
        for (unsigned channel = 0; channel < 4; ++channel)
            out[4*x + channel] = uint8_t(std::lround(pixel[channel] * 255.f));
    }
    return out;
}

inline StereoReadback qualificationPhase(unsigned frame, fg_fixture::HudFixture fixture,
    unsigned index, unsigned multiplier, fg_fixture::EdgeMeasurement (&previous)[2],
    PhaseFault fault = PhaseFault::None) {
    constexpr unsigned width = 4096, height = 2160;
    const unsigned pixelIndex = fault == PhaseFault::SwappedPhases ? multiplier - index :
        fault == PhaseFault::RepeatedPhase ? 1 : index;
    const auto position = [&](int a, int b) {
        return int(std::lround(a + (b - a) * double(pixelIndex) / multiplier));
    };
    std::vector<uint8_t> world[2], hud[2];
    fg_fixture::EyeReadbackRows rows[2]{};
    const fg_fixture::ProbeMotion motion[2] = {
        fg_fixture::probeMotion(width, height, width / 2, frame, 0, fixture),
        fg_fixture::probeMotion(width, height, width / 2, frame, 1, fixture)
    };
    for (unsigned eye = 0; eye < 2; ++eye) {
        const unsigned paintedEye = fault == PhaseFault::SwappedEyes ? 1 - eye : eye;
        const int a = fg_fixture::barLeft(width, frame - 1, paintedEye);
        const int b = fg_fixture::barLeft(width, frame, paintedEye);
        const int panelA = fg_fixture::hudLeft(width, frame - 1, paintedEye);
        const int panelB = fg_fixture::hudLeft(width, frame, paintedEye);
        const int panel = fg_fixture::hasHud(fixture, paintedEye) ?
            (fault == PhaseFault::EndpointHud ? panelB : position(panelA, panelB)) : int(width);
        world[eye] = qualificationRow(width, paintedEye, position(a, b), int(width));
        hud[eye] = qualificationRow(width, paintedEye,
            fault == PhaseFault::FrozenBacking ? b : position(a, b), panel);
        rows[eye] = {world[eye].data(), fault == PhaseFault::MissingRight && eye == 1 ? nullptr : hud[eye].data()};
    }
    return fg_fixture::observeStereoPhase(rows, width, frame, fixture, motion, index, multiplier, previous);
}

template<class Check>
void qualificationCases(Check check) {
    const BackendKey backend{1, 2, 0, 0x10, 0x20, 4096, 2160, 2048, 1080, 28, 2};
    const FencePoint fence{0x30, 9};
    for (unsigned invalid : {0u, 1u, kNativeFgMaxMultiplier + 1, UINT32_MAX}) {
        Activation policy;
        auto key = backend;
        key.multiplier = invalid;
        check(!policy.start(key), "out-of-contract multipliers cannot start qualification");
    }
    for (auto fixture : {fg_fixture::HudFixture::Alpha, fg_fixture::HudFixture::Neutral}) {
        const unsigned covered = fixture == fg_fixture::HudFixture::Neutral ? 1 : 3;
        for (unsigned frame : {5u, 9u}) for (unsigned multiplier = 2; multiplier <= kNativeFgMaxMultiplier; ++multiplier) {
            auto key = backend;
            key.multiplier = multiplier;
            StereoReadback pixels, partial;
            fg_fixture::EdgeMeasurement previous[2]{};
            for (unsigned index = 1; index < multiplier; ++index) {
                const auto phase = qualificationPhase(frame, fixture, index, multiplier, previous);
                check(phase.phaseMask == (uint32_t(1) << index) && phase.multiplier == multiplier,
                    "phase oracle labels the actual index and multiplier");
                check(phase.eligibleEyes == 3 && phase.translatedEyes == 3 && phase.worldEyes == 3 &&
                    phase.hudEyes == covered && phase.throughHudEyes == covered && phase.neutralEyes == (3u ^ covered),
                    "actual i/M pixels preserve world, translated alpha HUD, backing and eye identity");
                partial = pixels;
                check(pixels.appendPhase(phase), "ordered generated phases accumulate once for the same multiplier");
                check(pixels.complete(multiplier) == (index == multiplier - 1),
                    "every phase is required before the witness is complete");
            }
            check(pixels.passes(multiplier, covered), "all actual phases qualify each fixed multiplier in both directions");
            Activation policy;
            auto attempt = policy.start(key);
            check(attempt && policy.registerProof(attempt, fence, covered) &&
                policy.finish(attempt, key, fence, 1, pixels) && policy.verified(attempt, key),
                "complete all-phase pixel evidence activates the matching MFG backend");
            const auto reset = fg_ngx::kResetFirstSource | fg_ngx::kResetCaller;
            check(!policy.canPublish(attempt, key, 2) &&
                !policy.noteLiveSeed(attempt, key, 2, fg_ngx::kResetCaller) &&
                policy.noteLiveSeed(attempt, key, 2, reset) && policy.canPublish(attempt, key, 2),
                "MFG qualification still requires the first live native-only reset seed");
            check(policy.retire(attempt, fence), "all-phase qualification retains the original fence retirement guard");

            Activation incomplete;
            attempt = incomplete.start(key);
            check(!partial.passes(multiplier, covered) && attempt && incomplete.registerProof(attempt, fence, covered) &&
                incomplete.finish(attempt, key, fence, 1, partial) && incomplete.mode() == Mode::Legacy,
                "a missing final phase never activates even with a completed proof fence");
            auto mislabeled = pixels;
            mislabeled.multiplier = multiplier == kNativeFgMaxMultiplier ? multiplier - 1 : multiplier + 1;
            check(!mislabeled.passes(multiplier, covered), "all-phase evidence cannot authorize another multiplier");
            auto nativeBit = pixels;
            nativeBit.phaseMask |= 1;
            check(!nativeBit.passes(multiplier, covered), "native endpoint evidence is not a generated phase");
            for (unsigned index = 1; index < multiplier; ++index) {
                auto hole = pixels;
                hole.phaseMask &= ~(uint32_t(1) << index);
                check(!hole.passes(multiplier, covered), "any missing generated phase rejects an otherwise bilateral witness");
            }

            for (auto fault : {PhaseFault::SwappedEyes, PhaseFault::SwappedPhases, PhaseFault::RepeatedPhase,
                PhaseFault::EndpointHud, PhaseFault::FrozenBacking, PhaseFault::MissingRight}) {
                if (multiplier == 2 && (fault == PhaseFault::SwappedPhases || fault == PhaseFault::RepeatedPhase)) continue;
                StereoReadback failed;
                fg_fixture::EdgeMeasurement prior[2]{};
                for (unsigned index = 1; index < multiplier; ++index) {
                    const auto phase = qualificationPhase(frame, fixture, index, multiplier, prior, fault);
                    check(failed.appendPhase(phase), "faulted pixels still record exactly which phases were read");
                }
                check(failed.complete(multiplier) && !failed.passes(multiplier, covered),
                    "complete readback rejects swapped eyes/phases, repeats, endpoint HUD, frozen backing and missing eye rows");
                Activation rejected;
                attempt = rejected.start(key);
                check(attempt && rejected.registerProof(attempt, fence, covered) &&
                    rejected.finish(attempt, key, fence, 1, failed) && rejected.mode() == Mode::Legacy,
                    "the policy consumes failed all-phase evidence without activating");
            }

            // A single bad eye in any phase must survive intersection even
            // when all preceding and subsequent phases look correct.
            for (unsigned badIndex = 1; badIndex < multiplier; ++badIndex) {
                StereoReadback failed;
                for (unsigned index = 1; index < multiplier; ++index) {
                    auto phase = pixels;
                    phase.phaseMask = uint32_t(1) << index;
                    if (index == badIndex) phase.worldEyes = 1;
                    check(failed.appendPhase(phase), "a single-eye failure is accumulated at its actual phase");
                }
                check(failed.complete(multiplier) && failed.worldEyes == 1 && !failed.passes(multiplier, covered),
                    "later good phases cannot erase an earlier single-eye failure");
            }
        }
    }

    fg_fixture::EdgeMeasurement previous[2]{};
    const auto first = qualificationPhase(5, fg_fixture::HudFixture::Alpha, 1, 6, previous);
    const auto second = qualificationPhase(5, fg_fixture::HudFixture::Alpha, 2, 6, previous);
    StereoReadback order;
    check(!order.appendPhase(second) && order.appendPhase(first) && !order.appendPhase(first),
        "a missing first phase or duplicate phase cannot fill the evidence mask");
    auto foreign = second;
    foreign.multiplier = 5;
    check(!order.appendPhase(foreign) && order.appendPhase(second),
        "a phase from another multiplier cannot be mixed into a trial");

    // Use the actual input painter: the new live preparation must qualify
    // premultiplied alpha, while opaque/control diagnostic inputs stay intact.
    constexpr unsigned width = 4096, height = 2160, frame = 5;
    for (auto fixture : {fg_fixture::HudFixture::Alpha, fg_fixture::HudFixture::Neutral,
        fg_fixture::HudFixture::Opaque, fg_fixture::HudFixture::Control}) for (unsigned eye = 0; eye < 2; ++eye) {
        const int x = fg_fixture::barLeft(width, frame, eye) + 16, y = int(5 * height / 8);
        const auto sample = [&](unsigned plane) {
            fg_fixture::ProbeColor pixel{};
            const auto clear = [&](const auto& color, const fg_fixture::Rect* rect) {
                if (!rect || (x >= rect->left && x < rect->right && y >= rect->top && y < rect->bottom)) pixel = color;
            };
            fg_fixture::paintColorInput(plane, width, height, frame, eye, fixture, clear);
            return pixel;
        };
        const auto ui = sample(4), world = sample(3), color = sample(0);
        const bool hud = fg_fixture::hasHud(fixture, eye);
        const bool opaque = fixture == fg_fixture::HudFixture::Opaque && hud;
        check(ui[3] == (opaque ? 1.f : hud ? 128.f / 255.f : 0.f),
            "alpha/neutral/control fixture UI is true alpha; opaque fixture remains opaque");
        bool exact = true;
        for (unsigned channel = 0; channel < 3; ++channel)
            exact = exact && ui[channel] <= ui[3] &&
                std::abs(color[channel] - (ui[channel] + world[channel] * (1.f - ui[3]))) < 1e-6f;
        check(exact, "fixture full color is exactly premultiplied UI over the matching HUD-less world");
    }
}
} // namespace edvr::fg_recomposition::test
