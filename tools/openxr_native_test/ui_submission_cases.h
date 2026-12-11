#pragma once

namespace edvr::openxr::test::uisubmission_fixture {
inline unsigned observations=0;
inline XrTime observedTime=0,dispatchedTime=0;
inline unsigned observedLayers=0,dispatchedLayers=0;
inline bool dispatchMatched=false;
inline uisubmission::Probe observerProbe;
inline uisubmission::Probe::Snapshot observedSnapshot;
inline void observe(const XrFrameEndInfo& info,void*) noexcept {
  ++observations;observedTime=info.displayTime;observedLayers=info.layerCount;
  dispatchMatched=dispatchedTime==info.displayTime&&dispatchedLayers==info.layerCount;
  observerProbe.observe(observations*1000,info,observedSnapshot);
}
inline XrResult XRAPI_PTR end(XrSession session,const XrFrameEndInfo* info) {
  const auto result=launch_fixture::endFrame(session,info);
  dispatchedTime=info->displayTime;dispatchedLayers=info->layerCount;
  return result;
}
}

namespace edvr::openxr::test {
template<class Check> void runUiSubmissionCases(Check check) {
  using namespace uisubmission_fixture;
  observations=0;observedTime=0;observedLayers=0;dispatchMatched=false;
  dispatchedTime=0;dispatchedLayers=0;
  observerProbe={};observedSnapshot={};
  const Dispatch api{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
    launch_fixture::wait,launch_fixture::beginFrame,uisubmission_fixture::end};
  launch_fixture::Fixture fixture(false,&api);auto& h=fixture.host;fixture.fake.shouldRender=true;
  h.state.setEndFrameObserver(observe,nullptr);
  check(fixture.initialized&&h.boundary.waitAndBegin()==XR_SUCCESS,"UI submission probe: real session opens a runtime frame");
  const XrTime expected=h.state.predictedDisplayTime();
  check(h.boundary.prepared(nullptr)==XR_SUCCESS&&observations==1&&dispatchMatched&&observedTime==expected&&observedLayers==0,
    "UI submission probe: observer sees the exact sanitized empty runtime call, with current display time");
  h.state.setEndFrameObserver(nullptr,nullptr);++fixture.fake.frameTime;
  check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.boundary.prepared(nullptr)==XR_SUCCESS&&observations==1,
    "UI submission probe: removing the observer leaves normal frame submission intact");

  uisubmission::Probe probe;
  XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
  views[0].pose.orientation.w=views[1].pose.orientation.w=1;
  XrCompositionLayerProjection world{XR_TYPE_COMPOSITION_LAYER_PROJECTION};world.viewCount=2;world.views=views;
  XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};quad.pose.orientation.w=1;
  quad.space=reinterpret_cast<XrSpace>(uintptr_t(12));quad.size={.3f,.1f};
  const XrCompositionLayerBaseHeader* layers[]{reinterpret_cast<const XrCompositionLayerBaseHeader*>(&world),reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad)};
  XrFrameEndInfo info{XR_TYPE_FRAME_END_INFO};info.layerCount=2;info.layers=layers;
  uisubmission::Probe::Snapshot snapshot;
  check(probe.observe(100,info,snapshot)&&snapshot.layers==2&&snapshot.projections==1&&snapshot.quads==1&&snapshot.fpsIndex==1,
    "UI submission probe: copies actual projection and quad order without retaining borrowed arrays");
  views[0].pose.position.x=3;quad.pose.position.x=2;
  check(snapshot.views[0][0].pose.position.x==0&&snapshot.fps.pose.position.x==0,
    "UI submission probe: later renderer mutations cannot change a captured snapshot");
  for(unsigned i=1;i<uisubmission::Probe::kSamplesPerWindow;++i)check(probe.observe(100+i,info,snapshot),"UI submission probe: bounded sample budget available");
  quad.pose.position.x=4;quad.subImage.imageRect.extent.width=123;
  check(!probe.observe(900,info,snapshot)&&probe.fpsPlacementChanges==2&&probe.fpsImageChanges==1,
    "UI submission probe: records changed placement and crop even after formatted samples are exhausted");
  check(!probe.observe(1100,info,snapshot),"UI submission probe: detailed sampling stays quiet after its first second to preserve flight-log capacity");
  check(probe.observe(10100,info,snapshot)&&snapshot.fps.pose.position.x==4&&snapshot.fps.subImage.imageRect.extent.width==123,
    "UI submission probe: renews its fixed budget and exposes latest metadata");
  info.layerCount=0;info.layers=nullptr;
  check(probe.observe(10101,info,snapshot)&&probe.layoutChanges==1&&snapshot.quads==0,
    "UI submission probe: records empty-layer transitions instead of reusing a previous quad");
  info.layerCount=99;
  check(probe.observe(10102,info,snapshot)&&probe.invalid==1&&snapshot.layers==99,
    "UI submission probe: reports unexpected counts without dereferencing an unbounded array");

  // A caller can carry an old source time. The observer must see the
  // exact sanitized time and world/quad metadata after dispatch.
  h.state.setEndFrameObserver(observe,nullptr);++fixture.fake.frameTime;
  Frame frame;
  check(h.state.waitAndBegin(frame)==XR_SUCCESS,"UI submission probe: direct scene frame begins");
  info.displayTime=-999;info.layerCount=2;info.layers=layers;
  const auto sceneTime=h.state.predictedDisplayTime();dispatchMatched=false;
  const auto ends=fixture.fake.endCalls;
  double runtimeEndMs=0.;
  bool checked=false;
  const auto refuse=[&] {checked=true;return false;};
  EndFrameCheck lateCheck(refuse);
  check(h.state.end(frame,info,{},&lateCheck,&runtimeEndMs)==XR_SUCCESS&&checked&&lateCheck.rejected()&&
      h.state.frameOpen()&&fixture.fake.endCalls==ends&&observations==1&&runtimeEndMs==0.,
    "UI submission probe: late refusal leaves one open slot without dispatching or observing the proposed layers");
  check(h.state.end(frame,info)==XR_SUCCESS&&observations==2&&dispatchMatched&&observedTime==sceneTime&&
      observedSnapshot.projections==1&&observedSnapshot.quads==1&&
      observedSnapshot.views[0][0].pose.position.x==3&&observedSnapshot.fps.pose.position.x==4,
    "UI submission probe: exact rendered layer metadata is observed after replacing the caller's stale source time");
  h.state.setEndFrameObserver(nullptr,nullptr);
}
}
