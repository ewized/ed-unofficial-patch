#pragma once

namespace edvr::openxr::test::fgfps_fixture {
struct Submission {
  unsigned layers=0,quads=0,lastQuad=0;
  XrCompositionLayerQuad fps{XR_TYPE_COMPOSITION_LAYER_QUAD};
};
inline std::vector<Submission> submissions;
inline XrResult XRAPI_PTR end(XrSession session,const XrFrameEndInfo* info) {
  Submission value;value.layers=info->layerCount;
  for(unsigned i=0;i<info->layerCount;++i)if(info->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_QUAD) {
    ++value.quads;value.lastQuad=i;
    value.fps=*reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i]);
  }
  submissions.push_back(value);return launch_fixture::endFrame(session,info);
}
struct Sink final:FrameSink {
  NativeRuntimeHost& host;
  const XrCompositionLayerProjection& world;
  Sink(NativeRuntimeHost& h,const XrCompositionLayerProjection& w):host(h),world(w){}
  vr::EVRCompositorError capture(vr::EVREye,const vr::Texture_t*,const vr::VRTextureBounds_t*,vr::EVRSubmitFlags,bool) override {
    return vr::VRCompositorError_None;
  }
  XrResult compose(XrCompositionLayerProjection& out) override {out=world;return XR_SUCCESS;}
  const XrCompositionLayerQuad* fpsOverlay() override {return host.fpsOverlay();}
};
inline bool samePlacement(const XrCompositionLayerQuad& a,const XrCompositionLayerQuad& b) {
  return a.type==b.type&&a.layerFlags==b.layerFlags&&a.space==b.space&&a.eyeVisibility==b.eyeVisibility&&
    std::memcmp(&a.pose,&b.pose,sizeof(a.pose))==0&&std::memcmp(&a.size,&b.size,sizeof(a.size))==0&&
    a.subImage.swapchain==b.subImage.swapchain&&
    std::memcmp(&a.subImage.imageRect,&b.subImage.imageRect,sizeof(a.subImage.imageRect))==0&&
    a.subImage.imageArrayIndex==b.subImage.imageArrayIndex;
}
}

