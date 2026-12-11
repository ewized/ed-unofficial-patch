#pragma once
#include "launch_centre_cases.h"
#include "../../src/openxr/native_fg_overlay.h"
#include "../../src/common/system_d3d11.h"
#include <cstdio>

namespace edvr::openxr::test::fgbootstrap_fixture {
struct ExclusiveExecutor final : ImmediateExecutor {
  bool invoke(std::function<void()> callback) override {callback();return true;}
};
struct ResumeSink final : FrameSink {
  XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
  unsigned capturedEyes=0,composed=0,finished=0;
  NativeRuntimeHost* observer=nullptr;
  void endFrameReturned(const EndFrameInfo& info) override {if(observer)observer->endFrameReturned(info);}
  XrResult composedResult=XR_SUCCESS;
  vr::EVRCompositorError capture(vr::EVREye eye,const vr::Texture_t*,const vr::VRTextureBounds_t*,vr::EVRSubmitFlags,bool pixels) override {
    if(!pixels)return vr::VRCompositorError_InvalidTexture;
    capturedEyes|=1u<<unsigned(eye);return vr::VRCompositorError_None;
  }
  XrResult compose(XrCompositionLayerProjection& layer) override {
    ++composed;layer.space=launch_fixture::local();layer.viewCount=2;layer.views=views;return composedResult;
  }
  void sceneFinished(bool pixels,XrResult result) override {if(pixels&&result==XR_SUCCESS)++finished;}
};
struct Provider {
  bool allowed=false,taken=false,rejectRequest2=false,rejectRequest3=false;
  unsigned requestVersion=0;
  unsigned announced=0;
  unsigned discarded=0,released=0,retired=0,closeCalls=0,pendingCloses=0,invalidations=0;
  bool stayPending=false;
  EdvrFgStatus status{};
  EdvrFgBatch batch{};
} inline provider;
inline HRESULT WINAPI status(void*,EdvrFgStatus* out){*out=provider.status;return S_OK;}
inline HRESULT WINAPI begin(void*,const EdvrFgSource*){++provider.announced;return S_OK;}
inline HRESULT WINAPI poll(void*,EdvrFgBatch* out){if(!out||!edvrFgBatchProtocol(out->size,out->version))return E_INVALIDARG;if(provider.taken)return S_FALSE;provider.taken=true;const auto size=out->size;std::memcpy(out,&provider.batch,size);return S_OK;}
inline HRESULT WINAPI retain(void*){return S_OK;}
inline void WINAPI release(void*){++provider.released;}
inline HRESULT WINAPI retire(void*,HANDLE,uint64_t){++provider.retired;return S_OK;}
inline HRESULT WINAPI discard(void*){++provider.discarded;return S_OK;}
inline HRESULT WINAPI invalidate(void*,uint32_t){++provider.invalidations;return S_OK;}
inline HRESULT WINAPI close(void*){
  ++provider.closeCalls;
  if(provider.stayPending)return E_PENDING;
  if(provider.pendingCloses){--provider.pendingCloses;return E_PENDING;}
  return S_OK;
}
}
#pragma comment(linker,"/export:edvrAcquireNativeFrameGeneration")
extern "C" HRESULT WINAPI edvrAcquireNativeFrameGeneration(const EdvrFgRequest* request,EdvrFgTable* table) {
  using namespace edvr::openxr::test::fgbootstrap_fixture;
  if(!provider.allowed)return E_NOINTERFACE;
  if(!request||request->size!=sizeof(*request)||
    (request->version!=EDVR_NATIVE_FRAME_GENERATION_VERSION_1&&request->version!=EDVR_NATIVE_FRAME_GENERATION_VERSION_2&&
     request->version!=EDVR_NATIVE_FRAME_GENERATION_VERSION_3&&request->version!=EDVR_NATIVE_FRAME_GENERATION_VERSION_4))return E_INVALIDARG;
  provider.requestVersion=request->version;
  if(provider.rejectRequest2&&request->version==EDVR_NATIVE_FRAME_GENERATION_VERSION_2)return E_NOINTERFACE;
  if(provider.rejectRequest3&&request->version==EDVR_NATIVE_FRAME_GENERATION_VERSION_3)return E_NOINTERFACE;
  *table={sizeof(*table),1,&provider,status,begin,poll,retain,release,retire,discard,invalidate,close};return S_OK;
}

#include "fg_projection_cases.h"
#include "fg_fps_cases.h"

