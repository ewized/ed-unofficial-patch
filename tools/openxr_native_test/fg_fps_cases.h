#pragma once

namespace edvr::openxr::test::fgfps_fixture {
struct Projection {
  XrStructureType type=XR_TYPE_COMPOSITION_LAYER_PROJECTION;
  const void* next=nullptr;
  XrSpace space=XR_NULL_HANDLE;
  XrCompositionLayerFlags flags=0;
  const XrCompositionLayerProjectionView* storage=nullptr;
  uint32_t count=0;
  XrCompositionLayerProjectionView views[2]{};
  explicit Projection(const XrCompositionLayerProjection& layer):type(layer.type),next(layer.next),space(layer.space),flags(layer.layerFlags),
      storage(layer.views),count(layer.viewCount) {
    if(count==2&&storage)std::memcpy(views,storage,sizeof(views));
  }
  Projection()=default;
  bool matches(const XrCompositionLayerProjection& layer) const {
    return count==2&&layer.type==type&&layer.next==next&&layer.viewCount==count&&layer.views==storage&&layer.space==space&&layer.layerFlags==flags&&
      std::memcmp(views,layer.views,sizeof(views))==0;
  }
  bool matches(const Projection& other) const {
    return count==2&&other.type==type&&other.next==next&&other.count==count&&other.storage==storage&&other.space==space&&other.flags==flags&&
      std::memcmp(views,other.views,sizeof(views))==0;
  }
};
struct Submission {
  unsigned layers=0,quads=0,lastQuad=0,projections=0;
  XrTime displayTime=0;
  Projection scene[2];
  XrCompositionLayerQuad fps{XR_TYPE_COMPOSITION_LAYER_QUAD};
};
inline std::vector<Submission> submissions;
inline XrResult XRAPI_PTR end(XrSession session,const XrFrameEndInfo* info) {
  Submission value;value.layers=info->layerCount;value.displayTime=info->displayTime;
  for(unsigned i=0;i<info->layerCount;++i) {
    if(info->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_QUAD) {
      ++value.quads;value.lastQuad=i;
      value.fps=*reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i]);
    } else if(info->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
      if(value.projections<2)value.scene[value.projections]=Projection(
        *reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[i]));
      ++value.projections;
    }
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
template<class Check> void runFgFpsPreparedCases(Check check,ID3D11Device* device,ID3D11DeviceContext* context) {
  using Microsoft::WRL::ComPtr;
  const auto savedProvider=fgbootstrap_fixture::provider;
  auto* previousRuntime=fgprojection_fixture::active;
  treatment_fixture::state={};treatment_fixture::state.fpsSupported=treatment_fixture::state.fpsVisible=true;
  fgbootstrap_fixture::provider={};fgbootstrap_fixture::provider.allowed=true;
  fgfps_fixture::submissions.clear();
  fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;fgprojection_fixture::active=&runtime;
  {
    const Dispatch frameApi{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
      launch_fixture::wait,launch_fixture::beginFrame,fgfps_fixture::end};
    launch_fixture::Fixture fixture(false,&frameApi);auto& h=fixture.host;fixture.fake.shouldRender=true;
    fixture.fake.frameTime=1000000000;
    h.state.setEndFrameObserver(NativeRuntimeHost::observeUiSubmission,&h);h.fgEnabled=true;
    h.fpsLayerCount=3;h.fpsMaxWidth=2600;h.fpsMaxHeight=1024;
    for(auto& size:h.sizes){size={XR_TYPE_VIEW_CONFIGURATION_VIEW};size.recommendedImageRectWidth=size.recommendedImageRectHeight=4;
      size.maxImageRectWidth=size.maxImageRectHeight=4;size.maxSwapchainSampleCount=1;}
    const auto api=fgprojection_fixture::dispatch();
    bool ready=fixture.initialized&&h.stereo.initialize(api,h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
      h.fgUiStereo.initialize(api,h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
      h.menu.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&
      h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration,true,true)==S_OK;
    h.fgUiProjectionAttempted=true;h.fgUiProjectionReady=ready;
    auto& images=h.frameGeneration.images();
    const auto seed=[&](EyeCapture& capture,unsigned role) {
      if(capture.initialize(device)!=S_OK)return false;
      for(unsigned eye=0;eye<2;++eye) {
        uint32_t pixels[16];std::fill_n(pixels,16,role==7?0u:0xff203040u+role*0x00030701u+eye*0x00100000u);
        if(role==7)pixels[5]=eye?0x80402010u:0x80102040u;
        D3D11_TEXTURE2D_DESC desc{};desc.Width=desc.Height=4;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data{pixels,16,0};ComPtr<ID3D11Texture2D> source;
        if(FAILED(device->CreateTexture2D(&desc,&data,&source)))return false;
        const vr::Texture_t texture{source.Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
        if(capture.capture(vr::EVREye(eye),&texture)!=vr::VRCompositorError_None)return false;
      }
      return true;
    };
    // These are actual private copies after the import boundary. The shared
    // resource/fence importer has its own tests; this case starts at rendering.
    if(ready)for(unsigned phase=0;phase<6&&ready;++phase)ready=seed(images.phases[phase],phase);
    if(ready)ready=seed(images.nativeWorld,6)&&seed(images.nativeUi,7);
    check(ready,"FG FPS prepared: alpha4 negotiation and real private world/HUD WARP captures");
    if(ready) {
      auto& b=images.metadata;b={sizeof(EdvrFgBatch),EDVR_FG_BATCH_VERSION_5};
      b.generation=h.runtimeGeneration;b.referenceGeneration=h.poses.read().originGeneration;
      b.configGeneration=7;b.historyGeneration=3;b.previousSequence=70;b.currentSequence=71;
      b.width=b.height=4;b.format=DXGI_FORMAT_R8G8B8A8_UNORM;b.uiFlags=EDVR_FG_UI_NATIVE_ALPHA_PROJECTION;
      images.ready=true;h.fgConfig=7;h.fgHistory=3;
      const float metresPerPixel=2.f*1.4f/42.f*std::tan(1.1f*.85f*.0174532925f*.5f);
      struct RasterCase {unsigned width,height;bool timeout;};
      const RasterCase rasters[]={{1274,158,false},{2048,158,false},{2049,158,false},{2300,158,true},
        {1718,158,false},{2600,158,false},{1274,158,true},{1274,158,false},{1200,460,false}};
      XrCompositionLayerQuad last{XR_TYPE_COMPOSITION_LAYER_QUAD},anchor{XR_TYPE_COMPOSITION_LAYER_QUAD};
      bool haveLast=false;uint32_t lastPixel=0;uint64_t lastRasterRevision=0;
      const auto rotation=[](float yaw,float pitch) {
        return launch_fixture::product({0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)},
          {std::sin(pitch*.5f),0,0,std::cos(pitch*.5f)});
      };
      for(unsigned multiplier:{2u,5u,6u})for(unsigned sample=0;sample<_countof(rasters);++sample) {
        const auto& r=rasters[sample];auto& raster=treatment_fixture::state.fps;
        ++raster.revision;raster.width=r.width;raster.height=r.height;raster.widthMeters=r.width*metresPerPixel;
        const uint8_t channel=uint8_t(0x40u+raster.revision%32u);
        treatment_fixture::state.fpsPixels.assign(size_t(r.width)*r.height*4,channel);
        const float turn=(sample%2?-1.f:1.f)*(.25f+.04f*sample);
        XrPosef origin{rotation(turn*.7f,.12f),{.3f,-.2f,.4f}};
        check(h.seated.setOrigin(origin)==XR_SUCCESS,"FG FPS prepared: nonidentity seated yaw/pitch and translation");
        const auto a=rotation(-turn,.1f),z=rotation(turn,-.08f);
        for(unsigned eye=0;eye<2;++eye) {
          auto& before=b.previousViews[eye];auto& after=b.currentViews[eye];
          before.orientation[0]=a.x;before.orientation[1]=a.y;before.orientation[2]=a.z;before.orientation[3]=a.w;
          after.orientation[0]=z.x;after.orientation[1]=z.y;after.orientation[2]=z.z;after.orientation[3]=z.w;
          before.position[0]=eye?.032f:-.032f;before.position[1]=.15f;before.position[2]=-.2f;
          after.position[0]=before.position[0]+.025f;after.position[1]=.17f;after.position[2]=-.18f;
          before.fov[0]=after.fov[0]=-.7f;before.fov[1]=after.fov[1]=.8f;
          before.fov[2]=after.fov[2]=.6f;before.fov[3]=after.fov[3]=-.65f;
        }
        fixture.fake.head={z,{.025f,.17f,-.18f}};
        fixture.fake.frameTime+=11111111;
        b.currentPoseDisplayTime=fixture.fake.frameTime-50000000;b.previousPoseDisplayTime=b.currentPoseDisplayTime-22222222;
        b.multiplier=multiplier;b.generatedCount=multiplier-1;b.phaseMask=edvrFgFullPhaseMask(multiplier);
        const unsigned phase=sample==0||sample==8?0u:1u+sample%(multiplier-1);
        h.fgMultiplier=multiplier;h.fgLastPhase=phase;
        const auto kind=phase?edvr::NativePresentationKind::Generated:
          sample==8?edvr::NativePresentationKind::Repeated:edvr::NativePresentationKind::Native;
        check(h.boundary.waitAndBegin()==XR_SUCCESS,"FG FPS prepared: genuine boundary slot before rendering");
        XrCompositionLayerProjection world{},ui{};bool hasUi=false;
        const auto drawn=h.fgRenderPrepared(phase,world,hasUi,&ui);
        check(drawn==XR_SUCCESS&&hasUi&&world.viewCount==2&&ui.viewCount==2&&world.views!=ui.views,
          "FG FPS prepared: actual rotated render produces distinct persistent world and HUD view arrays");
        if(drawn!=XR_SUCCESS||!hasUi){h.fgEndPrepared(nullptr,edvr::NativePresentationKind::Empty);continue;}
        check(h.uiSubmissionSequence==b.currentSequence&&h.uiSubmissionTime==b.currentPoseDisplayTime,
          "FG FPS prepared: actual rendered HUD diagnostic carries native B sequence and pose time");
        const fgfps_fixture::Projection worldBefore(world),uiBefore(ui);
        uint32_t pixelsBefore[2][2]{};
        for(unsigned eye=0;eye<2;++eye){
          pixelsBefore[0][eye]=fgprojection_fixture::pixel(world.views[eye].subImage.swapchain,1,1);
          pixelsBefore[1][eye]=fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,1,1);
        }
        runtime.failWait=UINT32_MAX;
        if(r.timeout) {
          const unsigned width=r.width<=2048?2048u:2600u,height=r.width<=2048?256u:1024u;
          for(unsigned i=0;i<runtime.chains.size();++i)if(runtime.chains[i]) {
            D3D11_TEXTURE2D_DESC desc{};runtime.chains[i]->images[0]->GetDesc(&desc);
            if(desc.Width==width&&desc.Height==height)runtime.failWait=i;
          }
          check(haveLast&&runtime.failWait!=UINT32_MAX,"FG FPS prepared: timeout targets an existing FPS backing only");
        }
        const auto ends=fgfps_fixture::submissions.size();
        const auto observed=h.uiSubmissionProbe.frames,fpsObserved=h.uiSubmissionProbe.fpsFrames;
        check(h.fgEndPrepared(&world,kind,nullptr,&ui)==XR_SUCCESS&&fgfps_fixture::submissions.size()==ends+1,
          "FG FPS prepared: actual FPS snapshot/upload and final xrEndFrame happen once");
        check(h.uiSubmissionProbe.frames==observed+1&&h.uiSubmissionProbe.fpsFrames==fpsObserved+1&&
          !h.uiSubmissionProbe.invalid&&h.uiSubmissionSequence==b.currentSequence&&h.uiSubmissionTime==b.currentPoseDisplayTime,
          "FG FPS prepared: real final-dispatch observer records the FPS frame without changing native B identity");
        check(worldBefore.matches(world)&&uiBefore.matches(ui),
          "FG FPS prepared: FPS upload preserves both rendered projection headers and every per-eye view byte");
        if(fgfps_fixture::submissions.size()==ends+1) {
          const auto& submitted=fgfps_fixture::submissions.back();const auto& quad=submitted.fps;
          check(submitted.layers==3&&submitted.projections==2&&submitted.quads==1&&submitted.lastQuad==2&&
            worldBefore.matches(submitted.scene[0])&&uiBefore.matches(submitted.scene[1])&&submitted.displayTime==fixture.fake.frameTime,
            "FG FPS prepared: dispatch receives unchanged rotated world/HUD views, one FPS quad and current display time");
          if(submitted.quads!=1||!quad.subImage.swapchain) {
            runtime.failWait=UINT32_MAX;continue;
          }
          if(!haveLast)anchor=quad;
          check(quad.space==h.view&&quad.eyeVisibility==XR_EYE_VISIBILITY_BOTH&&
            quad.layerFlags==(XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT|XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT)&&
            std::memcmp(&quad.pose,&anchor.pose,sizeof(quad.pose))==0,
            "FG FPS prepared: scene/seat rotation and raster revisions cannot change FPS VIEW pose or flags");
          if(r.timeout)check(fgfps_fixture::samePlacement(last,quad),
            "FG FPS prepared: timeout retains the previous released raster's complete crop, scale, pose and backing");
          else {
            D3D11_TEXTURE2D_DESC backing{};
            fgprojection_fixture::chain(quad.subImage.swapchain).images[0]->GetDesc(&backing);
            check(backing.Width==(sample==8?1536u:r.width>2048?2600u:2048u)&&
              backing.Height==(sample==8?512u:r.width>2048?1024u:256u),
              "FG FPS prepared: dynamic rasters exercise the actual small, full and medium swapchain tiers");
            check(quad.subImage.imageRect.offset.x==0&&quad.subImage.imageRect.offset.y==0&&
              quad.subImage.imageRect.extent.width==int32_t(r.width)&&quad.subImage.imageRect.extent.height==int32_t(r.height)&&
              quad.subImage.imageArrayIndex==0&&std::fabs(quad.size.width/r.width-metresPerPixel)<1e-9f&&
              std::fabs(quad.size.height/r.height-metresPerPixel)<1e-9f,
              "FG FPS prepared: changed raster dimensions retain matched crop and physical pixel scale across tiers");
            last=quad;lastPixel=uint32_t(channel)*0x01010101u;lastRasterRevision=raster.revision;haveLast=true;
          }
          auto& backing=fgprojection_fixture::chain(quad.subImage.swapchain);
          const auto actual=fgprojection_fixture::pixel(quad.subImage.swapchain,0,0);
          if(actual!=lastPixel||(r.timeout&&backing.acquired)) {
            const auto pending=fgprojection_fixture::texturePixel(backing.images[backing.index].Get(),0,0);
            std::printf("fg_fps_pixels,multiplier=%u,sample=%u,requested_revision=%llu,displayed_revision=%llu,timeout=%u,requested=%ux%u,submitted=%dx%d,chain=%p,acquired_index=%u,released_index=%u,acquire_pending=%u,expected=0x%08X,released_pixel=0x%08X,acquired_pixel=0x%08X\n",
              multiplier,sample,(unsigned long long)raster.revision,(unsigned long long)lastRasterRevision,unsigned(r.timeout),
              r.width,r.height,quad.subImage.imageRect.extent.width,quad.subImage.imageRect.extent.height,
              reinterpret_cast<void*>(quad.subImage.swapchain),backing.index,backing.releasedIndex,unsigned(backing.acquired),lastPixel,actual,pending);
          }
          check(actual==lastPixel,
            "FG FPS prepared: dispatch's released backing contains the expected current or timeout-retained pixels");
        }
        for(unsigned eye=0;eye<2;++eye)check(
          fgprojection_fixture::pixel(worldBefore.views[eye].subImage.swapchain,1,1)==pixelsBefore[0][eye]&&
          fgprojection_fixture::pixel(uiBefore.views[eye].subImage.swapchain,1,1)==pixelsBefore[1][eye],
          "FG FPS prepared: dynamic FPS upload leaves both eyes' rendered world and HUD pixels intact");
        runtime.failWait=UINT32_MAX;
      }
      check(h.uiSubmissionProbe.frames>0&&h.uiSubmissionProbe.fpsFrames>0&&h.uiSubmissionProbe.fpsImageChanges>0&&
        !h.uiSubmissionProbe.fpsPlacementChanges&&!h.uiSubmissionProbe.layoutChanges&&!h.uiSubmissionProbe.invalid,
        "FG FPS prepared: active instrumentation counts dynamic raster metadata while VIEW placement and layout remain invariant");
    }
    h.state.setEndFrameObserver(nullptr,nullptr);h.fgEnabled=false;
    check(h.stereo.drain()==XR_SUCCESS&&h.fgUiStereo.drain()==XR_SUCCESS,"FG FPS prepared: both actual renderers drain before source retirement");
    if(h.frameGeneration.acquired())check(h.frameGeneration.close(2000)==S_OK,"FG FPS prepared: negotiated provider closes after rendering drains");
    h.menu.close();check(h.stereo.shutdown()==XR_SUCCESS&&h.fgUiStereo.shutdown()==XR_SUCCESS,"FG FPS prepared: renderer swapchains retire after drain");
  }
  check(runtime.creates==runtime.destroys,"FG FPS prepared: backing tiers survive until drained session teardown");
  fgprojection_fixture::active=previousRuntime;fgbootstrap_fixture::provider=savedProvider;
  treatment_fixture::state={};fgfps_fixture::submissions.clear();
}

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
  runFgFpsPreparedCases(check,device,context);
}
}
