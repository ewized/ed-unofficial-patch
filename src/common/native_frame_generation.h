#pragma once
#include "native_fg_multiplier.h"
#include <windows.h>
#include <d3d11.h>
#include <stddef.h>
#include <stdint.h>

#define EDVR_NATIVE_FRAME_GENERATION_VERSION_1 1u
// Request-only capability negotiation. The request layout is unchanged;
// table, source and status still use version 1. Version 2 promises that the
// XR owner can present native HUD coverage in its own stereo projection.
#define EDVR_NATIVE_FRAME_GENERATION_VERSION_2 2u
// Request 3 additionally accepts HUD-only RGBA, without a copied native-world
// background. Colored multiply retains the complete native presentation.
#define EDVR_NATIVE_FRAME_GENERATION_VERSION_3 3u
// Single provider-composed projection. The table layout is unchanged;
// generated images already contain their UI. The provider owns whether that
// UI uses NVIDIA recomposition or native phase draws after world-only NGX.
#define EDVR_NATIVE_FRAME_GENERATION_VERSION_4 4u
#define EDVR_FG_MAX_PHASES edvr::kNativeFgMaxMultiplier
#define EDVR_FG_BATCH_VERSION_2 2u
#define EDVR_FG_BATCH_VERSION_3 3u
#define EDVR_FG_BATCH_VERSION_4 4u
#define EDVR_FG_BATCH_VERSION_5 5u
#define EDVR_FG_UI_NATIVE_COVERAGE 1u
#define EDVR_FG_UI_NATIVE_PROJECTION 2u
#define EDVR_FG_UI_NATIVE_ALPHA_PROJECTION 4u
// Camera guides failed validation. This wire value is shared by the provider
// and the XR owner's native-only handoff.
#define EDVR_FG_CAMERA_REFUSAL 5u
// Provider already cut this history on admitted, bilateral protected HUD motion.
// The XR owner may acknowledge that cut after retiring its own import state.
#define EDVR_FG_NATIVE_COVERAGE 0x10002u

// Optional capability of a trusted paired graphics module. No STL or SDK
// objects cross this boundary. All handles below are borrowed, process-local
// NT handles; retaining a batch keeps them valid. The host retains the provider
// module and game device until close and every batch release have completed.
struct EdvrFgView {
  float orientation[4];  // OpenXR quaternion x,y,z,w, in the named reference space
  float position[3];
  float fov[4];          // radians: angleLeft,angleRight,angleUp,angleDown
};
struct EdvrFgSource {
  uint32_t size, version;
  uint64_t generation, referenceGeneration, configGeneration, sequence;
  int64_t poseDisplayTime; // original XrTime; never inferred from a later tick
  EdvrFgView views[2];    // physical located views, not world-scaled game eyes
  uint32_t width, height;
};
struct EdvrFgRequest {
  uint32_t size, version;
  ID3D11Device* gameDevice;
  uint64_t generation;
};
enum EdvrFgState : uint32_t {
  EDVR_FG_OFF=0, EDVR_FG_ARMING=1, EDVR_FG_READY=2,
  EDVR_FG_UNAVAILABLE=3, EDVR_FG_FAILED=4, EDVR_FG_CLOSING=5
};
struct EdvrFgStatus {
  uint32_t size, version;
  uint32_t requestedMultiplier, activeMultiplier; // zero or a fixed multiplier through kNativeFgMaxMultiplier
  uint32_t state, lastFailure;
  uint64_t generation, configGeneration, historyGeneration;
  uint64_t sourcePairs, generatedPairs, suppressedPairs, refusedPairs, busyPairs;
  uint64_t latestSourceSequence, latestReadySequence;
};
struct EdvrFgBatch {
  uint32_t size, version;
  void* token;
  uint64_t generation, referenceGeneration, configGeneration, historyGeneration;
  uint64_t previousSequence, currentSequence;
  int64_t previousPoseDisplayTime, currentPoseDisplayTime;
  EdvrFgView previousViews[2], currentViews[2];
  uint32_t multiplier, generatedCount, phaseMask;
  uint32_t width, height, format;
  uint32_t adapterLuidLow;
  int32_t adapterLuidHigh;
  // Phase0 is the current native endpoint with original UI. Generated phases
  // are world-only. V2 UI coverage has its own endpoint-B pose, applied by XR.
  // Phases1..generatedCount are
  // interpolations in SDK index order between previous and current. A mask bit
  // is set only for a completely ready stereo pair. Native-only warmup/fallback
  // batches have phaseMask=1; no unavailable generated image is invented.
  // V5 uses the common multiplier capacity; all later fields move with it.
  HANDLE textures[EDVR_FG_MAX_PHASES][2];
  HANDLE readyFence;
  uint64_t readyValue;
  // Native HUD coverage, including its translucent backing, stays separate at
  // currentViews. NATIVE_COVERAGE uses the legacy same-center compositor;
  // NATIVE_PROJECTION requires a negotiated, independent stereo XR layer.
  // NATIVE_ALPHA_PROJECTION requires request 3 and carries only native HUD
  // color/opacity. It never contains the native scene beneath translucent UI.
  // Every generated batch requires coverage, including transparent HUD.
  // Generated textures contain world only.
  // Native phase0 retains its original complete image for safe fallback.
  HANDLE uiTextures[2];
  uint32_t uiFlags, reserved;
  // V3: world-only native endpoint for the same separate-HUD composition path
  // as generated phases. textures[0] still contains the full native image
  // for bootstrap/fade/fallback, never a partially reconstructed surrogate.
  HANDLE nativeWorldTextures[2];
  // V4: process-monotonic, nonzero identity of this immutable output-slot
  // texture allocation set. Any added/replaced texture gets a fresh identity.
  // Numeric NT handle reuse never identifies an allocation incarnation.
  uint64_t allocationId;
};