namespace edvr::openxr::test {
template<class Check> void runFgFpsCases(Check check,ID3D11Device* device,ID3D11DeviceContext* context) {
  treatment_fixture::state={};treatment_fixture::state.fpsSupported=treatment_fixture::state.fpsVisible=true;
  fgfps_fixture::submissions.clear();
  fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;fgprojection_fixture::active=&runtime;
  {
    const Dispatch frameApi{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
      launch_fixture::wait,launch_fixture::beginFrame,fgfps_fixture::end};
    launch_fixture::Fixture fixture(false,&frameApi);auto& h=fixture.host;fixture.fake.shouldRender=true;
    h.fpsLayerCount=3;h.fpsMaxWidth=h.fpsMaxHeight=4;
    for(auto& size:h.sizes){size={XR_TYPE_VIEW_CONFIGURATION_VIEW};size.recommendedImageRectWidth=size.recommendedImageRectHeight=4;
      size.maxImageRectWidth=size.maxImageRectHeight=4;size.maxSwapchainSampleCount=1;}
    const bool initialized=fixture.initialized&&
      h.stereo.initialize(fgprojection_fixture::dispatch(),h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
      h.menu.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&h.menu.independentFpsOverlay();
    check(initialized,"FG FPS: real host acquires v2 FPS raster and owned WARP renderer");
    if(initialized) {
      const auto* first=h.fpsOverlay();
      check(first!=nullptr,"FG FPS: real host uploads its first independent raster");
      if(first) {
        const auto expected=*first;
        check(expected.space==h.view&&expected.eyeVisibility==XR_EYE_VISIBILITY_BOTH&&
          std::fabs(std::sqrt(expected.pose.position.x*expected.pose.position.x+
            expected.pose.position.y*expected.pose.position.y+expected.pose.position.z*expected.pose.position.z)-1.4f)<.000001f,
          "FG FPS: one bilateral VIEW quad retains the configured physical distance");
        XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        for(unsigned eye=0;eye<2;++eye) {
          views[eye].pose=h.frameGeometry.views[eye].pose;views[eye].fov=h.frameGeometry.views[eye].fov;
          views[eye].subImage.swapchain=reinterpret_cast<XrSwapchain>(runtime.chains[eye].get());
          views[eye].subImage.imageRect.extent={4,4};
        }
        XrCompositionLayerProjection world{XR_TYPE_COMPOSITION_LAYER_PROJECTION};world.space=h.local;world.viewCount=2;world.views=views;
        auto ui=world;ui.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        fgfps_fixture::Sink sink(h,world);FrameBoundary ordinary(h.state,sink);
        const auto submitted=[&](unsigned layers) {
          if(fgfps_fixture::submissions.empty())return false;
          const auto& last=fgfps_fixture::submissions.back();
          return last.layers==layers&&last.quads==1&&last.lastQuad==layers-1&&fgfps_fixture::samePlacement(expected,last.fps);
        };
        for(unsigned multiplier:{2u,5u,6u}) {
          ++fixture.fake.frameTime;
          check(ordinary.waitAndBegin()==XR_SUCCESS,"FG FPS: ordinary native frame begins");
          ordinary.setGeometryReady(true);
          check(ordinary.submit(vr::Eye_Left,nullptr)==vr::VRCompositorError_None&&
            ordinary.submit(vr::Eye_Right,nullptr)==vr::VRCompositorError_None&&submitted(2),
            "FG FPS: ordinary native stereo submits exactly the unchanged bilateral quad last");
          for(unsigned phase=1;phase<multiplier;++phase) {
            // Vary scene pose and seated origin independently. Neither may
            // leak into the readout's VIEW-relative physical placement.
            for(auto& view:views)view.pose.position.x+=.02f;
            XrPosef origin{{0,0,0,1},{float(phase),0,0}};
            check(h.seated.setOrigin(origin)==XR_SUCCESS,"FG FPS: translated seated origin admitted");
            h.fgLastPhase=phase;h.fgMultiplier=multiplier;++fixture.fake.frameTime;
            check(h.boundary.waitAndBegin()==XR_SUCCESS&&
              h.fgEndPrepared(&world,edvr::NativePresentationKind::Generated,nullptr,&ui)==XR_SUCCESS&&submitted(3),
              "FG FPS: generated world/HUD stereo submits the same quad, pose, distance, crop and eye visibility");
          }
          ++fixture.fake.frameTime;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&
            h.fgEndPrepared(&world,edvr::NativePresentationKind::Native)==XR_SUCCESS&&submitted(2),
            "FG FPS: complete native endpoint retains the same readout projection");
          ++fixture.fake.frameTime;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&
            h.fgEndPrepared(&world,edvr::NativePresentationKind::Repeated)==XR_SUCCESS&&submitted(2),
            "FG FPS: repeated endpoint retains the same readout projection");
          // The caller chooses complete or split scene presentation. With
          // split presentation, every content kind must retain the same
          // FPS slot as generated frames, without moving the quad itself.
          for(auto kind:{edvr::NativePresentationKind::Native,edvr::NativePresentationKind::Generated,
              edvr::NativePresentationKind::Repeated}) {
            ++fixture.fake.frameTime;
            check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,kind,nullptr,&ui)==XR_SUCCESS&&submitted(3),
              "FG FPS: uniform split native/generated/repeated layout keeps one unchanged quad at index 2");
          }
        }
        unsigned fpsChain=UINT32_MAX;
        for(unsigned i=0;i<runtime.chains.size();++i)if(runtime.chains[i].get()==
          reinterpret_cast<fgprojection_fixture::Chain*>(expected.subImage.swapchain))fpsChain=i;
        runtime.failWait=fpsChain;++treatment_fixture::state.fps.revision;
        const auto* timed=h.fpsOverlay();
        check(timed&&fgfps_fixture::samePlacement(expected,*timed)&&!h.fpsLayerUnavailable,
          "FG FPS: unfinished upload retains the last released raster and its original placement");
        ++fixture.fake.frameTime;
        check(h.boundary.waitAndBegin()==XR_SUCCESS&&
          h.fgEndPrepared(&world,edvr::NativePresentationKind::Generated,nullptr,&ui)==XR_SUCCESS&&submitted(3),
          "FG FPS: timeout during generated playback cannot replace quad geometry or duplicate its layer");
        runtime.failWait=UINT32_MAX;
        const auto* recovered=h.fpsOverlay();
        check(recovered&&fgfps_fixture::samePlacement(expected,*recovered),"FG FPS: upload recovery preserves readout depth");
        check(fgprojection_fixture::pixel(expected.subImage.swapchain,0,0)==0x69696969u,
          "FG FPS: the released readout image contains the original RGBA pixels");
        treatment_fixture::state.fpsVisible=false;
        check(!h.fpsOverlay(),"FG FPS: hidden raster is omitted rather than moved into world space");
      }
    }
    h.menu.close();check(h.stereo.drain()==XR_SUCCESS&&h.stereo.shutdown()==XR_SUCCESS,"FG FPS: owned renderer drains before fixture teardown");
  }
  check(runtime.creates==runtime.destroys,"FG FPS: every runtime swapchain remains owned until drained teardown");
  fgprojection_fixture::active=nullptr;treatment_fixture::state={};fgfps_fixture::submissions.clear();
}
}
