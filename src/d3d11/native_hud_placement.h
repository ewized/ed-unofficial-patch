#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <type_traits>

struct ID3D11Buffer;

namespace edvr { namespace native_hud_placement {
// Identity supplied by the placement/submit owner. Payload bytes may validate
// this ticket, but must never be used to discover or infer its identity.
enum class Attachment : uint32_t { Unknown, ReferenceSpace, HeadLocked };
struct NativeHudPlacementToken {
    uint64_t instance,submitSerial,placementSerial,sourceSequence;
    uint64_t sourceGeneration,referenceGeneration;
    uint32_t renderFrame;
    Attachment attachment;
    // Captured at receipt preparation; never refreshed when claiming old work.
    uint64_t ownerGeneration;
};
static_assert(std::is_trivial<NativeHudPlacementToken>::value &&
              std::is_standard_layout<NativeHudPlacementToken>::value,"HUD placement token is a POD");
// Nullable bridge keeps producers and draw consumers independent of the copy
// owner's D3D implementation. Registration occurs at engine initialization.
using CurrentFrame=uint32_t (*)() noexcept;
using CaptureClaimContext=bool (*)(NativeHudPlacementToken&) noexcept;
using ClaimNativeHud=bool (*)(uintptr_t,const std::array<uint32_t,84>&,const NativeHudPlacementToken&) noexcept;
using LookupNativeHud=bool (*)(ID3D11Buffer*,uint32_t,uint32_t,NativeHudPlacementToken&,uint64_t*,uint64_t*) noexcept;
inline std::atomic<CurrentFrame> g_currentFrame{nullptr};
inline std::atomic<CaptureClaimContext> g_captureClaimContext{nullptr};
inline std::atomic<ClaimNativeHud> g_claimNativeHud{nullptr};
inline std::atomic<LookupNativeHud> g_lookupNativeHud{nullptr};
// This is the copier/map owner's frame domain, not an on-foot render counter.
// Zero means the engine bridge is unavailable or has not received a frame yet.
inline uint32_t currentFrame() noexcept {
    const auto frame=g_currentFrame.load(std::memory_order_acquire);
    return frame?frame():0;
}
// Call while preparing a NEW placement receipt. The owner captures renderFrame
// and ownerGeneration together; failure leaves the token unchanged. Carry both
// through submit and never recapture context merely to publish delayed work.
inline bool captureClaimContext(NativeHudPlacementToken& token) noexcept {
    const auto capture=g_captureClaimContext.load(std::memory_order_acquire);
    return capture && capture(token);
}
// Claims require an already identified source address and its exact record.
inline bool claimNativeHud(uintptr_t sourceAddress,const std::array<uint32_t,84>& record,
                           const NativeHudPlacementToken& token) noexcept {
    const auto claim=g_claimNativeHud.load(std::memory_order_acquire);
    return claim && claim(sourceAddress,record,token);
}
// Only completed same-frame leases resolve. Failure leaves outputs unchanged.
// Optional outputs identify the pool's generation and most recent map sequence;
// the token independently carries the source's temporal identity.
inline bool lookupNativeHud(ID3D11Buffer* buffer,uint32_t recordIndex,uint32_t renderFrame,
                            NativeHudPlacementToken& tokenOut,uint64_t* generationOut=nullptr,
                            uint64_t* sequenceOut=nullptr) noexcept {
    const auto lookup=g_lookupNativeHud.load(std::memory_order_acquire);
    return lookup && lookup(buffer,recordIndex,renderFrame,tokenOut,generationOut,sequenceOut);
}
} }