// V5 expands the phase array. V2/V3/V4 have different offsets after textures;
// reject them before touching any payload or exporting a token. There is no
// legacy prefix in this layout, even when the caller supplies its old size.
constexpr uint32_t edvrFgBatchSize(uint32_t version) noexcept {
  return version==EDVR_FG_BATCH_VERSION_5?uint32_t(sizeof(EdvrFgBatch)):0u;
}
constexpr bool edvrFgBatchProtocol(uint32_t size,uint32_t version) noexcept {
  return size&&size==edvrFgBatchSize(version);
}
// Phase masks have exactly 32 bits. Never shift a 32-bit one by 32.
constexpr uint32_t edvrFgFullPhaseMask(unsigned phases) noexcept {
  return phases==32u?UINT32_MAX:phases&&phases<32u?(uint32_t(1)<<phases)-1u:0u;
}
constexpr bool edvrFgBatchPhases(unsigned multiplier,unsigned generatedCount,uint32_t phaseMask) noexcept {
  return edvr::nativeFgFixedMultiplier(multiplier)&&generatedCount<EDVR_FG_MAX_PHASES&&
    ((generatedCount==0&&phaseMask==1u)||
     (generatedCount==multiplier-1u&&phaseMask==edvrFgFullPhaseMask(multiplier)));
}
static_assert(EDVR_FG_MAX_PHASES<=32u,"FG wire phase mask capacity");

typedef HRESULT (WINAPI *EdvrFgGetStatus)(void*, EdvrFgStatus*);
// CPU-only, XR owner, before releasing the native source credit. This metadata
// must match the subsequent authoritative temporal frame and both eye captures.
typedef HRESULT (WINAPI *EdvrFgBeginSource)(void*, const EdvrFgSource*);
// CPU-only/nonblocking, XR owner. S_OK transfers one retained batch token;
// S_FALSE means no new complete batch. No game-context access or GPU waits.
typedef HRESULT (WINAPI *EdvrFgPoll)(void*, EdvrFgBatch*);
typedef HRESULT (WINAPI *EdvrFgRetain)(void* token);
typedef void (WINAPI *EdvrFgRelease)(void* token);
// Exactly one retirement decision per batch. Retire follows ALL consumer reads,
// including copies of every phase to consumer-owned storage. Discard is only
// for proof that no consumer GPU read was queued. Release is not retirement.
typedef HRESULT (WINAPI *EdvrFgRetire)(void* token, HANDLE consumerFence, uint64_t value);
typedef HRESULT (WINAPI *EdvrFgDiscard)(void* token);
typedef HRESULT (WINAPI *EdvrFgInvalidate)(void*, uint32_t reason);
// The XR owner stops producer admission and drains exported batches before close.
// E_PENDING means the worker or its GPU submissions are still retiring. Retry
// on the same handle and keep the game device and provider pinned until S_OK.
typedef HRESULT (WINAPI *EdvrFgClose)(void*);
struct EdvrFgTable {
  uint32_t size, version;
  void* context;
  EdvrFgGetStatus getStatus;
  EdvrFgBeginSource beginSource;
  EdvrFgPoll poll;
  EdvrFgRetain retain;
  EdvrFgRelease release;
  EdvrFgRetire retire;
  EdvrFgDiscard discard;
  EdvrFgInvalidate invalidate;
  EdvrFgClose close;
};
typedef HRESULT (WINAPI *EdvrAcquireNativeFrameGeneration)(const EdvrFgRequest*, EdvrFgTable*);
extern "C" HRESULT WINAPI edvrAcquireNativeFrameGeneration(const EdvrFgRequest*, EdvrFgTable*);

#ifdef _WIN64
static_assert(sizeof(EdvrFgView)==44, "FG view ABI");
static_assert(sizeof(EdvrFgRequest)==24, "FG request ABI");
static_assert(sizeof(EdvrFgBatch)==864&&offsetof(EdvrFgBatch,allocationId)==856, "FG batch V5 ABI");
static_assert(sizeof(EdvrFgTable)==88, "FG table ABI");
#endif