namespace edvr::openxr::test {
template<class Check> void runFgLatePhaseCases(Check check) {
  using Outcome=fghandoff::Images;
  launch_fixture::Fixture fixture;auto& h=fixture.host;
  constexpr XrDuration period=10000000;
  constexpr XrTime sourceTime=5000000000;
  EdvrFgStatus status{};h.fgConfig=status.configGeneration=7;status.historyGeneration=3;
  auto& images=h.frameGeneration.images();
  const auto prepare=[&](unsigned multiplier) {
    h.fgMultiplier=multiplier;h.fgDisplayedSequence=70;
    images.ready=true;images.next=1;auto& b=images.metadata;b={};
    b.generation=h.runtimeGeneration;b.referenceGeneration=h.poses.read().originGeneration;
    b.configGeneration=h.fgConfig;b.historyGeneration=status.historyGeneration;
    b.previousSequence=70;b.currentSequence=71;b.previousPoseDisplayTime=sourceTime-multiplier*period;
    b.currentPoseDisplayTime=sourceTime;b.multiplier=multiplier;b.generatedCount=multiplier-1;b.phaseMask=edvrFgFullPhaseMask(multiplier);
    b.uiFlags=EDVR_FG_UI_NATIVE_COVERAGE;
    h.fgBootstrap.sync({b.generation,b.configGeneration,b.referenceGeneration,b.historyGeneration});
  };
  const auto choose=[&](XrTime age,bool imported) {return h.fgPrepareImages(status,sourceTime+age,period,imported);};
  prepare(4);
  check(choose(5*period,true)==Outcome::Generated&&images.next==1,
    "FG late phases: original first SDK index remains eligible through its exact deadline");
  check(choose(6*period,true)==Outcome::Generated&&images.next==2&&
    fgschedule::phaseTime(images.metadata,images.next)==sourceTime-2*period,
    "FG late phases: skip one expired 4x image and choose original index two and its own pose");
  prepare(4);
  check(choose(7*period,true)==Outcome::Generated&&images.next==3&&
    fgschedule::phaseTime(images.metadata,images.next)==sourceTime-period,
    "FG late phases: skip two expired 4x images and choose original index three and its own pose");
  prepare(4);
  h.fgBootstrap.displayGenerated(images.metadata);images.next=2;
  check(choose(6*period+1,false)==Outcome::Generated&&images.next==3&&
    h.fgBootstrap.needsEndpoint(images.metadata.currentSequence),
    "FG late phases: an already presented series advances to its own timely third phase");
  prepare(4);
  check(choose(7*period+1,true)==Outcome::Late&&images.ready&&!images.next&&
    choose(7*period+2,false)==Outcome::Endpoint,"FG late phases: after the final deadline only the native endpoint remains");
  prepare(3);
  check(choose(5*period,true)==Outcome::Generated&&images.next==2,"FG late phases: original 3x final index can still fit");
  prepare(2);
  check(choose(3*period+1,true)==Outcome::Late&&!images.next,"FG late phases: a missed 2x phase has no successor");
  prepare(4);--h.fgDisplayedSequence;
  check(choose(6*period,true)==Outcome::PreviousMismatch&&!images.next,
    "FG late phases: a new batch cannot skip an unmatched displayed endpoint");
  prepare(4);images.next=2;--h.fgDisplayedSequence;
  check(choose(7*period,false)==Outcome::PreviousMismatch&&!images.next,
    "FG late phases: a retained series cannot skip across a different displayed endpoint");
  prepare(4);++images.metadata.historyGeneration;
  check(choose(7*period,true)==Outcome::WrongEpoch&&!images.ready,
    "FG late phases: obsolete history cannot supply a later phase");
  check(h.fgPhaseSalvaged==4&&h.fgPhasesExhausted==2,
    "FG late phases: count rescued selections and expired series separately from rejected owners and epochs");
  for(unsigned multiplier:{5u,6u}) {
    prepare(multiplier);
    check(choose((2*multiplier-1)*period,true)==Outcome::Generated&&images.next==multiplier-1&&
      fgschedule::phaseTime(images.metadata,images.next)==sourceTime-period,
      "FG late phases: 5x/6x salvage the last original SDK image with its own pose");
    prepare(multiplier);
    check(choose((2*multiplier-1)*period+1,true)==Outcome::Late&&!images.next,
      "FG late phases: 5x/6x final deadline falls back to the native endpoint");
  }
  for(bool ledger:{false,true})for(unsigned gap:{4u,20u,40u}) {
    h.fgBootstrap.clear();prepare(4);
    images.metadata.previousPoseDisplayTime=sourceTime-gap*period;
    if(ledger)for(unsigned i=0;i<=2;++i)h.fgBootstrap.noteSlot(i+1,sourceTime+i*period,period,period);
    const auto chosen=choose(2*period,true);
    if(gap==40)check(chosen==Outcome::Late&&!images.next&&images.ready,
      "FG hitch: no image fits the phase age budget; native B is immediately available");
    else check(chosen==Outcome::Generated&&images.next==(gap==4?1u:3u),
      "FG hitch: ordinary delay preserves index one; only the original timely later index survives a long source gap");
  }
  prepare(4);
  images.metadata.previousPoseDisplayTime=1;
  images.metadata.currentPoseDisplayTime=(std::numeric_limits<XrTime>::max)();
  check(fgschedule::phaseTime(images.metadata,3)==6917529027641081855LL,
    "FG hitch: original third phase instant is representable even when tripling the full source span would overflow");
  for(unsigned eye=0;eye<2;++eye)for(float shift:{0.f,.0002f,.025f}) {
    prepare(4);auto& b=images.metadata;
    b.currentViews[eye].position[0]=shift;
    const auto selected=choose(2*period,true);
    if(shift)check(selected==Outcome::TranslatedCoverage&&!images.next&&images.ready,
      "FG covered translation: either eye moving selects its complete native stereo endpoint");
    else check(selected==Outcome::Generated&&images.next==1,
      "FG covered rotation path remains available at coincident optical centers");
    b.previousViews[eye].position[0]=shift;
    check(choose(2*period,true)==Outcome::Generated&&images.next==1,
      "FG split UI: coincident optical centers retain the original SDK index at either stereo position");
  }
  prepare(4);auto& rounded=images.metadata;
  rounded.previousViews[1].position[0]=1.f;
  rounded.currentViews[1].position[0]=std::nextafter(1.f,2.f);
  // A and B differ by one float step. Quarter and halfway coordinates round
  // to A; the third original image rounds to B on this eye.
  for(auto* set:{&rounded.previousViews,&rounded.currentViews})for(auto& eye:*set) {
    eye.orientation[3]=1.f;
    eye.fov[0]=eye.fov[3]=-.7f;eye.fov[1]=eye.fov[2]=.7f;
  }
  for(unsigned phase=1;phase<rounded.multiplier;++phase) {
    bool mappable=true;
    for(unsigned eye=0;eye<2;++eye) {
      const auto& a=rounded.previousViews[eye];const auto& b=rounded.currentViews[eye];
      const auto target=fgschedule::view(a,b,float(phase)/float(rounded.multiplier));
      mappable=mappable&&fgui::makeMapping(target,fgschedule::view(b,b,1.f)).valid;
    }
    check(fgschedule::coverageFits(rounded,phase)==mappable&&mappable==(phase==3),
      "FG covered rounding: producer predicate matches actual mapped XR optical centers for every original index");
  }
  check(choose(2*period,true)==Outcome::Generated&&images.next==3&&
    fgschedule::phaseTime(rounded,images.next)==sourceTime-period,
    "FG covered rounding: an on-time batch skips both unregistrable images and presents original index three at its own pose");
  check(choose(7*period,true)==Outcome::Generated&&images.next==3,
    "FG covered rounding: late delivery can present the original eligible third SDK image");
  const auto mixed=rounded;
  for(unsigned age:{2u,7u}) {
    h.fgBootstrap.clear();prepare(4);images.metadata=mixed;h.fgDisplayedSequence=71;
    h.fgBootstrap.displayNative(70,1);h.fgBootstrap.displayNative(71,2);
    check(choose(age*period,true)==Outcome::BehindWatermark,"FG covered rounding: receipt for a previously submitted native B stays behind");
    h.fgBootstrap.completeNative(72);
    const auto now=sourceTime+age*period;
    check(h.fgBootstrap.deferNative(71,72,71,now,now,period,period,4)==(age==2),
      "FG covered rounding: a genuine partial batch can prove a future handoff only within the unchanged first-phase deadline");
  }
}

// Complete an ordinary stereo frame, then hand the game a deferred pose whose
// real wait returns shouldRender=false. Both eye submissions succeed on the
// second frame, but only the first composed projection reaches the runtime.
template<class Check> void runFgSubmittedEndpointCases(Check check) {
  launch_fixture::Fixture fixture;auto& h=fixture.host;
  fgbootstrap_fixture::ResumeSink sink;sink.observer=&h;
  FramePacer pacer;pacer.priorityHigh=false;pacer.bind(launch_fixture::wait,launch_fixture::session());
  FrameBoundary boundary(h.state,sink,&pacer);
  const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
  h.fgConfig=epoch.config;h.frameSpace=h.seated.frame().space;
  h.frameSequenceOffset=68;
  const auto grant=[&](FramePacing pacing) {
    check(boundary.waitAndBegin(pacing)==XR_SUCCESS,"FG receipt: owner opens the expected runtime slot");
    auto frame=boundary.frame();
    check(h.applyFrameSequence(frame),"FG receipt: issue the real native source identity");
    h.frameGeometry.displayTime=frame.predictedDisplayTime;
    h.fgAnnouncedNative={epoch,frame.sequence,frame.predictedDisplayTime,h.frameSpace};
    boundary.setGeometryReady(true);
  };
  const auto submit=[&] {
    return boundary.submit(vr::Eye_Left,nullptr)==vr::VRCompositorError_None&&
      boundary.submit(vr::Eye_Right,nullptr)==vr::VRCompositorError_None;
  };
  fixture.fake.shouldRender=true;
  grant(FramePacing::Runtime);
  check(submit()&&h.fgSubmittedNative.sequence==69,"FG receipt: successful native stereo layer records endpoint 69");
  fixture.fake.shouldRender=false;fixture.fake.frameTime+=10;
  grant(FramePacing::Deferred);
  check(boundary.deferred()&&h.lastPublishedFrameSequence==70,"FG receipt: Turbo issued pose 70 before the runtime wait completed");
  sink.capturedEyes=0;
  check(h.fgHasSubmittedSeed(epoch),"FG receipt: a verified predecessor is available for positive generation after coverage probation");
  h.fgSeedNativeFallback(epoch);
  check(h.fgDisplayedSequence==69&&!h.fgFallbackValid,"FG receipt: issued-only pose cannot seed fallback pixels or a new watermark");
  check(submit()&&sink.capturedEyes==3&&sink.composed==1&&h.presentationCounts.emptyFrames==1,
    "FG receipt: deferred no-render accepted both eyes and ended with no second projection");
  pacer.stop();
  h.fgSeedNativeFallback(epoch);
  check(h.fgDisplayedSequence==69&&!h.fgFallbackValid,"FG receipt: zero-layer success leaves the last native submission intact");
  EdvrFgStatus status{};status.historyGeneration=epoch.history;
  auto& images=h.frameGeneration.images();
  const auto choose=[&](uint64_t previous) {
    images.ready=true;auto& batch=images.metadata;batch={};
    batch.generation=epoch.generation;batch.referenceGeneration=epoch.reference;
    batch.configGeneration=epoch.config;batch.historyGeneration=epoch.history;
    batch.previousSequence=previous;batch.currentSequence=previous+1;
    batch.previousPoseDisplayTime=200;batch.currentPoseDisplayTime=220;
    batch.multiplier=2;batch.generatedCount=1;batch.phaseMask=3;batch.uiFlags=EDVR_FG_UI_NATIVE_COVERAGE;
    return h.fgPrepareImages(status,230,10,true);
  };
  check(choose(68)==fghandoff::Images::BehindWatermark,"FG receipt: the submitted native endpoint is already behind");
  check(choose(69)==fghandoff::Images::Generated&&images.next==1,
    "FG receipt: a batch ending at the unshown pose can still interpolate from the real predecessor");
  check(choose(70)==fghandoff::Images::PreviousMismatch&&!images.next,
    "FG receipt: an unshown predecessor cannot start a generated series");
  fixture.fake.shouldRender=true;fixture.fake.endResult=XR_ERROR_RUNTIME_FAILURE;fixture.fake.frameTime+=10;
  grant(FramePacing::Runtime);
  check(!submit()&&h.fgSubmittedNative.sequence==69,"FG receipt: failed stereo end leaves the successful endpoint intact");
  auto cut=epoch;++cut.history;
  h.fgSeedNativeFallback(cut);
  check(!h.fgHasSubmittedSeed(cut)&&!h.fgDisplayedSequence&&!h.fgFallbackValid,"FG receipt: old history cannot seed a new generation");
}

// Drive the real XR owner and WARP renderer, cutting provider proof at a
// selected swapchain release before the fake runtime receives xrEndFrame.
namespace fgowner_fixture {
enum class Cut { None, History, Overlay, Coverage, Camera, Observer };
inline Cut cutAfterDraw=Cut::None;
inline unsigned releasesBeforeCut=0;
inline uint64_t historyAtEnd=0;
inline XrResult XRAPI_PTR endWithHistory(XrSession session,const XrFrameEndInfo* info) {
  historyAtEnd=fgbootstrap_fixture::provider.status.historyGeneration;
  return fgprojection_fixture::end(session,info);
}
inline XrResult releaseFailure=XR_SUCCESS;
inline unsigned failedReleases=0;
inline XrResult XRAPI_PTR release(XrSwapchain chain,const XrSwapchainImageReleaseInfo* info) {
  if(releaseFailure!=XR_SUCCESS){++failedReleases;return releaseFailure;}
  const auto result=fgprojection_fixture::release(chain,info);
  if(result==XR_SUCCESS&&releasesBeforeCut&&!--releasesBeforeCut) {
    auto& status=fgbootstrap_fixture::provider.status;
    ++status.historyGeneration;
    if(cutAfterDraw==Cut::Coverage||cutAfterDraw==Cut::Camera) {
      status.state=EDVR_FG_UNAVAILABLE;status.activeMultiplier=0;
      status.lastFailure=cutAfterDraw==Cut::Coverage?EDVR_FG_NATIVE_COVERAGE:EDVR_FG_CAMERA_REFUSAL;
    }
  }
  return result;
}

inline void ready(const fgbootstrap::Epoch& epoch) {
  auto& provider=fgbootstrap_fixture::provider;
  provider={};provider.allowed=provider.taken=true;
  auto& status=provider.status;status={sizeof(status),EDVR_NATIVE_FRAME_GENERATION_VERSION_1};
  status.generation=epoch.generation;status.configGeneration=epoch.config;status.historyGeneration=epoch.history;
  status.requestedMultiplier=status.activeMultiplier=2;status.state=EDVR_FG_READY;
}

inline void configure(NativeRuntimeHost& h) {
  h.startupOptions.separateDevice=true;h.featureFrameKnown=true;h.featureFrame.sceneReady=1;
  h.gameFrameCallMs=GetTickCount64();h.fgAvailable=true;
  for(auto& size:h.sizes) {
    size={XR_TYPE_VIEW_CONFIGURATION_VIEW};
    size.recommendedImageRectWidth=size.recommendedImageRectHeight=4;
    size.maxImageRectWidth=size.maxImageRectHeight=4;size.maxSwapchainSampleCount=1;
  }
}

inline void enable(NativeRuntimeHost& h,const fgbootstrap::Epoch& epoch) {
  configure(h);ready(epoch);
  h.fgEnabled=true;h.fgConfig=epoch.config;h.fgHistory=epoch.history;h.fgMultiplier=2;
  h.fgBootstrap.sync(epoch);h.fgBootstrap.displayNative(70);h.fgDisplayedSequence=70;
}

inline void withdraw(uint32_t reason) {
  auto& proof=fgbootstrap_fixture::provider.status;
  ++proof.historyGeneration;proof.state=EDVR_FG_UNAVAILABLE;
  proof.activeMultiplier=0;proof.lastFailure=reason;
}

inline EdvrFgBatch& endpoint(NativeRuntimeHost& h,const fgbootstrap::Epoch& epoch,bool generated) {
  auto& images=h.frameGeneration.images();auto& batch=images.metadata;
  batch.generation=epoch.generation;batch.configGeneration=epoch.config;
  batch.referenceGeneration=epoch.reference;batch.historyGeneration=epoch.history;
  batch.previousSequence=70;batch.currentSequence=71;batch.width=batch.height=4;
  batch.previousPoseDisplayTime=160;batch.currentPoseDisplayTime=180;
  batch.multiplier=2;batch.generatedCount=generated?1u:0u;batch.phaseMask=generated?3u:1u;
  for(unsigned eye=0;eye<2;++eye) {
    auto& current=batch.currentViews[eye];
    current.orientation[3]=1.f;current.position[0]=eye?.035f:-.029f;
    current.fov[0]=current.fov[3]=-.7f;current.fov[1]=current.fov[2]=.7f;
    batch.previousViews[eye]=current;batch.previousViews[eye].position[0]-=.02f;
  }
  images.ready=true;
  return batch;
}
}

template<class Check,class Seed> void runFgOwnerEpochCases(Check check,ID3D11Device* device,
    ID3D11DeviceContext* context,Seed seed) {
  using fgowner_fixture::Cut;
  enum class Present { Endpoint, FailedEnd, Committed, ImportedRepeat, OrdinaryRepeat };
  struct Trial {Cut cut;Present present=Present::Endpoint;};
  for(const auto trial:{Trial{Cut::None},Trial{Cut::None,Present::FailedEnd},Trial{Cut::History},Trial{Cut::Overlay},
                        Trial{Cut::Coverage},Trial{Cut::Coverage,Present::Committed},Trial{Cut::Camera},
                        Trial{Cut::None,Present::ImportedRepeat},Trial{Cut::History,Present::ImportedRepeat},
                        Trial{Cut::Overlay,Present::ImportedRepeat},Trial{Cut::Coverage,Present::ImportedRepeat},
                        Trial{Cut::Camera,Present::ImportedRepeat},Trial{Cut::Camera,Present::OrdinaryRepeat},
                        Trial{Cut::Observer},Trial{Cut::Observer,Present::ImportedRepeat}}) {
    const bool committed=trial.present==Present::Committed,failEnd=trial.present==Present::FailedEnd;
    const bool ordinaryRepeat=trial.present==Present::OrdinaryRepeat;
    const bool repeat=ordinaryRepeat||trial.present==Present::ImportedRepeat;
    const bool observerCut=trial.cut==Cut::Observer;
    const bool noDrawCut=trial.cut==Cut::None||observerCut;
    fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;
    fgprojection_fixture::active=&runtime;
    const Dispatch frames{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
      launch_fixture::wait,launch_fixture::beginFrame,fgowner_fixture::endWithHistory};
    {
      launch_fixture::Fixture fixture(false,&frames);auto& h=fixture.host;
      fixture.fake.shouldRender=true;
      const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
      fgowner_fixture::configure(h);fgowner_fixture::ready(epoch);
      treatment_fixture::state={};
      if(trial.cut==Cut::Overlay) {
        treatment_fixture::state.fpsSupported=treatment_fixture::state.fpsVisible=true;
        h.fpsLayerCount=2;h.fpsMaxWidth=h.fpsMaxHeight=4;
      }
      auto dispatch=fgprojection_fixture::dispatch();dispatch.releaseSwapchainImage=fgowner_fixture::release;
      auto& images=h.frameGeneration.images();
      const bool initialized=fixture.initialized&&
        h.stereo.initialize(dispatch,h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
        h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&
        (!repeat||h.frameGeneration.initializeConsumer(device,context)==S_OK)&&
        seed(h.fgFallback)&&seed(images.phases[0])&&
        (trial.cut!=Cut::Overlay||(h.menu.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&
          h.menu.independentFpsOverlay()));
      check(initialized,"FG epoch edge: fake XR and private WARP stereo images initialized");
      if(initialized) {
        h.fgEnabled=true;h.fgConfig=epoch.config;h.fgHistory=epoch.history;h.fgMultiplier=2;
        h.fgBootstrap.sync(epoch);h.fgBootstrap.displayNative(70);h.fgDisplayedSequence=70;
        h.fgFallbackValid=true;h.fgFallbackSequence=70;h.fgFallbackTime=170;
        h.fgFallbackReference=epoch.reference;h.fgFallbackSpace=h.seated.frame().space;
        h.fgSubmittedNative=h.fgOrdinaryFallback={epoch,70,h.fgFallbackTime,h.fgFallbackSpace};
        for(unsigned eye=0;eye<2;++eye)h.fgFallbackViews[eye]=h.frameGeometry.views[eye];
        const auto* ordinaryLeft=h.fgFallback.texture(vr::Eye_Left);
        const auto* importedLeft=images.phases[0].texture(vr::Eye_Left);
        images.ready=true;
        auto& b=images.metadata;
        b.generation=epoch.generation;b.referenceGeneration=epoch.reference;
        b.configGeneration=epoch.config;b.historyGeneration=epoch.history;
        b.previousSequence=70;b.currentSequence=71;b.width=b.height=4;
        b.previousPoseDisplayTime=160;b.currentPoseDisplayTime=180;
        b.multiplier=2;b.generatedCount=committed?1u:0u;b.phaseMask=committed?3u:1u;
        for(unsigned eye=0;eye<2;++eye) {
          auto& v=b.currentViews[eye];
          v.orientation[3]=1;v.position[0]=eye?.035f:-.029f;
          v.fov[0]=v.fov[3]=-.7f;v.fov[1]=v.fov[2]=.7f;
        }
        if(committed) {
          h.fgBootstrap.displayGenerated(b);
          h.fgCommittedSpace=h.fgFallbackSpace;
        }
        auto operation=h.gate.tryEnter(h.runtimeGeneration);
        const auto ownerSlot=[&] {
          h.gameFrameCallMs=GetTickCount64();
          return h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgTickOwner(operation);
        };
        if(repeat) {
          check(ownerSlot()&&runtime.ends==1&&h.fgSubmittedNative.sequence==71&&!images.ready&&
            h.fgFallback.texture(vr::Eye_Left)==importedLeft&&!h.fgOrdinaryFallback.sequence,
            "FG repeat edge: real phase 0 submission promotes the imported endpoint");
          fixture.fake.frameTime+=10;
          if(trial.cut==Cut::Overlay)++treatment_fixture::state.fps.revision;
        }
        if(ordinaryRepeat) {
          h.frameSpace=h.seated.frame().space;h.frameGeometry.displayTime=fixture.fake.frameTime-5;
          h.activeFrameSequence=72;h.fgNativePixels=true;
          for(unsigned eye=0;eye<2;++eye)h.frameViews[eye]=h.frameGeometry.views[eye];
          const bool staged=seed(h.captured)&&h.fgPendingNative.initialize(device)==S_OK&&
            h.boundary.waitAndBegin()==XR_SUCCESS;
          check(staged,"FG repeat edge: fresh ordinary capture after the imported endpoint");
          if(staged) {
            h.fgStageNativeFallback(epoch);h.gameFrameCallMs=GetTickCount64();
            check(h.fgTickOwner(operation)&&runtime.ends==2&&h.fgSubmittedNative.sequence==72&&
              h.fgOrdinaryFallback.sequence==72,"FG repeat edge: authentic native capture replaces the imported fallback");
          }
          fixture.fake.frameTime+=10;
        }
        const auto endsBefore=runtime.ends;
        fgowner_fixture::cutAfterDraw=trial.cut;
        // Two stereo releases precede the optional FPS overlay release.
        fgowner_fixture::releasesBeforeCut=noDrawCut?0u:trial.cut==Cut::Overlay?3u:2u;
        if(observerCut)h.state.setEndFrameObserver([](const XrFrameEndInfo&,void*) noexcept {
          ++fgbootstrap_fixture::provider.status.historyGeneration;
        },nullptr);
        if(failEnd)fixture.fake.endResult=XR_ERROR_RUNTIME_FAILURE;
        check(ownerSlot()&&runtime.ends==endsBefore+1&&!h.state.frameOpen()&&!fgowner_fixture::releasesBeforeCut,
          "FG epoch edge: owner renders both eyes and closes the selected slot exactly once");
        if(observerCut) {
          check(runtime.lastLayers==1&&fgowner_fixture::historyAtEnd==epoch.history&&
            fgbootstrap_fixture::provider.status.historyGeneration==epoch.history+1,
            "FG epoch edge: the runtime receives imported pixels before the end observer can change history");
          h.state.setEndFrameObserver(nullptr,nullptr);
        }
        if(repeat) {
          const bool admitted=ordinaryRepeat||noDrawCut;
          check(runtime.lastLayers==unsigned(admitted)&&h.fgRepeated==unsigned(admitted)&&
            h.fgSubmittedNative.sequence==(ordinaryRepeat?72u:71u),
            "FG repeat edge: only current imported pixels or genuine native fallback may repeat");
          if(ordinaryRepeat) {
            check(h.fgEnabled&&h.fgOrdinaryFallback.sequence==72,
              "FG repeat edge: an ordinary repeat completes independently of provider proof");
          } else if(trial.cut==Cut::Coverage) {
            check(h.fgEnabled&&!images.ready&&!h.fgBootstrap.needsEndpoint(71),
              "FG repeat edge: coverage yield does not recommit an already-presented endpoint");
            h.gameFrameCallMs=GetTickCount64();
            check(h.fgTickOwner(operation)&&!h.fgEnabled&&runtime.ends==endsBefore+1,
              "FG repeat edge: coverage withdrawal has no unsubmitted endpoint to settle");
          } else if(!noDrawCut) {
            check(!h.fgEnabled,"FG repeat edge: history or camera withdrawal returns to native pacing");
          }
        } else if(noDrawCut&&!failEnd) {
          check(runtime.lastLayers==1&&h.fgSubmittedNative.sequence==71&&h.fgDisplayedSequence==71&&
            !images.ready&&h.fgFallback.texture(vr::Eye_Left)==importedLeft,
            "FG epoch edge: successful native endpoint promotes the imported pixels and receipt");
        } else {
          const bool camera=trial.cut==Cut::Camera;
          check(runtime.lastLayers==unsigned(failEnd||camera)&&h.fgSubmittedNative.sequence==70&&
            h.fgFallback.texture(vr::Eye_Left)==ordinaryLeft&&h.fgNativePresented==0&&h.fgRepeated==unsigned(camera),
            "FG epoch edge: a rejected or failed endpoint preserves ordinary pixels and never publishes its receipt");
          if(camera&&runtime.lastLayers)
            check(runtime.submitted[0][0].pose.position.x==h.fgFallbackViews[0].pose.position.x,
              "FG epoch edge: camera withdrawal submits the ordinary native pose");
        }
        if(!repeat&&trial.cut==Cut::Coverage) {
          check(images.ready&&h.fgBootstrap.needsEndpoint(71)==committed&&
            images.phases[0].texture(vr::Eye_Left)==importedLeft,
            "FG epoch edge: a coverage cut preserves private B and any existing commitment through the empty end");
          fixture.fake.frameTime+=10;h.gameFrameCallMs=GetTickCount64();
          check(h.fgTickOwner(operation)&&!h.fgEnabled&&!images.ready&&!h.state.frameOpen()&&
            runtime.ends==1u+unsigned(committed)&&h.fgSubmittedNative.sequence==(committed?71u:70u),
            "FG epoch edge: coverage withdrawal settles only previously committed B before handing back native pacing");
          check(!h.fgTickOwner(operation)&&runtime.ends==1u+unsigned(committed),
            "FG epoch edge: coverage withdrawal cannot settle B a second time");
        }
      }
      check(h.stereo.drain()==XR_SUCCESS&&h.stereo.shutdown()==XR_SUCCESS,
        "FG epoch edge: WARP draw and fake swapchains drain");
    }
    fgprojection_fixture::active=nullptr;
    fgbootstrap_fixture::provider={};
    treatment_fixture::state={};
  }
}

// Present a generated layer through the owner, complete C across the cut,
// then inspect the native B layer actually delivered to the fake runtime.
template<class Check,class Seed> void runFgCommittedCoverageCase(Check check,ID3D11Device* device,
    ID3D11DeviceContext* context,Seed seed) {
  fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;
  fgprojection_fixture::active=&runtime;
  const Dispatch frames{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
    launch_fixture::wait,launch_fixture::beginFrame,fgprojection_fixture::end};
  {
    launch_fixture::Fixture fixture(false,&frames);auto& h=fixture.host;
    const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
    fgowner_fixture::enable(h,epoch);
    fixture.fake.shouldRender=true;
    auto& images=h.frameGeneration.images();
    constexpr uint32_t endpointColors[2]{0xff0000ffu,0xff00ff00u};
    constexpr uint32_t phaseColors[2]{0xffff0000u,0xffffffffu};
    constexpr uint32_t nextSourceColors[2]{0xffffff00u,0xff00ffffu};
    const bool initialized=fixture.initialized&&
      h.stereo.initialize(fgprojection_fixture::dispatch(),h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
      h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&
      seed(images.phases[0],true,endpointColors)&&seed(images.phases[1],true,phaseColors)&&
      seed(h.captured,true,nextSourceColors)&&h.fgPendingNative.initialize(device)==S_OK;
    check(initialized,"FG coverage Submit race: distinct private stereo images for B, its phase, and C");
    if(initialized) {
      fgowner_fixture::endpoint(h,epoch,true);
      images.next=1;
      h.pumpEvents();h.pumpEvents();
      check(runtime.ends==1&&runtime.lastLayers==1&&h.fgGeneratedPresented==1&&h.fgBootstrap.needsEndpoint(71),
        "FG coverage Submit race: a successful generated layer commits B");
      for(unsigned eye=0;eye<2;++eye) {
        const auto& view=runtime.submitted[0][eye];
        if(runtime.lastLayers==1)
          check(fgprojection_fixture::pixel(view.subImage.swapchain,1,1)==phaseColors[eye],
            "FG coverage Submit race: generated slot used the phase image of each eye");
      }

      h.frameSpace=h.seated.frame().space;h.frameGeometry.displayTime=fixture.fake.frameTime;
      h.activeFrameSequence=72;h.fgNativePixels=true;
      for(unsigned eye=0;eye<2;++eye)h.frameViews[eye]=h.frameGeometry.views[eye];
      const auto completed=h.fgCompleteNativePair([&] {
        fgowner_fixture::withdraw(EDVR_FG_NATIVE_COVERAGE);
        // Both ordinary eye copies are already present on the fake owner.
        return S_OK;
      });
      check(completed==vr::VRCompositorError_None&&images.ready&&h.fgBootstrap.needsEndpoint(71),
        "FG coverage Submit race: the second eye sees the cut and preserves the earlier commitment");
      fixture.fake.frameTime+=10;h.gameFrameCallMs=GetTickCount64();
      h.pumpEvents();
      check(runtime.ends==2&&runtime.lastLayers==1&&h.fgNativePresented==1&&h.fgSubmittedNative.sequence==71&&
        h.fgSubmittedNative.epoch==epoch&&!h.fgEnabled&&!h.state.frameOpen()&&!images.ready,
        "FG coverage Submit race: submit native B once before retiring the old images");
      if(runtime.ends==2&&runtime.lastLayers==1) {
        for(unsigned eye=0;eye<2;++eye) {
          const auto& view=runtime.submitted[0][eye];
          const float expectedX=eye?.035f:-.029f;
          check(view.pose.position.x==expectedX&&
            fgprojection_fixture::pixel(view.subImage.swapchain,1,1)==endpointColors[eye],
            "FG coverage Submit race: settling B uses its own view and phase-zero pixels for each eye");
        }
      }
      h.pumpEvents();
      check(runtime.ends==2&&h.fgNativePresented==1,
        "FG coverage Submit race: another owner tick cannot resubmit B");
    }
    check(h.stereo.drain()==XR_SUCCESS&&h.stereo.shutdown()==XR_SUCCESS,
      "FG coverage Submit race: fake swapchains drain");
  }
  fgprojection_fixture::active=nullptr;
  fgbootstrap_fixture::provider={};
}

// Each prepared stereo route must stop at a hard runtime error. A positive
// pending-loss result still permits exactly one empty end of the real slot.
template<class Check,class Seed> void runFgStereoFailureCases(Check check,ID3D11Device* device,
    ID3D11DeviceContext* context,Seed seed) {
  enum class Scene {Imported, Fallback, Camera, Coverage};
  for(const auto scene:{Scene::Imported,Scene::Fallback,Scene::Camera,Scene::Coverage})
    for(const auto failure:{XR_ERROR_SESSION_LOST,XR_SESSION_LOSS_PENDING}) {
      fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;
      fgprojection_fixture::active=&runtime;
      {
        launch_fixture::Fixture fixture;auto& h=fixture.host;
        auto dispatch=fgprojection_fixture::dispatch();dispatch.releaseSwapchainImage=fgowner_fixture::release;
        const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
        fgowner_fixture::enable(h,epoch);
        fixture.fake.shouldRender=true;
        auto& images=h.frameGeneration.images();
        const bool imported=scene==Scene::Imported||scene==Scene::Coverage;
        const bool initialized=fixture.initialized&&
          h.stereo.initialize(dispatch,h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
          h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&
          seed(imported?images.phases[0]:h.fgFallback);
        check(initialized,"FG stereo failure: fake swapchains and stereo source initialized");
        if(initialized) {
          if(imported) {
            const auto& batch=fgowner_fixture::endpoint(h,epoch,scene==Scene::Coverage);
            if(scene==Scene::Coverage) {
              h.fgBootstrap.displayGenerated(batch);
              h.fgCommittedSpace=h.seated.frame().space;
            }
          } else {
            h.fgFallbackValid=true;h.fgFallbackSequence=70;h.fgFallbackTime=180;
            h.fgFallbackReference=epoch.reference;h.fgFallbackSpace=h.seated.frame().space;
            h.fgOrdinaryFallback={epoch,70,h.fgFallbackTime,h.fgFallbackSpace};
            for(unsigned eye=0;eye<2;++eye) {
              auto& view=h.fgFallbackViews[eye];view=h.frameGeometry.views[eye];view.type=XR_TYPE_VIEW;
            }
          }
          h.pumpEvents(); // leave a real begun XR slot open
          check(h.state.frameOpen()&&fixture.fake.beginCalls==1,"FG stereo failure: owner opened one real slot");
          if(scene==Scene::Coverage)fgowner_fixture::withdraw(EDVR_FG_NATIVE_COVERAGE);
          if(scene==Scene::Camera)fgowner_fixture::withdraw(EDVR_FG_CAMERA_REFUSAL);
          fgowner_fixture::releaseFailure=failure;fgowner_fixture::failedReleases=0;
          h.gameFrameCallMs=GetTickCount64();
          h.pumpEvents();
          const unsigned expectedEnds=failure==XR_SESSION_LOSS_PENDING?1u:0u;
          check(fgowner_fixture::failedReleases==1&&h.serviceFailed&&!h.fgEnabled&&h.boundary.failed()&&
            h.boundary.lastResult()==failure&&fixture.fake.endCalls==expectedEnds&&!fixture.fake.lastLayers&&
            !h.fgNativePresented&&!h.fgGeneratedPresented,
            "FG stereo failure: loss stops drawing and only pending loss closes the slot empty");
          check(h.boundary.drain()==failure&&fixture.fake.endCalls==expectedEnds,
            "FG stereo failure: the shutdown drain cannot issue another end");
          fgowner_fixture::releaseFailure=XR_SUCCESS;
        }
        check(h.stereo.drain()==XR_SUCCESS&&h.stereo.shutdown()==XR_SUCCESS,
          "FG stereo failure: fake swapchains drain");
      }
      fgprojection_fixture::active=nullptr;
      fgbootstrap_fixture::provider={};
    }
}

// Inject the qualified success code at wait and at begin in each FG route
// that can open a slot. The credit must be cancelled on that same owner tick.
template<class Check,class Seed> void runFgPendingLossCases(Check check,ID3D11Device* device,Seed seed) {
  enum class Route {Owner, Coverage, Handoff};
  for(const auto route:{Route::Owner,Route::Coverage,Route::Handoff})
    for(const bool fromWait:{true,false}) {
      launch_fixture::Fixture fixture;auto& h=fixture.host;
      const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
      fgowner_fixture::enable(h,epoch);
      fixture.fake.shouldRender=true;
      const bool initialized=fixture.initialized&&
        h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK;
      check(initialized,"FG pending loss: fake runtime and provider initialized");
      if(initialized) {
        if(route==Route::Coverage) {
          const bool seeded=seed(h.frameGeneration.images().phases[0]);
          check(seeded,"FG pending loss: committed B owns both endpoint images");
          if(!seeded)continue;
          h.fgBootstrap.displayGenerated(fgowner_fixture::endpoint(h,epoch,true));
          h.fgCommittedSpace=h.seated.frame().space;
          fgowner_fixture::withdraw(EDVR_FG_NATIVE_COVERAGE);
        }
        if(route==Route::Handoff) {
          auto pose=h.poses.read();pose.sequence=h.activeFrameSequence=72;pose.posesAvailable=true;
          check(h.poses.publish(pose),"FG pending loss: native handoff has a live source credit");
          h.fgNativeOutstanding=true;h.fgAcceptedEyes=1;h.frameSpace=h.seated.frame().space;
          fgowner_fixture::withdraw(EDVR_FG_CAMERA_REFUSAL);
        }
        auto credit=std::make_shared<NativeFgCreditRequest>();h.fgCredit=credit;
        struct EndObservation { const NativeRuntimeHost& host; bool beforeFatal=false; } observation{h};
        h.state.setEndFrameObserver([](const XrFrameEndInfo&,void* context) noexcept {
          auto& observed=*static_cast<EndObservation*>(context);
          observed.beforeFatal=!observed.host.serviceFailed&&observed.host.fgCredit&&!observed.host.fgCredit->done;
        },&observation);
        if(fromWait)fixture.fake.waitResult=XR_SESSION_LOSS_PENDING;
        else fixture.fake.beginResult=XR_SESSION_LOSS_PENDING;
        h.gameFrameCallMs=GetTickCount64();
        h.pumpEvents();
        check(fixture.fake.waitCalls==1&&fixture.fake.beginCalls==1&&fixture.fake.endCalls==1&&
          !fixture.fake.lastLayers&&!h.state.frameOpen()&&h.state.lifecycle()==Lifecycle::LossPending&&
          h.boundary.lastResult()==XR_SESSION_LOSS_PENDING&&h.serviceFailed&&!h.fgEnabled&&!h.fgResumedNative&&
          observation.beforeFatal&&!h.fgCredit&&credit->done&&!credit->success,
          "FG pending loss: matching empty end precedes fatal publication and credit cancellation");
        h.pumpEvents();
        check(fixture.fake.waitCalls==1&&fixture.fake.beginCalls==1&&fixture.fake.endCalls==1,
          "FG pending loss: later owner pump issues no further frame calls");
        h.state.setEndFrameObserver(nullptr,nullptr);
      }
      fgbootstrap_fixture::provider={};
    }
}

template<class Check,class Seed> void runFgSeedActivationCase(Check check,ID3D11Device* device,Seed seed,bool resubmit) {
  launch_fixture::Fixture fixture;auto& h=fixture.host;
  const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
  fgowner_fixture::configure(h);fgowner_fixture::ready(epoch);
  h.featureFrame.resubmitEnabled=resubmit;
  auto& capture=resubmit?h.previousPair:h.captured;
  Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
  DXGI_ADAPTER_DESC desc{};
  const bool initialized=fixture.initialized&&SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi)))&&
    SUCCEEDED(dxgi->GetAdapter(&adapter))&&SUCCEEDED(adapter->GetDesc(&desc))&&
    h.graphics.initializeExisting(device,desc.AdapterLuid,D3D_FEATURE_LEVEL_11_0)==S_OK&&
    h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&seed(capture,false);
  check(initialized,"FG seed activation: native device and left-only captured source");
  if(initialized) {
    h.frameSpace=h.seated.frame().space;h.activeFrameSequence=70;h.temporalFrameEyes=3;
    for(unsigned eye=0;eye<2;++eye)h.frameViews[eye]=h.frameGeometry.views[eye];
    h.fgSubmittedNative={epoch,70,h.frameGeometry.displayTime,h.frameSpace};
    if(resubmit) {
      h.previousPairValid=true;h.previousPairSequence=70;h.previousPairTime=h.frameGeometry.displayTime;
      h.previousSpace=h.frameSpace;h.previousReference=epoch.reference;
      for(unsigned eye=0;eye<2;++eye)h.previousViews[eye]=h.frameViews[eye];
    }
    auto operation=h.gate.tryEnter(h.runtimeGeneration);
    const bool stayedNative=!h.fgTickOwner(operation)&&!h.fgEnabled&&!h.state.frameOpen();
    check(stayedNative&&!h.fgFallbackValid&&h.fgDisplayedSequence==70,
      resubmit?"FG seed activation: retained pair missing right eye keeps ordinary pacing":
        "FG seed activation: live capture missing right eye keeps ordinary pacing");
    if(stayedNative) {
      check(seed(capture),"FG seed activation: both eyes of the submitted source are now available");
      h.gameFrameCallMs=GetTickCount64();
      check(h.fgTickOwner(operation)&&h.fgEnabled&&h.fgFallbackValid&&h.fgFallbackSequence==70&&
        h.fgFallback.texture(vr::Eye_Left)&&h.fgFallback.texture(vr::Eye_Right),
        resubmit?"FG seed activation: matching retained stereo pair enables independent pacing":
          "FG seed activation: complete live capture enables independent pacing");
    }
  }
  check(h.frameGeneration.close(2000)==S_OK,"FG seed activation: fake provider closes");
  fgbootstrap_fixture::provider={};
}

template<class Check,class Seed> void runFgCoverageEndpointCases(Check check,Seed seed) {
  enum class Trial {Committed,MidPhaseCut,NoCommit,NoRender,FailedEnd,ChangedDuringDraw,OtherCut,OtherReason,OtherReference};
  for(auto trial:{Trial::Committed,Trial::MidPhaseCut,Trial::NoCommit,Trial::NoRender,Trial::FailedEnd,Trial::ChangedDuringDraw,Trial::OtherCut,Trial::OtherReason,Trial::OtherReference}) {
    launch_fixture::Fixture fixture;auto& h=fixture.host;
    auto& images=h.frameGeneration.images();
    if(!seed(images.phases[0])){check(false,"FG coverage: endpoint texture fixture");return;}
    const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
    auto& b=images.metadata;
    b={};b.generation=epoch.generation;b.configGeneration=epoch.config;b.historyGeneration=epoch.history;
    b.referenceGeneration=epoch.reference;b.multiplier=2;b.generatedCount=1;b.phaseMask=3;b.uiFlags=EDVR_FG_UI_NATIVE_COVERAGE;
    b.previousSequence=70;b.currentSequence=71;b.previousPoseDisplayTime=160;b.currentPoseDisplayTime=180;
    b.width=b.height=4;
    for(unsigned eye=0;eye<2;++eye) {
      h.sizes[eye].recommendedImageRectWidth=h.sizes[eye].recommendedImageRectHeight=4;
      b.currentViews[eye].orientation[3]=1;b.currentViews[eye].position[0]=eye?.035f:-.029f;
      b.currentViews[eye].fov[0]=b.currentViews[eye].fov[3]=-.7f;b.currentViews[eye].fov[1]=b.currentViews[eye].fov[2]=.7f;
    }
    images.ready=true;h.fgConfig=epoch.config;h.fgHistory=epoch.history;h.fgMultiplier=2;
    h.fgBootstrap.sync(epoch);h.fgBootstrap.displayNative(70);h.fgDisplayedSequence=70;
    fixture.fake.shouldRender=trial!=Trial::NoCommit;
    XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    projection.space=h.seated.frame().space;projection.viewCount=2;projection.views=views;
    check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&projection,edvr::NativePresentationKind::Generated,&b)==XR_SUCCESS&&
      h.fgBootstrap.needsEndpoint(71)==fixture.fake.shouldRender,
      "FG coverage: only an actual layer-bearing generated submission commits native B");
    EdvrFgStatus cut{};cut.generation=epoch.generation;cut.configGeneration=epoch.config;
    cut.requestedMultiplier=2;cut.state=EDVR_FG_UNAVAILABLE;cut.lastFailure=EDVR_FG_NATIVE_COVERAGE;
    cut.historyGeneration=epoch.history+1;
    if(trial==Trial::OtherCut)++cut.historyGeneration;
    if(trial==Trial::OtherReason)cut.lastFailure=0;
    if(trial==Trial::OtherReference)++b.referenceGeneration;
    auto confirm=[&] {return h.fgCoverageWithdrawal(cut);};
    fixture.fake.shouldRender=trial!=Trial::NoRender;fixture.fake.frameTime+=10;
    if(trial==Trial::FailedEnd)fixture.fake.endResult=XR_ERROR_RUNTIME_FAILURE;
    unsigned draws=0;
    auto render=[&](const XrView (&endpoint)[2],XrTime time,const EyeCapture& pixels,XrCompositionLayerProjection& layer) {
      ++draws;layer=projection;
      check(time==180&& &pixels==&images.phases[0]&&endpoint[0].pose.position.x==b.currentViews[0].position[0]&&
        endpoint[1].pose.position.x==b.currentViews[1].position[0],"FG coverage: settle the private whole native B with both original poses");
      if(trial==Trial::ChangedDuringDraw)++cut.historyGeneration;
      return XR_SUCCESS;
    };
    if(trial==Trial::MidPhaseCut) {
      const auto prior=fixture.fake.endCalls;
      check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgYieldCoverageSlot(cut)&&fixture.fake.endCalls==prior+1&&
        h.boundary.frame().status==FrameStatus::NoRender&&h.fgBootstrap.needsEndpoint(71),
        "FG coverage: loss during a later generated draw closes that slot empty and preserves the already committed native B");
      fixture.fake.frameTime+=10;
    }
    const auto before=fixture.fake.endCalls;
    const auto result=h.fgSettleCoverageEndpoint(confirm,render);
    if(trial==Trial::Committed||trial==Trial::MidPhaseCut) {
      check(result==XR_SUCCESS&&draws==1&&fixture.fake.endCalls==before+1&&h.fgSubmittedNative.sequence==71&&
        h.fgSubmittedNative.epoch==epoch&&!h.fgBootstrap.needsEndpoint(71)&&h.fgNativePresented==1,
        "FG coverage: successful native B end settles the exact previous-epoch commitment once");
      check(h.fgSettleCoverageEndpoint(confirm,render)==XR_SUCCESS&&draws==1&&fixture.fake.endCalls==before+1,
        "FG coverage: a settled endpoint cannot end a second runtime slot");
    } else {
      check((result==XR_ERROR_RUNTIME_FAILURE)==(trial==Trial::FailedEnd)&&h.fgDisplayedSequence==70&&
        !h.fgSubmittedNative.sequence&&!h.fgNativePresented&&
        draws==unsigned(trial==Trial::ChangedDuringDraw||trial==Trial::FailedEnd),
        "FG coverage: uncommitted, no-render, failed, superseded or unrelated cuts cannot advance the watermark");
      if(trial==Trial::ChangedDuringDraw)check(fixture.fake.endCalls==before+1&&h.boundary.frame().status==FrameStatus::NoRender,
        "FG coverage: a superseding cut during the draw closes the prepared slot empty");
    }
  }
}

