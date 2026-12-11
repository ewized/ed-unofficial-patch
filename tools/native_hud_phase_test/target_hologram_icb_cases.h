#pragma once

#include "../../src/d3d11/dxbc_native_hud_phase.h"

namespace target_hologram_icb_cases {
namespace hud = edvr::native_hud_phase;
namespace dc = edvr::dxbc_container;
namespace detail = edvr::native_hud_phase::detail;

// The caller supplies the original target-sphere VS and the two original PS
// fixtures. Run against their retail DXBC with no device or runtime context.
inline unsigned runCpu(const std::vector<BYTE>& vs, const std::vector<BYTE>& f98a,
                       const std::vector<BYTE>& e6e2) {
    unsigned checks = 0;
    const auto check = [&](bool ok, const std::string& reason) {
        if (!ok) throw std::runtime_error("target hologram ICB cases: " + reason);
        ++checks;
    };
    hud::DrawContract contract;
    contract.directVsPsSingleSampleTriangles = true;
    contract.sourceDepthUnbiasedInsideClip = true;
    contract.clipWConventionConfirmed = true;
    contract.rawGameShadersAndOriginalViewport = true;
    contract.affineRasterNoDepth = true;
    contract.discardInvalidSourceClip = true;
    contract.manualDepth = true;
    contract.originalStencilDisabled = true;
    contract.readOnlySingleSampleDepthNoBias = true;
    contract.depthSrvFormat = 41; // DXGI_FORMAT_R32_FLOAT
    contract.verifiedVsHash = edvr::kHoloTargetSphere;
    contract.knownTargetHologramIcb = true;

    struct Material {
        const std::vector<BYTE>& ps;
        uint64_t hash;
        size_t maskAt, lookupAt;
    };
    const Material shaderFixtures[] = {
        {f98a, 0xF98A4172A82672DDull, 935, 1043},
        {e6e2, 0xE6E29EE4A860F7BEull, 1185, 1293},
    };
    auto vsChunks = dc::parseContainer(vs.data(), vs.size(), detail::kVs);
    // Clear the permitted refactoring flag in a same-size, checksummed VS.
    for (auto& chunk : vsChunks)
        if (detail::programTag(chunk.tag)) dc::setWord(chunk.bytes, 8, 0x0100006au);
    const auto changedVs = dc::makeContainer(vsChunks);
    check(changedVs.size() == vs.size() && changedVs != vs, "edited VS retains the original size");
    for (const auto& material : shaderFixtures) {
        const auto& ps = material.ps;
        contract.verifiedPsHash = material.hash;
        hud::Pair phase;
        std::string reason;
        const bool compiled = hud::patchPair(vs.data(), vs.size(), ps.data(), ps.size(), contract, phase, reason);
        check(compiled, "original pair should patch, got " + reason);

        const auto* recipe = detail::exactTargetHologramIcbRecipe(vs.data(), vs.size(), ps.data(), ps.size(), contract);
        check(recipe != nullptr, "original pair fingerprints");
        const auto original = detail::inspect(ps.data(), ps.size(), false, false, recipe);
        const auto phaseChunks = dc::parseContainer(phase.ps.data(), phase.ps.size(), detail::kPs);
        for (const auto& chunk : phaseChunks) {
            if (!detail::programTag(chunk.tag)) continue;
            const auto patched = detail::words(chunk.bytes);
            constexpr size_t icbAt = 3;
            check(dc::instructionLength(patched, icbAt) == 18, "ICB remains immediately after global flags");
            for (const auto at : {icbAt, material.maskAt, material.lookupAt}) {
                const auto length = dc::instructionLength(original.t, at);
                unsigned copies = 0;
                for (size_t p = 2; p < patched.size(); p += dc::instructionLength(patched, p))
                    if (dc::instructionLength(patched, p) == length &&
                        std::equal(original.t.begin() + at, original.t.begin() + at + length, patched.begin() + p))
                        ++copies;
                check(copies == 1, "exact declaration, index mask or lookup token copy");
            }
        }

        const auto pairRefuses = [&](const std::vector<BYTE>& badVs, const std::vector<BYTE>& badPs,
                                     const hud::DrawContract& facts, const char* expected) {
            hud::Pair output = phase;
            std::string refusal;
            const bool accepted = hud::patchPair(badVs.data(), badVs.size(), badPs.data(), badPs.size(), facts,
                                                 output, refusal);
            check(!accepted && refusal.find(expected) != std::string::npos, refusal + " expected " + expected);
            check(output.vs.empty() && output.ps.empty() && output.psCb == ~0u, "atomic refusal");
        };
        auto disabled = contract;
        disabled.knownTargetHologramIcb = false;
        pairRefuses(vs, ps, disabled, "unsupported declaration 53");
        auto other = contract;
        other.verifiedVsHash = 0;
        pairRefuses(vs, ps, other, "identity mismatch");
        other = contract;
        other.verifiedPsHash = 0;
        pairRefuses(vs, ps, other, "identity mismatch");
        pairRefuses(changedVs, ps, contract, "identity mismatch");
        const auto& differentPs = (&ps == &f98a) ? e6e2 : f98a;
        pairRefuses(vs, differentPs, contract, "identity mismatch");

        const auto originalChunks = dc::parseContainer(ps.data(), ps.size(), detail::kPs);
        const auto withProgram = [&](const std::vector<uint32_t>& tokens) {
            auto chunks = originalChunks;
            for (auto& chunk : chunks)
                if (detail::programTag(chunk.tag)) chunk.bytes = detail::bytes(tokens);
            return dc::makeContainer(chunks);
        };
        auto changedPayload = original.t;
        changedPayload[5] = 0;
        const auto changedPs = withProgram(changedPayload);
        check(changedPs.size() == ps.size(), "edited PS retains the original size");
        pairRefuses(vs, changedPs, contract, "identity mismatch");

        // Exercise the parser below the identity gate with checksummed edits.
        const auto refuses = [&](auto edit, const char* expected) {
            auto tokens = original.t;
            edit(tokens);
            const auto modified = withProgram(tokens);
            std::string refusal;
            try {
                detail::inspect(modified.data(), modified.size(), false, false, recipe);
            } catch (const std::runtime_error& error) {
                refusal = error.what();
            }
            check(refusal.find(expected) != std::string::npos, refusal + " expected " + expected);
        };
        refuses([](auto& t) { t[3] ^= 1u << 11; }, "unsupported custom data");
        refuses([](auto& t) { t.resize(4); }, "unsupported custom data"); // missing length DWORD
        refuses([](auto& t) { t.resize(7); }, "instruction length"); // incomplete payload
        refuses([](auto& t) { t[4] = 17; }, "constant buffer length");
        refuses([](auto& t) { t[4] = 14; }, "declaration ordering or size");
        refuses([](auto& t) { t[5] = 0; }, "declaration payload");
        refuses([&](auto& t) {
            t.insert(t.begin() + original.firstExec + original.body.front().length,
                     original.t.begin() + 3, original.t.begin() + 21);
        }, "declaration after executable code");
        refuses([&](auto& t) {
            t.insert(t.begin() + 21, original.t.begin() + 3, original.t.begin() + 21);
        }, "declaration ordering or size");
        refuses([](auto& t) { std::rotate(t.begin() + 2, t.begin() + 3, t.begin() + 21); },
                "declaration ordering or size");
        refuses([&](auto& t) { t[material.lookupAt] -= 1u << 24; }, "relative ICB operand shape");
        refuses([&](auto& t) {
            t[material.lookupAt] += 1u << 24;
            t[material.lookupAt + 5] ^= 1u << 22; // relative plus immediate32
            t.insert(t.begin() + material.lookupAt + 6, 0);
        }, "relative ICB operand shape");
        refuses([&](auto& t) { t[material.lookupAt + 6] ^= 1u << 4; }, "relative ICB operand shape");
        refuses([&](auto& t) { t[material.lookupAt + 7] = 4096; }, "relative ICB operand shape");
        refuses([&](auto& t) { t[material.maskAt + 8] = 7; }, "ICB index mask");
        refuses([&](auto& t) { t[material.maskAt + 12] = recipe->indexTemp; }, "ICB index overwritten");
        refuses([&](auto& t) {
            t.insert(t.end() - 1, original.t.begin() + material.lookupAt,
                     original.t.begin() + material.lookupAt + 8);
        }, "relative or 64-bit operand index");
        refuses([](auto& t) { t.back() = 0x01000004u; }, "unsupported opcode 4");
    }
    return checks;
}
} // namespace target_hologram_icb_cases