// Use the real frame boundary and local eye captures. The render callback
// observes which native pair the owner selects without creating swapchains.
template<class Check,class Seed> void runFgCameraWithdrawalCases(Check check,Seed seed) {
  enum class Trial { Pending, CompletedAfterCut, Retained, Stale, MissingRight, OriginChangedDuringDraw, NoRender };
  for(auto trial:{Trial::Pending,Trial::CompletedAfterCut,Trial::Retained,Trial::Stale,
                 Trial::MissingRight,Trial::OriginChangedDuringDraw,Trial::NoRender}) {
    launch_fixture::Fixture fixture;auto& h=fixture.host;
    const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
    h.fgConfig=epoch.config;h.fgHistory=epoch.history;h.fgMultiplier=2;h.fgEnabled=true;
    h.fgBootstrap.sync(epoch);h.fgBootstrap.displayNative(70);h.fgDisplayedSequence=70;
    h.startupOptions.separateDevice=true;h.featureFrameKnown=true;h.featureFrame.sceneReady=1;
    fixture.fake.shouldRender=trial!=Trial::NoRender;
    const auto space=h.seated.frame().space;
    const auto sourceTime=fixture.fake.frameTime-(trial==Trial::Stale?31:20); // 2x, 10 ticks per display slot.
    const bool retained=trial==Trial::Retained;
    const auto sequence=retained?70u:71u;
    auto& capture=retained?h.fgFallback:h.fgPendingNative;
    if(!seed(capture,trial!=Trial::MissingRight)){check(false,"FG camera withdrawal: native texture fixture");return;}

    auto nativeEpoch=epoch;
    if(trial==Trial::CompletedAfterCut) {
      ++nativeEpoch.history;
      h.fgBootstrap.sync(nativeEpoch);h.activeFrameSequence=sequence;
    }
    auto& views=retained?h.fgFallbackViews:h.fgPendingNativePose.views;
    for(unsigned eye=0;eye<2;++eye) {
      views[eye]=h.frameGeometry.views[eye];
      views[eye].pose.position.x=eye?.035f:-.029f;
    }
    if(retained) {
      h.fgFallbackValid=true;h.fgFallbackTime=sourceTime;h.fgFallbackSpace=space;
      h.fgFallbackSequence=sequence;h.fgFallbackReference=epoch.reference;
      h.fgOrdinaryFallback={nativeEpoch,sequence,sourceTime,space};
    } else {
      auto& pending=h.fgPendingNativePose;
      pending.epoch=nativeEpoch;pending.sequence=sequence;pending.time=sourceTime;pending.space=space;
      h.fgBootstrap.completeNative(sequence);
    }
    EdvrFgStatus cut{sizeof(EdvrFgStatus),EDVR_NATIVE_FRAME_GENERATION_VERSION_1};
    cut.generation=epoch.generation;cut.configGeneration=epoch.config;cut.historyGeneration=epoch.history+1;
    cut.requestedMultiplier=2;cut.state=EDVR_FG_UNAVAILABLE;cut.lastFailure=EDVR_FG_CAMERA_REFUSAL;
    auto confirm=[&]{return h.fgCameraWithdrawal(cut);};
    XrCompositionLayerProjectionView projectionViews[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
      {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    unsigned draws=0;
    const auto render=[&](const XrView (&selected)[2],XrTime time,const EyeCapture& eyes,XrCompositionLayerProjection& layer) {
      ++draws;
      check(time==sourceTime&& &eyes==&capture&&eyes.texture(vr::Eye_Left)&&eyes.texture(vr::Eye_Right)&&
        selected[0].pose.position.x==-.029f&&selected[1].pose.position.x==.035f,
        "FG camera withdrawal: both eyes still use the selected native pair and its original poses");
      layer.space=space;layer.viewCount=2;layer.views=projectionViews;
      if(trial==Trial::OriginChangedDuringDraw)
        check(h.poses.resetOrigin(h.compositorGeneration),"FG camera withdrawal: invalidate the origin during replacement");
      return XR_SUCCESS;
    };
    h.gameFrameCallMs=GetTickCount64();
    check(fixture.initialized&&h.boundary.waitAndBegin()==XR_SUCCESS&&confirm(),
      "FG camera withdrawal: same owner and configuration open one real slot");
    const auto slot=h.boundary.frame();
    const auto result=h.fgFillCameraWithdrawal(cut,confirm,render);
    const bool rescue=trial==Trial::Pending||trial==Trial::CompletedAfterCut||retained;
    check(result==XR_SUCCESS&&draws==unsigned(rescue||trial==Trial::OriginChangedDuringDraw)&&
      h.boundary.frame().sequence==slot.sequence&&!h.presentationCounts.generatedFrames,
      "FG camera withdrawal: replacement reuses the open frame and never submits a generated image");
    if(rescue) {
      check(fixture.fake.endCalls==1&&h.boundary.frame().status==FrameStatus::Ended&&
        h.presentationCounts.nativeFrames==unsigned(!retained)&&h.presentationCounts.repeatedFrames==unsigned(retained)&&
        !h.presentationCounts.emptyFrames,
        "FG camera withdrawal: a verified pair presents once with the correct native or repeat receipt");
    } else {
      if(h.state.frameOpen())check(h.fgEndPrepared(nullptr,edvr::NativePresentationKind::Empty)==XR_SUCCESS,
        "FG camera withdrawal: the owner closes the unfilled slot normally");
      check(fixture.fake.endCalls==1&&h.boundary.frame().status==FrameStatus::NoRender&&
        !h.presentationCounts.nativeFrames&&!h.presentationCounts.repeatedFrames&&h.presentationCounts.emptyFrames==1,
        "FG camera withdrawal: stale, incomplete or invalidated eyes yield exactly one empty submission");
    }
  }
}

template<class Check> void runFgBootstrapCases(Check check) {
  runFgLatePhaseCases(check);
  runFgSubmittedEndpointCases(check);
  using Microsoft::WRL::ComPtr;
  using namespace fgbootstrap_fixture;
  {
    launch_fixture::Fixture observed;auto& h=observed.host;
    EndFrameInfo info;info.layers=true;info.shouldRender=true;
    h.endFrameReturned(info); // The ordinary native successful-end seam.
    h.frameWithheld=true;h.endFrameReturned(info);
    info.background=true;h.endFrameReturned(info);
    info.background=false;info.result=XR_ERROR_RUNTIME_FAILURE;h.endFrameReturned(info);
    check(h.presentationCounts.sequence==4&&h.presentationCounts.nativeFrames==1&&
      h.presentationCounts.repeatedFrames==1&&h.presentationCounts.backgroundFrames==1&&
      h.presentationCounts.failedFrames==1&&!h.presentationCounts.generatedFrames&&!h.fgPresentationGeneration,
      "presentation: native observer separates native/replay/loading/failed stereo frames");
    h.frameWithheld=false;h.fgEnabled=true;h.fgMultiplier=2;
    observed.fake.shouldRender=true;
    XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space=h.seated.frame().space;layer.viewCount=2;layer.views=views;
    check(h.boundary.waitAndBegin()==XR_SUCCESS&&
      h.fgEndPrepared(&layer,edvr::NativePresentationKind::Generated)==XR_SUCCESS&&
      h.presentationCounts.generatedFrames==1&&observed.fake.endCalls==1,
      "presentation: one actual successful generated xrEndFrame counts once, not once per eye");
    observed.fake.frameTime+=10;observed.fake.shouldRender=false;
    check(h.boundary.waitAndBegin()==XR_SUCCESS&&
      h.fgEndPrepared(&layer,edvr::NativePresentationKind::Generated)==XR_SUCCESS&&
      h.presentationCounts.generatedFrames==1&&h.presentationCounts.emptyFrames==1,
      "presentation: shouldRender false cannot fabricate generated output");
    observed.fake.frameTime+=10;observed.fake.shouldRender=true;observed.fake.endResult=XR_ERROR_RUNTIME_FAILURE;
    check(h.boundary.waitAndBegin()==XR_SUCCESS&&
      h.fgEndPrepared(&layer,edvr::NativePresentationKind::Generated)==XR_ERROR_RUNTIME_FAILURE&&
      h.presentationCounts.generatedFrames==1&&h.presentationCounts.failedFrames==2&&observed.fake.endCalls==3,
      "presentation: refused xrEndFrame increments failure only, not generated count");
    check(h.timing.publishPresentation(h.presentationCounts)==S_FALSE,
      "presentation: missing optional timing capability remains unavailable without disrupting XR");
    h.fgEnabled=false;info.result=XR_SUCCESS;h.endFrameReturned(info);
    check(h.presentationCounts.nativeFrames==2&&h.presentationCounts.generatedFrames==1&&
      !h.presentationCounts.fgEnabled&&h.fgPresentationGeneration==h.runtimeGeneration,
      "presentation: warm Off and generated ends share cumulative owner counters across the mode switch");
  }
  {
    launch_fixture::Fixture resumed;resumed.fake.shouldRender=true;
    ResumeSink sink;FrameBoundary boundary(resumed.host.state,sink);
    check(!boundary.resumeNativeCredit({},1,true),"FG handoff: closed slot refuses a native credit");
    for(unsigned mask:{0u,1u,2u}) {
      ++resumed.fake.frameTime;
      check(boundary.waitAndBegin()==XR_SUCCESS,"FG handoff: real runtime slot");
      const auto slot=boundary.frame();auto stale=slot;--stale.sequence;
      bool foreign=true;std::thread other([&]{foreign=boundary.resumeNativeCredit(slot,mask,true);});other.join();
      check(!foreign&&!boundary.resumeNativeCredit(stale,mask,true)&&!boundary.resumeNativeCredit(slot,3,true),
        "FG handoff: wrong owner, stale slot and already complete stereo pair refused");
      check(boundary.resumeNativeCredit(slot,mask,true)&&!boundary.resumeNativeCredit(slot,mask,true),
        "FG handoff: exactly one adoption of zero, left or right real eye");
      sink.capturedEyes=0;const auto count=sink.finished;const auto ends=resumed.fake.endCalls;
      for(unsigned eye=0;eye<2;++eye)if(!(mask&(1u<<eye)))
        check(boundary.submit(vr::EVREye(eye),nullptr)==vr::VRCompositorError_None,"FG handoff: remaining native eye accepted");
      check(sink.capturedEyes==(3u^mask)&&sink.finished==count+1&&resumed.fake.endCalls==ends+1,
        "FG handoff: ordinary compose presents once without recapturing the admitted eye");
    }
    check(boundary.waitAndBegin()==XR_SUCCESS&&boundary.resumeNativeCredit(boundary.frame(),1,true),
      "FG handoff: prepare a native pair whose final consumer copy fails");
    sink.composedResult=XR_ERROR_RUNTIME_FAILURE;const auto count=sink.finished;
    check(boundary.submit(vr::Eye_Right,nullptr)==vr::VRCompositorError_InvalidTexture&&boundary.failed()&&sink.finished==count,
      "FG handoff: copy failure rejects second eye with no successful stereo receipt");
  }
  {
    launch_fixture::Fixture pose;auto& h=pose.host;
    const XrPosef origin{{0,0,0,1},{3,4,5}};
    check(h.seated.setOrigin(origin)==XR_SUCCESS,"FG plugin: distinct seated origin");
    pose.fake.head={{0,1,0,0},{4,6,8}};
    EdvrFgBatch b{};b.multiplier=3;b.previousPoseDisplayTime=100;b.currentPoseDisplayTime=130;
    for(const XrTime instant:{fgschedule::phaseTime(b,1),fgschedule::phaseTime(b,0),XrTime(95)}) {
      const auto before=pose.fake.locates;
      XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
      const auto* head=h.fgLocatePluginHead(h.seated.frame(),instant,location);
      check(head&&head->position.x==1&&head->position.y==2&&head->position.z==3&&head->orientation.y==1&&
        pose.fake.locates==before+1&&pose.fake.sampleTime==instant&&pose.fake.argumentsValid,
        "FG plugin: one genuine VIEW locate at the phase, endpoint or retained repeat time in the eyes' seated origin");
    }
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    pose.fake.flags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    check(!h.fgLocatePluginHead(h.seated.frame(),110,location),"FG plugin: partial tracking supplies no update pose");
    pose.fake.flags=launch_fixture::tracked;pose.fake.rejectTime=110;
    check(!h.fgLocatePluginHead(h.seated.frame(),110,location),"FG plugin: rejected historical locate supplies no update pose");
  }
  {
    launch_fixture::Fixture transfer;auto& h=transfer.host;
    unsigned receives=0;
    const auto receive=[&]{++receives;return S_OK;};
    h.fgNativePixels=true;h.frameWithheld=true;
    check(h.fgCompleteNativePair(receive)==vr::VRCompositorError_None&&!receives,"FG transfer: withheld pair never attempts the pending copy");
    h.frameWithheld=false;h.fgNativePixels=false;
    check(h.fgCompleteNativePair(receive)==vr::VRCompositorError_None&&!receives,"FG transfer: no-pixel pair never attempts the pending copy");
    h.fgNativePixels=true;
    check(h.fgCompleteNativePair(receive)==vr::VRCompositorError_None&&receives==1&&!h.serviceFailed,
      "FG transfer: successful pixel receive admits the second eye");
  }
  for(HRESULT failure:{HRESULT(WAIT_TIMEOUT),HRESULT(DXGI_ERROR_DEVICE_REMOVED)}) {
    launch_fixture::Fixture transfer;auto& h=transfer.host;
    h.fgNativePixels=true;h.fgEnabled=true;h.timingFrameActive=true;h.timingFrameMask=1;
    const auto before=h.compositorSubmits;
    h.frameGeneration.bindOwner();h.frameGeneration.images().ready=true;
    const auto result=h.fgCompleteNativePair([&]{return failure;});
    check(result==vr::VRCompositorError_InvalidTexture&&h.serviceFailed&&h.lastCompositorResult==XR_ERROR_RUNTIME_FAILURE&&
      !h.fgEnabled&&!h.frameGeneration.images().ready&&!h.timingFrameActive&&!h.timingFrameMask&&h.compositorSubmits==before,
      "FG transfer: timeout or fault rejects the second eye, stops the failed session and retires incomplete timing");
  }
  ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
  const auto create=systemD3D11CreateDevice();
  check(create&&SUCCEEDED(create(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context)),"FG bootstrap: WARP device");
  if(!device)return;
  runFgComposedProjectionCases(check,device.Get(),context.Get());
  runFgFpsCases(check,device.Get(),context.Get());
  ComPtr<ID3D11Device> producer;ComPtr<ID3D11DeviceContext> producerContext;
  check(SUCCEEDED(create(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&producer,nullptr,&producerContext)),"FG bootstrap: separate producer device");
  if(!producer)return;
  D3D11_TEXTURE2D_DESC td{};td.Width=td.Height=4;td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
  td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
  ComPtr<ID3D11Texture2D> sources[2];
  check(SUCCEEDED(producer->CreateTexture2D(&td,nullptr,&sources[0]))&&SUCCEEDED(producer->CreateTexture2D(&td,nullptr,&sources[1])),"FG bootstrap: distinct native eyes");
  if(!sources[0]||!sources[1])return;
  const auto seedNative=[&](EyeCapture& capture,bool right=true,const uint32_t* colors=nullptr) {
    if(FAILED(capture.initialize(producer.Get())))return false;
    for(unsigned eye=0;eye<(right?2u:1u);++eye) {
      if(colors) {
        uint32_t pixels[16];std::fill_n(pixels,16,colors[eye]);
        producerContext->UpdateSubresource(sources[eye].Get(),0,nullptr,pixels,16,0);
      }
      const vr::Texture_t texture{sources[eye].Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
      if(capture.capture(vr::EVREye(eye),&texture)!=vr::VRCompositorError_None)return false;
    }
    return true;
  };
  runFgOwnerEpochCases(check,producer.Get(),producerContext.Get(),seedNative);
  runFgCommittedCoverageCase(check,producer.Get(),producerContext.Get(),seedNative);
  runFgStereoFailureCases(check,producer.Get(),producerContext.Get(),seedNative);
  runFgPendingLossCases(check,producer.Get(),seedNative);
  for(bool resubmit:{false,true})runFgSeedActivationCase(check,producer.Get(),seedNative,resubmit);
  runFgCoverageEndpointCases(check,seedNative);
  runFgCameraWithdrawalCases(check,seedNative);
  launch_fixture::Fixture fixture;auto& h=fixture.host;
  ExclusiveExecutor executor; // This fixture alone owns both WARP context roles.
  check(fixture.initialized&&SUCCEEDED(h.captured.initializeShared(producer.Get(),device.Get(),&executor))&&SUCCEEDED(h.fgFallback.initialize(device.Get()))&&
    SUCCEEDED(h.fgPendingNative.initialize(device.Get()))&&
    SUCCEEDED(h.frameGeneration.images().phases[0].initialize(device.Get())),"FG bootstrap: actual host/local capture owners");
  h.fgConfig=7;h.fgMultiplier=2;h.fgNativePixels=true;h.frameSpace=h.seated.frame().space;
  h.frameViews[0]=h.frameGeometry.views[0];h.frameViews[1]=h.frameGeometry.views[1];
  const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
  h.fgBootstrap.sync(epoch);
  constexpr XrDuration period=11111111;
  const auto nativePair=[&](uint64_t sequence,bool right=true,bool promote=true) {
    fixture.fake.frameTime=1000000000+XrTime(sequence)*22222222;
    check(h.boundary.waitAndBegin()==XR_SUCCESS,"FG bootstrap: actual frame clock");
    h.activeFrameSequence=sequence;h.frameGeometry.displayTime=fixture.fake.frameTime;
    for(unsigned eye=0;eye<(right?2u:1u);++eye) {
      uint32_t pixels[16];std::fill_n(pixels,16,0xff000000u|uint32_t(sequence)|(eye?0x00010000u:0));
      producerContext->UpdateSubresource(sources[eye].Get(),0,nullptr,pixels,16,0);
      const vr::Texture_t texture{sources[eye].Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
      check(h.captured.capture(vr::EVREye(eye),&texture,nullptr,vr::Submit_Default,true,nullptr,true)==vr::VRCompositorError_None,"FG bootstrap: real native eye capture");
    }
    if(h.captured.completePending()==S_OK) {
      h.fgStageNativeFallback(epoch);
      if(promote)h.fgRefreshNativeFallback(fixture.fake.frameTime);
    }
  };
  const auto pixel=[&](unsigned eye) {
    auto desc=td;desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> read;uint32_t result=0;
    if(FAILED(device->CreateTexture2D(&desc,nullptr,&read))||!h.fgFallback.texture(vr::EVREye(eye)))return result;
    context->CopyResource(read.Get(),h.fgFallback.texture(vr::EVREye(eye)));D3D11_MAPPED_SUBRESOURCE mapped{};
    if(SUCCEEDED(context->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped))){result=*static_cast<const uint32_t*>(mapped.pData);context->Unmap(read.Get(),0);}return result;
  };
  bool noEmpty=true,monotonic=true;XrTime displayedTime=0;
  for(uint64_t sequence=1;sequence<=70;++sequence) {
    nativePair(sequence);
    noEmpty=noEmpty&&h.fgFallbackUsable(fixture.fake.frameTime);
    monotonic=monotonic&&h.fgFallbackTime>=displayedTime;
    displayedTime=h.fgFallbackTime;h.fgDisplayedSequence=h.fgFallbackSequence;
    h.fgBootstrap.displayNative(h.fgFallbackSequence);
  }
  check(noEmpty&&fixture.fake.frameTime-1022222222>1500000000,"FG bootstrap: fresh native fallback prevents empty projections beyond 1.5 seconds");
  check(monotonic&&h.fgFallbackSequence==70&&pixel(0)==0xff000046u&&pixel(1)==0xff010046u,"FG bootstrap: newer stereo bytes/pose publish together without time reversal");
  check(!h.fgFallbackUsable(h.fgFallbackTime+500000001),"FG bootstrap: unchanged 500 ms fallback expiry");
  h.temporalFrameEyes=3;
  h.fgSubmittedNative={epoch,70,h.frameGeometry.displayTime,h.frameSpace};
  h.fgSeedNativeFallback(epoch);
  check(h.fgFallbackValid&&h.fgFallbackSequence==70&&pixel(0)==0xff000046u&&pixel(1)==0xff010046u,
    "FG receipt: recovery copies both exact native eye pixels from the submitted source");
  ++h.activeFrameSequence;
  h.fgSeedNativeFallback(epoch);
  check(!h.fgFallbackValid&&h.fgDisplayedSequence==70,"FG receipt: a different live capture cannot be copied for an older submitted endpoint");
  // Start an independent complete-pair/handoff case from a known endpoint,
  // even when the old-code negative above deliberately retained endpoint 1.
  h.fgFallbackValid=false;h.fgDisplayedSequence=0;nativePair(70);
  h.fgDisplayedSequence=70;h.fgBootstrap.displayNative(70);displayedTime=h.fgFallbackTime;
  h.captured.reset();nativePair(71,false);
  check(h.fgFallbackSequence==70&&pixel(0)==0xff000046u&&pixel(1)==0xff010046u,"FG bootstrap: failed second-eye capture retains complete previous pair");
  h.captured.reset();nativePair(71,true,false);
  const XrTime firstPoll=fixture.fake.frameTime+period;
  EdvrFgStatus report{};report.generation=epoch.generation;report.configGeneration=epoch.config;report.historyGeneration=epoch.history;
  report.latestSourceSequence=71;report.latestReadySequence=70;
  auto batch=[&](uint64_t previous,uint64_t current) {
    EdvrFgBatch b{};b.generation=epoch.generation;b.configGeneration=epoch.config;b.referenceGeneration=epoch.reference;b.historyGeneration=epoch.history;
    b.previousSequence=previous;b.currentSequence=current;b.previousPoseDisplayTime=1000000000+XrTime(previous)*22222222;
    b.currentPoseDisplayTime=1000000000+XrTime(current)*22222222;b.multiplier=2;b.generatedCount=1;b.phaseMask=3;
    return b;
  };
  auto& images=h.frameGeneration.images();const auto candidate=batch(69,70);
  for(unsigned variant=0;variant<8;++variant) {
    images.metadata=candidate;
    if(variant==0)++images.metadata.generation;if(variant==1)++images.metadata.configGeneration;
    if(variant==2)++images.metadata.referenceGeneration;if(variant==3)++images.metadata.historyGeneration;
    if(variant==4)images.metadata.currentPoseDisplayTime=fixture.fake.frameTime+1;
    if(variant==5){images.metadata.currentPoseDisplayTime=1;images.metadata.previousPoseDisplayTime=1;}
    if(variant==6){images.metadata.generatedCount=0;images.metadata.phaseMask=1;images.metadata.uiFlags=0;}
    if(variant==7)--images.metadata.previousSequence;
    images.ready=true;h.fgPrepareImages(report,fixture.fake.frameTime,period,true);
    check(!h.fgDeferNativeFallback(report,firstPoll,period,period),
      "FG bootstrap: stale/future/wrong epoch/native-only/mismatched output cannot delay refresh");
  }
  images.ready=true;images.metadata=candidate;
  h.fgPrepareImages(report,fixture.fake.frameTime,period,true);
  check(!images.ready&&h.fgFallbackSequence==70&&h.fgDeferNativeFallback(report,firstPoll,period,period),
    "FG bootstrap: exact timely behind batch proves one trial using real staged A and B");
  check(!h.fgDeferNativeFallback(report,firstPoll+period,period,period),
    "FG bootstrap: a second unavailable poll cannot extend the hold");
  images.metadata=batch(70,71);images.ready=true;h.fgPrepareImages(report,firstPoll+period,period,true);
  check(images.ready&&images.next==1&&fgschedule::phaseTime(images.metadata,images.next)>displayedTime,
    "FG bootstrap: generated phase catches up without backward presentation or native starvation");
  const XrTime poseTime=images.metadata.currentPoseDisplayTime;
  const XrTime finalOpportunity=poseTime+3*period+67;
  h.fgBootstrap.noteSlot(1,poseTime,period,period);
  h.fgBootstrap.noteSlot(2,poseTime+period,period,period);
  h.fgBootstrap.noteSlot(3,poseTime+2*period,period,period);
  h.fgBootstrap.noteSlot(4,finalOpportunity,2*period,period);
  check(h.fgPrepareImages(report,finalOpportunity,period,true)==fghandoff::Images::Generated&&images.next==1,
    "FG bootstrap: actual host admits a phase on the last proven runtime opportunity");
  images.ready=false;++h.fgTick;
  h.activeFrameSequence=73; // Credit 73 already advanced live geometry.
  h.fgBootstrap.abandonNativeAttempt();
  h.fgRefreshNativeFallback(fixture.fake.frameTime+period);
  // If credit closed the frame after promotion, retry before advancing the
  // displayed sequence. The staged textures have already changed owners.
  h.fgRefreshNativeFallback(fixture.fake.frameTime+period*2);
  check(!h.fgBootstrap.completedSequence()&&h.fgFallbackSequence==71&&h.fgFallbackTime==fixture.fake.frameTime&&
    pixel(0)==0xff000047u&&pixel(1)==0xff010047u,
    "FG bootstrap: missed generation slot promotes the complete staged stereo pair, not the outstanding credit");
  h.fgDisplayedSequence=71;h.fgBootstrap.displayNative(71);
  h.fgBootstrap.sync({epoch.generation,epoch.config,epoch.reference,epoch.history+1});
  check(!h.fgDeferNativeFallback(report,firstPoll+period,period,period),"FG bootstrap: new history clears the old pending handoff");
  // Drive the actual import client with a real, unsignalled shared WARP
  // fence. No provider GPU reads/retirement may occur, and no ready proof is
  // manufactured just because the metadata says generatedCount=1.
  provider={};provider.allowed=true;
  provider.status={sizeof(provider.status),1};provider.status.requestedMultiplier=2;
  provider.status.generation=epoch.generation;provider.status.configGeneration=epoch.config;
  provider.status.historyGeneration=epoch.history;provider.status.state=EDVR_FG_ARMING;
  images.ready=false;
  const bool acquired=h.frameGeneration.acquire(GetModuleHandleW(nullptr),device.Get(),epoch.generation)==S_OK;
  check(acquired&&h.frameGeneration.initializeConsumer(device.Get(),context.Get())==S_OK,"FG bootstrap: actual import owner initialized");
  if(acquired) {
    auto& proof=provider.status;
    h.fgAvailable=true;
    Frame source{};source.sequence=90;source.predictedDisplayTime=fixture.fake.frameTime;
    h.fgAnnounceSource(source,h.frameGeometry);
    check(provider.announced==1&&!fgadmission::providerReady(proof,h.runtimeGeneration)&&!h.fgEnabled&&
      h.fgPresentationGeneration==h.runtimeGeneration,
      "FG eligibility: ordinary selected warmup announces native sources and arms actual receipt telemetry before any generated pacing");
    proof.state=EDVR_FG_READY;proof.activeMultiplier=2;
    check(fgadmission::providerReady(proof,h.runtimeGeneration)&&h.fgCanSubmitBatch(candidate),"FG eligibility: current READY proof admits this exact batch");
    ++proof.generation;
    check(!h.fgCanSubmitBatch(candidate),"FG eligibility: foreign session cannot submit cached images");
    --proof.generation;++proof.configGeneration;
    check(!h.fgCanSubmitBatch(candidate),"FG eligibility: changed configuration invalidates cached images");
    --proof.configGeneration;proof.activeMultiplier=3;
    check(!fgadmission::providerReady(proof,h.runtimeGeneration),"FG eligibility: a different active multiplier cannot arm cadence");
    proof.activeMultiplier=0;proof.state=EDVR_FG_UNAVAILABLE;proof.lastFailure=EDVR_FG_CAMERA_REFUSAL;
    proof.historyGeneration=epoch.history+1;h.fgHistory=epoch.history;
    // The left eye of the already-lent credit was accepted while the
    // provider was qualified. The right eye remains a valid native submit.
    auto nativePose=h.poses.read();nativePose.sequence=h.activeFrameSequence;nativePose.posesAvailable=true;
    check(h.poses.publish(nativePose),"FG handoff: authentic live native credit");
    h.fgBootstrap.sync(epoch);h.startupOptions.separateDevice=true;
    h.featureFrameKnown=true;h.featureFrame.sceneReady=1;
    h.fgEnabled=true;h.fgNativeOutstanding=true;h.fgAcceptedEyes=1;images.ready=true;
    h.gameFrameCallMs=GetTickCount64();
    auto operation=h.gate.tryEnter(h.runtimeGeneration);
    const auto partialSlot=h.boundary.frame().sequence;
    const auto partialEnds=fixture.fake.endCalls;
    check(h.fgCameraWithdrawal(proof)&&!h.fgCanSubmitBatch(candidate)&&h.fgTickOwner(operation)&&
      !h.fgEnabled&&!h.fgNativeOutstanding&&!h.fgAcceptedEyes&&!images.ready&&h.fgResumedNative&&
      h.state.frameOpen()&&h.boundary.frame().sequence==partialSlot&&fixture.fake.endCalls==partialEnds,
      "FG camera withdrawal: leave the real partial credit in its open slot and drop cached generated images");
    const vr::Texture_t right{sources[1].Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
    const auto ends=fixture.fake.endCalls;
    check(h.boundary.submit(vr::Eye_Left,&right)==vr::VRCompositorError_InvalidTexture&&
      h.boundary.submit(vr::Eye_Right,&right)==vr::VRCompositorError_None&&fixture.fake.endCalls==ends+1&&!h.state.frameOpen(),
      "FG eligibility: real accepted left survives proof loss and the ordinary right submit completes the no-render slot");
    // Exercise the coverage-only withdrawal with zero and one accepted eye.
    // No independent poll or second provider invalidation occurs on later idle ticks.
    for(unsigned mask:{0u,1u}) {
      h.fgHistory=epoch.history;proof.historyGeneration=epoch.history+1;proof.lastFailure=EDVR_FG_NATIVE_COVERAGE;
      h.fgEnabled=true;h.fgNativeOutstanding=true;h.fgAcceptedEyes=mask;
      h.fgBootstrap.sync(epoch);h.gameFrameCallMs=GetTickCount64();
      const auto priorEnds=fixture.fake.endCalls,invalidations=provider.invalidations;
      const auto imports=h.frameGeneration.pollCounts().imported;
      check(h.fgTickOwner(operation)&&!h.fgEnabled&&h.fgResumedNative&&h.fgLastDisableReason==EDVR_FG_NATIVE_COVERAGE&&
        h.state.frameOpen()&&fixture.fake.endCalls==priorEnds&&provider.invalidations==invalidations+1,
        "FG coverage: withdrawal acknowledges the cut and hands the same incomplete credit to ordinary pacing");
      if(!mask)check(h.boundary.submit(vr::Eye_Left,&right)==vr::VRCompositorError_None,"FG coverage: previously unsubmitted left eye remains due");
      else check(h.boundary.submit(vr::Eye_Left,&right)==vr::VRCompositorError_InvalidTexture,"FG coverage: accepted left eye cannot be submitted twice");
      check(h.boundary.submit(vr::Eye_Right,&right)==vr::VRCompositorError_None&&fixture.fake.endCalls==priorEnds+1&&
        !h.state.frameOpen()&&!h.fgTickOwner(operation)&&provider.invalidations==invalidations+1&&
        h.frameGeneration.pollCounts().imported==imports,
        "FG coverage: ordinary right ends once and subsequent coverage-blocked ticks leave imports and provider retirement alone");
    }
    proof.lastFailure=0;proof.historyGeneration=epoch.history;
    h.fgAnnounceSource(source,h.frameGeometry);
    check(provider.announced==2,"FG eligibility: native sources continue while the provider recovers");
    ++proof.historyGeneration;proof.state=EDVR_FG_READY;proof.activeMultiplier=2;
    auto fresh=candidate;fresh.historyGeneration=proof.historyGeneration;
    check(fgadmission::providerReady(proof,h.runtimeGeneration)&&!h.fgCanSubmitBatch(candidate)&&h.fgCanSubmitBatch(fresh),
      "FG eligibility: recovered proof admits only the new history");
    h.fgConsumerAllocated=true;proof.requestedMultiplier=proof.activeMultiplier=0;proof.state=EDVR_FG_ARMING;
    h.fgReleaseOffImages(proof);
    check(h.fgConsumerAllocated&&h.fgFallback.texture(vr::Eye_Left),"FG storage: Auto probation retains native fallback pixels");
    proof.state=EDVR_FG_OFF;h.fgReleaseOffImages(proof);
    check(!h.fgConsumerAllocated&&!h.fgFallback.texture(vr::Eye_Left)&&h.frameGeneration.acquired(),
      "FG storage: explicit Off drops the native capture storage and retains the control table");
    proof.historyGeneration=epoch.history;h.fgAvailable=false;
  }
  ComPtr<ID3D11Device5> device5;ComPtr<ID3D11Fence> fence;HANDLE fenceHandle=nullptr;
  bool shared=SUCCEEDED(device.As(&device5))&&SUCCEEDED(device5->CreateFence(0,D3D11_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)))&&
    SUCCEEDED(fence->CreateSharedHandle(nullptr,GENERIC_ALL,nullptr,&fenceHandle));
  constexpr unsigned uiRole=2*EDVR_FG_MAX_PHASES,worldRole=uiRole+2;
  constexpr unsigned spareRole=worldRole+2,badRole=spareRole+1,resourceCount=badRole+1;
  ComPtr<ID3D11Texture2D> sharedTextures[resourceCount];HANDLE textureHandles[resourceCount]{};
  auto sharedDesc=td;sharedDesc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
  const uint32_t transparentUi[16]{};const D3D11_SUBRESOURCE_DATA transparentUiData{transparentUi,16,0};
  for(unsigned i=0;i<resourceCount&&shared;++i) {
    ComPtr<IDXGIResource1> resource;auto description=sharedDesc;if(i==badRole)description.Width=8;
    shared=SUCCEEDED(device->CreateTexture2D(&description,(i==uiRole||i==uiRole+1)?&transparentUiData:nullptr,&sharedTextures[i]))&&SUCCEEDED(sharedTextures[i].As(&resource))&&
      SUCCEEDED(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&textureHandles[i]));
  }
  check(shared,"FG bootstrap: real pending fence and texture handles");
  if(shared&&acquired) {
    ComPtr<IDXGIDevice> dxgi;ComPtr<IDXGIAdapter> adapter;DXGI_ADAPTER_DESC adapterDesc{};
    const bool adapterKnown=SUCCEEDED(device.As(&dxgi))&&SUCCEEDED(dxgi->GetAdapter(&adapter))&&SUCCEEDED(adapter->GetDesc(&adapterDesc));
    check(adapterKnown,"FG bootstrap: import adapter identity");
    provider.batch=batch(70,71);auto& pending=provider.batch;
    pending.size=sizeof(pending);pending.version=EDVR_FG_BATCH_VERSION_5;pending.allocationId=1;pending.token=&provider;pending.width=pending.height=4;
    pending.format=DXGI_FORMAT_R8G8B8A8_UNORM;pending.readyFence=fenceHandle;pending.readyValue=1;
    pending.adapterLuidLow=adapterDesc.AdapterLuid.LowPart;pending.adapterLuidHigh=adapterDesc.AdapterLuid.HighPart;
    for(unsigned phase=0;phase<2;++phase)for(unsigned eye=0;eye<2;++eye)pending.textures[phase][eye]=textureHandles[phase*2+eye];
    for(auto* views:{&pending.previousViews,&pending.currentViews})for(auto& view:*views) {
      view.orientation[3]=1;view.fov[0]=view.fov[3]=-.7f;view.fov[1]=view.fov[2]=.7f;
    }
    h.fgBootstrap.sync(epoch);
    h.fgDisplayedSequence=pending.currentSequence;
    const auto now=pending.currentPoseDisplayTime;
    std::optional<EdvrFgBatch> behind;
    const auto pollBatch=[&](unsigned multiplier,uint64_t watermark) {
      return h.frameGeneration.poll(epoch.generation,epoch.reference,epoch.config,multiplier,4,4,now,epoch.history,watermark,behind);
    };
    const auto& counts=h.frameGeneration.pollCounts();
    check(pollBatch(2,h.fgDisplayedSequence)==S_FALSE&&provider.taken&&!images.ready&&!behind&&
      counts.providerFencePending==1&&!counts.textureOpens&&!counts.eyeCopies,"FG bootstrap: pending provider fence cannot publish ready images");
    check(h.frameGeneration.releaseInactiveImages()==S_FALSE&&!provider.discarded,
      "FG storage: unresolved import stays owned across an eviction request");
    h.fgPrepareImages(report,fixture.fake.frameTime,period,true);
    check(!h.fgDeferNativeFallback(report,firstPoll+period,period,period)&&provider.retired==0,
      "FG bootstrap: pending import cannot delay native refresh or start provider reads");
    ComPtr<ID3D11DeviceContext4> signalContext;
    const bool signalled=SUCCEEDED(context.As(&signalContext))&&SUCCEEDED(signalContext->Signal(fence.Get(),1));
    context->Flush();
    const auto until=GetTickCount64()+2000;
    while(signalled&&fence->GetCompletedValue()<1&&GetTickCount64()<until)Sleep(1);
    check(signalled&&fence->GetCompletedValue()==1,"FG import: producer fence completed on WARP");

    // A completed A->B already on screen may prove one cold handoff. The
    // receipt carries no borrowed handles and never makes an image renderable.
    h.fgBootstrap.displayNative(70);h.fgBootstrap.displayNative(71);h.fgBootstrap.completeNative(72);
    check(pollBatch(2,71)==S_OK&&behind&&!behind->token&&!behind->readyFence&&!behind->textures[1][1]&&
      !images.ready&&!images.phases[1].texture(vr::Eye_Left)&&!counts.textureOpens&&!counts.eyeCopies&&
      counts.behindBeforeCopy==1&&provider.discarded==1&&!provider.retired&&provider.released==1,
      "FG import: already displayed batch starts zero private eye copies and discards its unused token");
    const auto observe=[&]{return h.fgPrepareImages(report,now,period,false,&behind);};
    check(observe()==fghandoff::Images::BehindWatermark&&!behind&&observe()==fghandoff::Images::None&&
      h.fgBootstrap.deferNative(71,72,71,now+period,now+period,period,period,2)&&
      !h.fgBootstrap.deferNative(71,72,71,now+period,now+period,period,period,2),
      "FG import: one fenced receipt permits exactly one cold trial and cannot replay");
    check(pollBatch(2,71)==S_FALSE&&!behind&&counts.noExport==1,"FG import: no further export repeats a receipt");

    const auto retireImports=[&] {
      images.ready=false;const auto deadline=GetTickCount64()+2000;HRESULT collected;
      while((collected=h.frameGeneration.collectImportPins())==S_FALSE&&GetTickCount64()<deadline)Sleep(1);
      check(collected==S_OK,"FG import: queued copies retire before the next token");
    };
    unsigned priorMultiplier=0;
    for(unsigned m:{2u,3u,4u,5u,6u,32u}) {
      pending.multiplier=m;pending.generatedCount=m-1;pending.phaseMask=edvrFgFullPhaseMask(m);
      for(unsigned phase=0;phase<m;++phase)for(unsigned eye=0;eye<2;++eye)pending.textures[phase][eye]=textureHandles[phase*2+eye];
      {
        const auto valid=pending;const auto before=counts;
        const unsigned discarded=provider.discarded,released=provider.released,retired=provider.retired;
        // An old split-coverage batch must not be mistaken for a complete
        // NVIDIA-recomposed image, including the behind-watermark route.
        pending.uiFlags=EDVR_FG_UI_NATIVE_COVERAGE;
        for(unsigned eye=0;eye<2;++eye){pending.uiTextures[eye]=textureHandles[uiRole+eye];pending.nativeWorldTextures[eye]=textureHandles[worldRole+eye];}
        provider.taken=false;
        check(pollBatch(m,71)==E_INVALIDARG&&!images.ready&&!behind&&h.frameGeneration.healthy()&&
          counts.textureOpens==before.textureOpens&&counts.eyeCopies==before.eyeCopies&&
          counts.imported==before.imported&&counts.behindBeforeCopy==before.behindBeforeCopy&&
          provider.discarded==discarded+1&&provider.released==released+1&&provider.retired==retired,
          "FG import: every tested multiplier legacy split UI rejects before reads or behind evidence");
        pending=valid;
      }
      const auto before=counts;
      provider.taken=false;
      check(pollBatch(m,71)==S_OK&&behind&&!behind->uiFlags&&!behind->uiTextures[1]&&!behind->nativeWorldTextures[0]&&
        !images.ready&&counts.textureOpens==before.textureOpens&&counts.eyeCopies==before.eyeCopies&&
        counts.behindBeforeCopy==before.behindBeforeCopy+1,
        "FG import: every tested multiplier already displayed composed output skips every phase copy");
      provider.taken=false;
      check(pollBatch(m,70)==S_OK&&images.ready&&!behind&&images.metadata.generatedCount==m-1&&
        images.metadata.uiFlags==0&&
        counts.textureOpens==before.textureOpens+(priorMultiplier?2*(m-priorMultiplier):2*m)&&counts.eyeCopies==before.eyeCopies+2*m&&
        counts.textureCacheHits==before.textureCacheHits+(priorMultiplier?2*priorMultiplier:0)&&
        counts.imported==before.imported+1,
        "FG import: complete stereo phases retain exact private copies and stable allocation reuse");
      check(images.phases[m-1].texture(vr::Eye_Left)&&images.phases[m-1].texture(vr::Eye_Right),
        "FG import: highest generated phase has both real consumer images through phase31");
      retireImports();priorMultiplier=m;
    }
    // Continue cache lifetime fixtures at their original 4x cadence after all
    // phases, including 5x/6x and 32x, have exercised the real importer.
    pending.multiplier=4;pending.generatedCount=3;pending.phaseMask=edvrFgFullPhaseMask(4);
    const auto allocationOne=pending;
    // Once every plane exists, batch availability flags are not allocation
    // identity. Warmed native-only/generated/native-only imports reuse it.
    for(unsigned availability=0;availability<3;++availability) {
      pending=allocationOne;
      if(availability!=1){pending.generatedCount=0;pending.phaseMask=1;pending.uiFlags=0;
        for(auto& handle:pending.uiTextures)handle=nullptr;
        for(auto& handle:pending.nativeWorldTextures)handle=nullptr;}
      provider.taken=false;const auto before=counts;const unsigned copies=availability==1?8:2;
      check(pollBatch(4,70)==S_OK&&counts.textureOpens==before.textureOpens&&
        counts.textureCacheHits==before.textureCacheHits+copies&&counts.eyeCopies==before.eyeCopies+copies,
        "FG import cache: warmed allocation survives native-only/generated/native-only availability changes");
      retireImports();
    }
    pending=allocationOne;
    {
      const auto before=counts;provider.taken=false;
      check(pollBatch(4,70)==S_OK&&counts.textureOpens==before.textureOpens&&
        counts.textureCacheHits==before.textureCacheHits+8&&counts.eyeCopies==before.eyeCopies+8,
        "FG import cache: same allocation reuses all wrappers but preserves every private copy");
      retireImports();
      pending.textures[0][0]=textureHandles[spareRole];provider.taken=false;
      check(pollBatch(4,70)==E_INVALIDARG&&counts.textureOpens==before.textureOpens&&counts.eyeCopies==before.eyeCopies+8,
        "FG import cache: same allocation cannot change its known role handle");
      pending=allocationOne;pending.allocationId=2;pending.textures[0][0]=textureHandles[badRole];provider.taken=false;
      const auto copied=counts.eyeCopies;
      check(pollBatch(4,70)==E_INVALIDARG&&counts.eyeCopies==copied,
        "FG import cache: a newly opened resource still requires the exact real texture descriptor");
      pending=allocationOne;
    }
    // A legacy producer response must be rejected before any texture read.
    for(unsigned version:{EDVR_FG_BATCH_VERSION_2,EDVR_FG_BATCH_VERSION_3,EDVR_FG_BATCH_VERSION_4}) {
      for(unsigned size:{version==2?392u:version==3?408u:416u,unsigned(sizeof(EdvrFgBatch))}) {
        pending=allocationOne;pending.version=version;pending.size=size;provider.taken=false;
        const auto before=counts;
        check(pollBatch(4,70)==E_INVALIDARG&&!images.ready&&!behind&&
          counts.textureOpens==before.textureOpens&&counts.eyeCopies==before.eyeCopies,
          "FG import: legacy version rejects with either old or new size before reads");
      }
    }
    for(uint64_t allocation=2;allocation<=4;++allocation) {
      pending=allocationOne;pending.allocationId=allocation;provider.taken=false;const auto before=counts;
      check(pollBatch(4,70)==S_OK&&counts.textureOpens==before.textureOpens+8,
        "FG import cache: new allocation with recycled numeric handles creates fresh wrappers");retireImports();
    }
    {
      // Queue real import reads behind a separate-device gate, then drop every
      // cache reference. The per-import owner must still block close/eviction.
      ComPtr<ID3D11Fence> gate,releaseGate;HANDLE gateHandle=nullptr;
      ComPtr<ID3D11Device5> releaseDevice;ComPtr<ID3D11DeviceContext4> releaseContext;
      const bool gated=SUCCEEDED(device5->CreateFence(0,D3D11_FENCE_FLAG_SHARED,IID_PPV_ARGS(&gate)))&&
        SUCCEEDED(gate->CreateSharedHandle(nullptr,GENERIC_ALL,nullptr,&gateHandle))&&
        SUCCEEDED(producer.As(&releaseDevice))&&SUCCEEDED(producerContext.As(&releaseContext))&&
        SUCCEEDED(releaseDevice->OpenSharedFence(gateHandle,IID_PPV_ARGS(&releaseGate)))&&
        SUCCEEDED(signalContext->Wait(gate.Get(),1));
      struct ReleaseGateOnExit {
        ID3D11DeviceContext4* context;ID3D11DeviceContext* flush;ID3D11Fence* fence;bool pending;
        ~ReleaseGateOnExit(){if(pending&&context&&fence){context->Signal(fence,1);flush->Flush();}}
      } releaseOnExit{releaseContext.Get(),producerContext.Get(),releaseGate.Get(),gated};
      check(gated,"FG import cache: independent shared WARP gate");
      if(gated) {
        pending=allocationOne;pending.allocationId=5;provider.taken=false;
        check(pollBatch(4,70)==S_OK,"FG import cache: actual reads queued behind consumer gate");
        check(h.frameGeneration.invalidate(1)==S_OK&&h.frameGeneration.collectImportPins()==S_FALSE&&
          h.frameGeneration.releaseInactiveImages()==S_FALSE&&h.frameGeneration.close(0)==E_PENDING,
          "FG import cache: cache clear never releases unfenced consumer-read ownership");
        const bool released=SUCCEEDED(releaseContext->Signal(releaseGate.Get(),1));producerContext->Flush();
        if(released)releaseOnExit.pending=false;
        check(released,"FG import cache: release queued reads from the independent device");retireImports();
      }
      if(gateHandle)CloseHandle(gateHandle);
    }
    pending=allocationOne;
    const auto valid=pending;
    for(unsigned invalid=0;invalid<14;++invalid) {
      pending=valid;provider.taken=false;
      switch(invalid) {
      case 0:++pending.historyGeneration;break;
      case 1:++pending.referenceGeneration;break;
      case 2:++pending.configGeneration;break;
      case 3:pending.phaseMask=1;break;
      case 4:pending.format=DXGI_FORMAT_R32_FLOAT;break;
      case 5:pending.textures[3][1]=pending.textures[0][0];break;
      case 6:pending.textures[3][1]=nullptr;break;
      case 7:pending.currentPoseDisplayTime-=500000001;break;
      case 8:pending.allocationId=0;break;
      case 9:pending.version=EDVR_FG_BATCH_VERSION_3;break;
      case 10:pending.generatedCount=EDVR_FG_MAX_PHASES;break;
      case 11:pending.generatedCount=UINT32_MAX;break;
      case 12:pending.multiplier=EDVR_FG_MAX_PHASES+1;break;
      case 13:pending.uiFlags=EDVR_FG_UI_NATIVE_PROJECTION;break;
      }
      const auto before=counts;
      check(pollBatch(4,71)==E_INVALIDARG&&!behind&&!images.ready&&counts.behindBeforeCopy==before.behindBeforeCopy&&
        counts.textureOpens==before.textureOpens&&counts.eyeCopies==before.eyeCopies,
        "FG import: invalid epoch, phase, format, handles or pose cannot yield behind evidence");
    }
    pending=valid;provider.taken=false;++pending.currentPoseDisplayTime;
    check(pollBatch(4,71)==S_FALSE&&!behind&&counts.futurePose==1,
      "FG import: future pose stays pending with no behind evidence");
  }
  if(acquired) {
    const unsigned invalidations=provider.invalidations;
    provider.pendingCloses=2;
    check(h.frameGeneration.close(5000)==S_OK&&provider.closeCalls==3&&
      provider.invalidations==invalidations+1&&!h.frameGeneration.acquired()&&
      provider.released==provider.discarded+provider.retired,
      "FG shutdown: one invalidation and token release across temporary worker delays");
    check(h.frameGeneration.acquire(GetModuleHandleW(nullptr),device.Get(),epoch.generation)==S_OK,
      "FG shutdown: reusable client after a confirmed close");
    provider.stayPending=true;
    check(h.frameGeneration.close(2)==E_PENDING&&h.frameGeneration.acquired(),
      "FG shutdown: a permanently pending worker retains its context at the deadline");
    provider.stayPending=false;
    check(h.frameGeneration.close(0)==S_OK&&!h.frameGeneration.acquired()&&provider.invalidations==invalidations+2,
      "FG shutdown: later completion releases the retained context without a second invalidation");
  }
  for(auto handle:textureHandles)if(handle)CloseHandle(handle);
  if(fenceHandle)CloseHandle(fenceHandle);provider.allowed=false;
  h.fgBootstrap.clear();check(!h.fgBootstrap.completedSequence(),"FG bootstrap: Off clears the pending handoff");
  h.boundary.clear();check(h.captured.shutdownShared()==S_OK,"FG bootstrap: shared capture retirement");
  h.captured.shutdown();h.fgPendingNative.shutdown();h.fgFallback.shutdown();images.phases[0].shutdown();
}
} // namespace edvr::openxr::test
