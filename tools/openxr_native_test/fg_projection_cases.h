#pragma once
#include <d3d12.h>

namespace edvr::openxr::test::fgprojection_fixture {
using Microsoft::WRL::ComPtr;
struct Chain {
  ComPtr<ID3D11Texture2D> images[2];
  unsigned index=0,calls=0,releasedIndex=UINT32_MAX;
  bool acquired=false,waited=false;
};
struct Runtime {
  ID3D11Device* device=nullptr;
  ID3D11DeviceContext* context=nullptr;
  std::vector<std::unique_ptr<Chain>> chains;
  unsigned failWait=UINT32_MAX,creates=0,destroys=0,ends=0,lastLayers=0;
  bool unorm=false;
  XrStructureType layerTypes[3]{};
  XrCompositionLayerProjectionView submitted[2][2]{};
  XrCompositionLayerFlags flags[2]{};
};
inline Runtime* active=nullptr;
inline Chain& chain(XrSwapchain value){return *reinterpret_cast<Chain*>(value);}
inline XrResult XRAPI_PTR formats(XrSession,uint32_t capacity,uint32_t* count,int64_t* out) {
  *count=1;if(capacity)out[0]=active->unorm?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR create(XrSession,const XrSwapchainCreateInfo* info,XrSwapchain* out) {
  auto value=std::make_unique<Chain>();
  D3D11_TEXTURE2D_DESC desc{};desc.Width=info->width;desc.Height=info->height;
  desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
  desc.BindFlags=D3D11_BIND_RENDER_TARGET;
  for(auto& image:value->images) {
    if(FAILED(active->device->CreateTexture2D(&desc,nullptr,&image)))return XR_ERROR_OUT_OF_MEMORY;
    D3D11_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT(info->format);view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11RenderTargetView> target;
    if(FAILED(active->device->CreateRenderTargetView(image.Get(),&view,&target)))return XR_ERROR_RUNTIME_FAILURE;
    const float sentinel[]={1,0,1,1};active->context->ClearRenderTargetView(target.Get(),sentinel);
  }
  *out=reinterpret_cast<XrSwapchain>(value.get());active->chains.push_back(std::move(value));++active->creates;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR destroy(XrSwapchain value) {
  for(auto& item:active->chains)if(item.get()==reinterpret_cast<Chain*>(value)){item.reset();++active->destroys;return XR_SUCCESS;}
  return XR_ERROR_HANDLE_INVALID;
}
inline XrResult XRAPI_PTR images(XrSwapchain value,uint32_t capacity,uint32_t* count,XrSwapchainImageBaseHeader* out) {
  *count=2;if(!capacity)return XR_SUCCESS;if(capacity<2)return XR_ERROR_SIZE_INSUFFICIENT;
  auto* typed=reinterpret_cast<XrSwapchainImageD3D11KHR*>(out);
  for(unsigned i=0;i<2;++i)typed[i].texture=chain(value).images[i].Get();return XR_SUCCESS;
}
inline XrResult XRAPI_PTR acquire(XrSwapchain value,const XrSwapchainImageAcquireInfo*,uint32_t* index) {
  auto& item=chain(value);if(item.acquired)return XR_ERROR_CALL_ORDER_INVALID;
  *index=item.index=item.calls++%2;item.acquired=true;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR wait(XrSwapchain value,const XrSwapchainImageWaitInfo*) {
  auto& item=chain(value);if(!item.acquired)return XR_ERROR_CALL_ORDER_INVALID;
  for(unsigned i=0;i<active->chains.size();++i)if(active->chains[i].get()==&item&&i==active->failWait)return XR_TIMEOUT_EXPIRED;
  item.waited=true;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR release(XrSwapchain value,const XrSwapchainImageReleaseInfo*) {
  auto& item=chain(value);if(!item.acquired||!item.waited)return XR_ERROR_CALL_ORDER_INVALID;
  item.releasedIndex=item.index;
  item.acquired=item.waited=false;return XR_SUCCESS;
}
inline XrResult XRAPI_PTR end(XrSession session,const XrFrameEndInfo* info) {
  ++active->ends;active->lastLayers=info->layerCount;
  for(unsigned layer=0;layer<3;++layer)
    active->layerTypes[layer]=layer<info->layerCount?info->layers[layer]->type:XR_TYPE_UNKNOWN;
  for(unsigned layer=0;layer<info->layerCount&&layer<2;++layer) {
    if(info->layers[layer]->type!=XR_TYPE_COMPOSITION_LAYER_PROJECTION)continue;
    const auto& projection=*reinterpret_cast<const XrCompositionLayerProjection*>(info->layers[layer]);
    active->flags[layer]=projection.layerFlags;
    for(unsigned eye=0;eye<2;++eye)active->submitted[layer][eye]=projection.views[eye];
  }
  return launch_fixture::endFrame(session,info);
}
inline StereoDispatch dispatch(){return {formats,create,destroy,images,acquire,wait,release};}
inline uint32_t texturePixel(ID3D11Texture2D* texture,unsigned x,unsigned y) {
  if(!texture)return UINT32_MAX;
  D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
  desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
  ComPtr<ID3D11Texture2D> read;if(FAILED(active->device->CreateTexture2D(&desc,nullptr,&read)))return UINT32_MAX;
  active->context->CopyResource(read.Get(),texture);D3D11_MAPPED_SUBRESOURCE map{};
  if(FAILED(active->context->Map(read.Get(),0,D3D11_MAP_READ,0,&map)))return UINT32_MAX;
  uint32_t result=0;std::memcpy(&result,static_cast<const char*>(map.pData)+y*map.RowPitch+4*x,4);
  active->context->Unmap(read.Get(),0);return result;
}
inline uint32_t pixel(XrSwapchain value,unsigned x,unsigned y) {
  // Composition uses the last successfully released image. A later acquire
  // whose wait times out must not redirect a readback to that pending image.
  auto& item=chain(value);
  return item.releasedIndex<2?texturePixel(item.images[item.releasedIndex].Get(),x,y):UINT32_MAX;
}
}

namespace edvr::openxr::test {
template<class Check> void runFgIndependentProjectionCases(Check check,ID3D11Device* device,ID3D11DeviceContext* context) {
  using Microsoft::WRL::ComPtr;
  using namespace fgbootstrap_fixture;
  constexpr unsigned maxPhases=6,uiRole=2*maxPhases,worldRole=uiRole+2,alphaUiRole=worldRole+2,resourceCount=alphaUiRole+2;
  // Match the publisher's D3D12 shared-resource/fence contract. Keyed D3D11
  // resources have a different ownership protocol and cannot stand in for it.
  struct Module {HMODULE value;~Module(){if(value)FreeLibrary(value);}} module{
    LoadLibraryExW(L"d3d12.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)};
  ComPtr<ID3D11Texture2D> sources[resourceCount];HANDLE handles[resourceCount]{};
  ComPtr<ID3D11Device5> device5;ComPtr<ID3D11Fence> ready;HANDLE readyHandle=nullptr;
  ComPtr<IDXGIDevice> producerDxgi;ComPtr<IDXGIAdapter> producerAdapter;
  ComPtr<ID3D12Device> producer;ComPtr<ID3D12CommandQueue> queue;
  ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> commands;
  ComPtr<ID3D12Fence> producerFence;ComPtr<ID3D12Resource> upload,sharedSources[resourceCount];
  struct Handles {
    HANDLE* values;unsigned count;HANDLE* fence;
    ~Handles(){for(unsigned i=0;i<count;++i)if(values[i])CloseHandle(values[i]);if(*fence)CloseHandle(*fence);}
  } handlesOwner{handles,resourceCount,&readyHandle};
  using CreateDevice12=HRESULT(WINAPI*)(IUnknown*,D3D_FEATURE_LEVEL,REFIID,void**);
  const auto create12=module.value?reinterpret_cast<CreateDevice12>(GetProcAddress(module.value,"D3D12CreateDevice")):nullptr;
  D3D12_COMMAND_QUEUE_DESC queueDesc{};queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
  bool shared=create12&&SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&device5)))&&
    SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&producerDxgi)))&&SUCCEEDED(producerDxgi->GetAdapter(&producerAdapter))&&
    SUCCEEDED(create12(producerAdapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&producer)))&&
    SUCCEEDED(producer->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue)))&&
    SUCCEEDED(producer->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))&&
    SUCCEEDED(producer->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)))&&
    SUCCEEDED(producer->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&producerFence)))&&
    SUCCEEDED(producer->CreateSharedHandle(producerFence.Get(),nullptr,GENERIC_ALL,nullptr,&readyHandle))&&
    SUCCEEDED(device5->OpenSharedFence(readyHandle,IID_PPV_ARGS(&ready)));
  D3D12_HEAP_PROPERTIES uploadHeap{};uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
  uploadHeap.CreationNodeMask=uploadHeap.VisibleNodeMask=1;
  D3D12_RESOURCE_DESC uploadDesc{};uploadDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
  uploadDesc.Width=resourceCount*1024;uploadDesc.Height=1;uploadDesc.DepthOrArraySize=uploadDesc.MipLevels=1;uploadDesc.SampleDesc.Count=1;
  uploadDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if(shared)shared=SUCCEEDED(producer->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&uploadDesc,
    D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)));
  void* mapped=nullptr;const D3D12_RANGE noRead{0,0};
  if(shared)shared=SUCCEEDED(upload->Map(0,&noRead,&mapped))&&mapped;
  constexpr uint32_t hudColors[2]={0xff0080ff,0xff00ff00};
  constexpr uint32_t alphaHudColors[2]={0x800080ff,0x4000ff00};
  constexpr uint32_t stereoHudColors[2]={0x80404080,0x80804040};
  const auto worldColor=[](unsigned phase,unsigned eye){return 0xff302010u+phase*0x00040302u+eye*0x000a0503u;};
  for(unsigned role=0;role<resourceCount&&shared;++role) {
    const unsigned eye=role%2,phase=role/2;uint32_t pixels[16]{};
    if(role<uiRole)for(auto& value:pixels)value=worldColor(phase,eye);
    if(role>=worldRole&&role<alphaUiRole)for(auto& value:pixels)value=worldColor(0,eye);
    if(role==eye||role==uiRole+eye)pixels[5]=hudColors[eye];
    if(role==alphaUiRole+eye)pixels[5]=alphaHudColors[eye];
    // A second translucent marker has crossed stereo disparity. Its position
    // must survive every native/generated transition, with no peer-eye copy.
    if(role==alphaUiRole+eye)pixels[8+2-eye]=stereoHudColors[eye];
    for(unsigned row=0;row<4;++row)std::memcpy(static_cast<char*>(mapped)+role*1024+row*256,pixels+row*4,16);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=4;
    desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    shared=SUCCEEDED(producer->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,
      D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&sharedSources[role])))&&
      SUCCEEDED(producer->CreateSharedHandle(sharedSources[role].Get(),nullptr,GENERIC_ALL,nullptr,&handles[role]));
    if(shared) {
      D3D12_TEXTURE_COPY_LOCATION destination{};destination.pResource=sharedSources[role].Get();
      destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      D3D12_TEXTURE_COPY_LOCATION from{};from.pResource=upload.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      from.PlacedFootprint.Offset=role*1024;from.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,4,4,1,256};
      commands->CopyTextureRegion(&destination,0,0,0,&from,nullptr);
      D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      barrier.Transition={sharedSources[role].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON};commands->ResourceBarrier(1,&barrier);
    }
  }
  if(mapped)upload->Unmap(0,nullptr);
  check(shared,"FG projection: shared world-only phases and native RGBA coverage");if(!shared)return;
  const bool closed=SUCCEEDED(commands->Close());
  if(closed){ID3D12CommandList* lists[]={commands.Get()};queue->ExecuteCommandLists(1,lists);}
  const bool signalled=closed&&SUCCEEDED(queue->Signal(producerFence.Get(),1));
  const auto readyUntil=GetTickCount64()+2000;
  while(signalled&&ready->GetCompletedValue()<1&&GetTickCount64()<readyUntil)Sleep(1);
  check(signalled&&ready->GetCompletedValue()==1,"FG projection: immutable source fence completed");
  if(!signalled||ready->GetCompletedValue()!=1)return;
  for(unsigned role=0;role<resourceCount&&shared;++role)
    shared=SUCCEEDED(device5->OpenSharedResource1(handles[role],IID_PPV_ARGS(&sources[role])));
  check(shared,"FG projection: immutable D3D12 producer images open on the XR D3D11 device");if(!shared)return;
  for(bool unorm:{false,true}) {
    fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;runtime.unorm=unorm;
    fgprojection_fixture::active=&runtime;
    check(fgprojection_fixture::texturePixel(sources[2].Get(),1,1)==worldColor(1,0)&&
      fgprojection_fixture::texturePixel(sources[uiRole].Get(),1,1)==hudColors[0],
      "FG projection: immutable provider pixels are initialized before import or rendering");
    for(bool transparent:{false,true}) {
      const Dispatch frameApi{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
        launch_fixture::wait,launch_fixture::beginFrame,fgprojection_fixture::end};
      launch_fixture::Fixture fixture(false,&frameApi);auto& h=fixture.host;
      provider={};provider.allowed=true;provider.rejectRequest2=!transparent;provider.rejectRequest3=transparent;
      const unsigned requestVersion=transparent?3u:2u;
      check(h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration,true,transparent)==E_NOINTERFACE&&
        provider.requestVersion==requestVersion&&!h.frameGeneration.acquired(),"FG projection: rejected request2/3 never silently acquires an older HUD contract");
      provider.rejectRequest2=provider.rejectRequest3=false;
      const bool acquired=h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration,true,transparent)==S_OK;
      check(acquired&&provider.requestVersion==requestVersion&&h.frameGeneration.independentUiProjection()&&
        h.frameGeneration.transparentUiProjection()==transparent,"FG projection: request2/3 negotiates immutable HUD semantics while table/status/source stay version1");
      if(!acquired)continue;
      fixture.fake.shouldRender=true;
      check(fixture.initialized,"FG projection: real boundary dispatch");
      for(auto& view:h.sizes){view={XR_TYPE_VIEW_CONFIGURATION_VIEW};view.recommendedImageRectWidth=view.recommendedImageRectHeight=4;
        view.maxImageRectWidth=view.maxImageRectHeight=4;view.maxSwapchainSampleCount=1;}
      const auto api=fgprojection_fixture::dispatch();h.fpsLayerCount=2;h.fgUiProjectionAttempted=true;
      const auto initialCreates=runtime.creates;
      const bool initialized=h.stereo.initialize(api,h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
        h.fgUiStereo.initialize(api,h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
        h.frameGeneration.initializeConsumer(device,context)==S_OK;
      h.fgUiProjectionReady=initialized;
      check(initialized&&runtime.creates==initialCreates+4,"FG projection: independent renderer owns exactly two additional reusable swapchains");
      if(!initialized){h.frameGeneration.close(2000);continue;}
      ComPtr<IDXGIDevice> dxgi;ComPtr<IDXGIAdapter> adapter;DXGI_ADAPTER_DESC adapterDesc{};
      check(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi)))&&SUCCEEDED(dxgi->GetAdapter(&adapter))&&
        SUCCEEDED(adapter->GetDesc(&adapterDesc)),"FG projection: source adapter identity");
      const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
      h.fgConfig=7;h.fgHistory=3;
      auto& storage=h.frameGeneration.images();
      const auto retire=[&] {
        check(h.stereo.drain()==XR_SUCCESS&&h.fgUiStereo.drain()==XR_SUCCESS,"FG projection: both read owners drain");
        storage.ready=false;const auto until=GetTickCount64()+2000;HRESULT done;
        while((done=h.frameGeneration.collectImportPins())==S_FALSE&&GetTickCount64()<until)Sleep(1);
        check(done==S_OK,"FG projection: import retirement follows every copied phase and HUD plane");
      };
      for(unsigned multiplier:{2u,5u,6u}) {
        auto& b=provider.batch;b={sizeof(EdvrFgBatch),EDVR_FG_BATCH_VERSION_5};b.token=&provider;b.allocationId=700;
        b.generation=epoch.generation;b.referenceGeneration=epoch.reference;b.configGeneration=epoch.config;b.historyGeneration=epoch.history;
        b.previousSequence=70;b.currentSequence=71;b.currentPoseDisplayTime=1000000000;b.previousPoseDisplayTime=b.currentPoseDisplayTime-10*multiplier;
        b.multiplier=multiplier;b.generatedCount=multiplier-1;b.phaseMask=edvrFgFullPhaseMask(multiplier);
        b.width=b.height=4;b.format=DXGI_FORMAT_R8G8B8A8_UNORM;b.readyFence=readyHandle;b.readyValue=1;
        b.adapterLuidLow=adapterDesc.AdapterLuid.LowPart;b.adapterLuidHigh=adapterDesc.AdapterLuid.HighPart;
        b.uiFlags=transparent?EDVR_FG_UI_NATIVE_ALPHA_PROJECTION:EDVR_FG_UI_NATIVE_PROJECTION;
        for(unsigned eye=0;eye<2;++eye) {
          auto& a=b.previousViews[eye];auto& z=b.currentViews[eye];a.orientation[3]=z.orientation[3]=1;
          a.position[0]=eye?.032f:-.032f;z.position[0]=a.position[0]+.025f;
          a.fov[0]=z.fov[0]=-.7f;a.fov[1]=z.fov[1]=.8f;a.fov[2]=z.fov[2]=.6f;a.fov[3]=z.fov[3]=-.65f;
          for(unsigned phase=0;phase<multiplier;++phase)b.textures[phase][eye]=handles[2*phase+eye];
          b.uiTextures[eye]=handles[(transparent?alphaUiRole:uiRole)+eye];b.nativeWorldTextures[eye]=handles[worldRole+eye];
        }
        provider.taken=false;std::optional<EdvrFgBatch> behind;const auto now=b.currentPoseDisplayTime+(2*multiplier-1)*10;
        check(h.frameGeneration.poll(epoch.generation,epoch.reference,epoch.config,multiplier,4,4,now,epoch.history,70,behind)==S_OK&&
          storage.ready&&storage.metadata.uiFlags==b.uiFlags,"FG projection: negotiated importer accepts its complete flag2/4 batch");
        if(!storage.ready)continue;
        h.fgBootstrap.clear();h.fgBootstrap.sync(epoch);h.fgDisplayedSequence=70;EdvrFgStatus status{};status.historyGeneration=3;
        check(h.fgPrepareImages(status,now,10,true)==fghandoff::Images::Generated&&storage.next==multiplier-1,
          "FG projection: bilateral25mm translation selects the original last2x/5x/6x phase");
        XrCompositionLayerProjection world{},ui{};bool hasUi=false;const auto endsBefore=runtime.ends;
        const auto drawn=h.fgRenderPrepared(multiplier-1,world,hasUi,&ui);
        check(drawn==XR_SUCCESS&&hasUi&&runtime.ends==endsBefore,"FG projection: prepare both complete stereo layers before first End");
        if(drawn!=XR_SUCCESS){retire();continue;}
        check(world.space==ui.space&&world.views!=ui.views&&world.views[0].subImage.swapchain!=ui.views[0].subImage.swapchain&&
          ui.layerFlags==XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,"FG projection: independent backing and premultiplied alpha flag survive rendering");
        for(unsigned eye=0;eye<2;++eye) {
          const auto expected=fgschedule::view(b.previousViews[eye],b.currentViews[eye],float(multiplier-1)/multiplier);
          check(std::fabs(world.views[eye].pose.position.x-expected.pose.position.x)<1e-6f&&
            std::fabs(ui.views[eye].pose.position.x-b.currentViews[eye].position[0])<1e-6f&&
            world.views[eye].fov.angleLeft==expected.fov.angleLeft&&ui.views[eye].fov.angleRight==b.currentViews[eye].fov[1],
            "FG projection: original phase and B per-eye physical poses/FOV remain distinct");
          const auto worldPixel=fgprojection_fixture::pixel(world.views[eye].subImage.swapchain,1,1);
          const auto hudPixel=fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,1,1);
          const auto transparentPixel=fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,0,0);
          const auto expectedHud=transparent?alphaHudColors[eye]:hudColors[eye];
          if(worldPixel!=worldColor(multiplier-1,eye)||hudPixel!=expectedHud||transparentPixel!=0) {
            std::printf("FG projection pixels unorm=%u multiplier=%u eye=%u world=%08x expected=%08x hud=%08x expected=%08x transparent=%08x\n",
              unsigned(unorm),multiplier,eye,worldPixel,worldColor(multiplier-1,eye),hudPixel,expectedHud,transparentPixel);
            std::printf("FG projection inputs source_world=%08x source_hud=%08x imported_world=%08x imported_hud=%08x\n",
              fgprojection_fixture::texturePixel(sources[2*(multiplier-1)+eye].Get(),1,1),
              fgprojection_fixture::texturePixel(sources[uiRole+eye].Get(),1,1),
              fgprojection_fixture::texturePixel(storage.phases[multiplier-1].texture(vr::EVREye(eye)),1,1),
              fgprojection_fixture::texturePixel(storage.nativeUi.texture(vr::EVREye(eye)),1,1));
          }
          check(worldPixel==worldColor(multiplier-1,eye)&&hudPixel==expectedHud&&transparentPixel==0,
            "FG projection: actual world pixels remain HUD-free; native HUD and transparent alpha exist before End");
          if(transparent)check(fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,2-eye,2)==stereoHudColors[eye]&&
            fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,1+eye,2)==0,
            "FG projection: generated native HUD preserves crossed stereo disparity without a ghost in the peer location");
        }
        fixture.fake.frameTime=now;
        check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,NativePresentationKind::Generated,&storage.metadata,&ui)==XR_SUCCESS&&
          runtime.ends==endsBefore+1&&runtime.lastLayers==2&&runtime.submitted[1][0].pose.position.x==ui.views[0].pose.position.x,
          "FG projection: one End submits world then native B HUD under a two-layer budget");
        retire();
      }
      check(provider.retired==3&&provider.discarded==0&&provider.released==3,"FG projection: every generated import retires once; no queued reads are discarded");
      if(storage.metadata.generatedCount==5&&storage.nativeUi.texture(vr::Eye_Left)) {
        XrCompositionLayerProjection world{},ui{};bool hasUi=false;
        h.fgUiProjectionReady=false;const auto creates=runtime.creates;
        check(h.fgRenderPrepared(0,world,hasUi,&ui)==XR_SUCCESS&&!hasUi&&!ui.viewCount&&runtime.creates==creates&&
          fgprojection_fixture::pixel(world.views[0].subImage.swapchain,1,1)==hudColors[0],
          "FG projection: unavailable HUD renderer presents the intact native endpoint without further allocations");
        fixture.fake.frameTime+=10;
        check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,NativePresentationKind::Native)==XR_SUCCESS&&runtime.lastLayers==1,
          "FG projection: setup refusal submits one complete native projection");
        retire();h.fgUiProjectionReady=true;
        check(h.fgRenderPrepared(0,world,hasUi,&ui)==XR_SUCCESS&&hasUi==transparent&&ui.viewCount==(transparent?2u:0u)&&
          fgprojection_fixture::pixel(world.views[0].subImage.swapchain,1,1)==(transparent?worldColor(0,0):hudColors[0]),
          "FG projection: transparent HUD keeps its independent native endpoint; legacy coverage retains the complete image");
        if(transparent)for(unsigned eye=0;eye<2;++eye) {
          check(hasUi&&fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,1,1)==alphaHudColors[eye]&&
            ui.views[eye].pose.position.x==storage.metadata.currentViews[eye].position[0],
            "FG projection: native and generated phases retain the same real HUD pixels and B pose in each eye");
          check(hasUi&&fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,2-eye,2)==stereoHudColors[eye]&&
            fgprojection_fixture::pixel(ui.views[eye].subImage.swapchain,1+eye,2)==0,
            "FG projection: native endpoint retains the generated HUD's stereo disparity and transparent peer location");
        }
        fixture.fake.frameTime+=10;
        check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,NativePresentationKind::Native,nullptr,hasUi?&ui:nullptr)==XR_SUCCESS&&
          runtime.lastLayers==(transparent?2u:1u),
          "FG projection: native endpoint uses the generated-frame HUD topology only for transparent HUD");
        retire();
        const bool retained=SUCCEEDED(h.fgFallback.initialize(device))&&SUCCEEDED(h.fgWorldFallback.initialize(device))&&
          SUCCEEDED(h.fgUiFallback.initialize(device))&&storage.phases[0].exchangeBuffers(h.fgFallback)&&
          storage.nativeWorld.exchangeBuffers(h.fgWorldFallback)&&storage.nativeUi.exchangeBuffers(h.fgUiFallback);
        check(retained,"FG projection: retained full native, raw world and HUD buffers travel together");
        if(retained) {
          h.fgSplitFallbackValid=true;h.fgFallbackUiFlags=storage.metadata.uiFlags;
          h.fgFallbackTime=storage.metadata.currentPoseDisplayTime;
          for(unsigned eye=0;eye<2;++eye)h.fgFallbackViews[eye]=fgschedule::view(storage.metadata.currentViews[eye],storage.metadata.currentViews[eye],1.f);
          check(h.fgRenderFallback(world,ui,hasUi)==XR_SUCCESS&&hasUi==transparent&&ui.viewCount==(transparent?2u:0u)&&
            fgprojection_fixture::pixel(world.views[1].subImage.swapchain,1,1)==(transparent?worldColor(0,1):hudColors[1])&&
            world.views[1].pose.position.x==h.fgFallbackViews[1].pose.position.x,
            "FG projection: repeated transparent native keeps the same HUD projection; legacy native remains complete");
          fixture.fake.frameTime+=10;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,NativePresentationKind::Repeated,nullptr,hasUi?&ui:nullptr)==XR_SUCCESS&&
            runtime.lastLayers==(transparent?2u:1u),
            "FG projection: repeated native preserves the transparent HUD layer ordering");
          retire();
          h.fpsLayerCount=3;
          XrCompositionLayerQuad fps{XR_TYPE_COMPOSITION_LAYER_QUAD};fps.space=h.view;fps.pose.orientation.w=1;
          fps.size={1,1};fps.subImage=world.views[0].subImage;
          fixture.fake.frameTime+=10;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.boundary.prepared(&world,hasUi?&ui:nullptr,&fps)==XR_SUCCESS&&
            runtime.lastLayers==(transparent?3u:2u)&&runtime.layerTypes[transparent?2u:1u]==XR_TYPE_COMPOSITION_LAYER_QUAD,
            "FG projection: native/repeated transparent presentation keeps FPS in the same slot as generated presentation");
          // Exercise the already-supported three-header boundary without a
          // settings/menu provider: the optional quad follows both projections.
          h.fpsLayerCount=3;
          check(h.fgRenderProjectionPair(h.fgFallbackViews,h.fgWorldFallback,h.fgFallbackViews,h.fgUiFallback,world,ui)==XR_SUCCESS,
            "FG projection: explicit generated-layer fixture prepares both projections for the FPS budget check");
          fps.size={1,1};fps.subImage=ui.views[0].subImage;
          fixture.fake.frameTime+=10;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.boundary.prepared(&world,&ui,&fps)==XR_SUCCESS&&runtime.lastLayers==3,
            "FG projection: world/HUD/FPS fit the three-layer boundary in that order");
          fixture.fake.shouldRender=false;fixture.fake.frameTime+=10;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,NativePresentationKind::Repeated,nullptr,&ui)==XR_SUCCESS&&runtime.lastLayers==0,
            "FG projection: no-render closes once with zero layers even when both projections exist");
          fixture.fake.shouldRender=true;
          const bool features=h.features.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK;
          check(features,"FG projection: existing native-feature provider admits a real comfort fade");
          if(features) {
            h.featureFrameKnown=true;h.featureFrame.fadeAlpha=.5f;
            check(h.fgRenderFallback(world,ui,hasUi)==XR_SUCCESS&&!hasUi&&!ui.viewCount,
              "FG projection: partial fade uses the full native fallback and omits independent HUD");
            fixture.fake.frameTime+=10;
            check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&world,NativePresentationKind::Repeated)==XR_SUCCESS&&runtime.lastLayers==1,
              "FG projection: fade presents one complete native projection, with no unfaded HUD");
            h.featureFrameKnown=false;h.features.close();retire();
          }
          // A timeout after left HUD submission cannot publish half a stereo
          // pair or abandon the GPU-read owner. Close this slot empty once.
          runtime.failWait=initialCreates+3;const auto ends=runtime.ends;const auto* retainedUi=h.fgUiFallback.texture(vr::Eye_Left);
          check(h.fgRenderProjectionPair(h.fgFallbackViews,h.fgWorldFallback,h.fgFallbackViews,h.fgUiFallback,world,ui)==XR_TIMEOUT_EXPIRED&&
            h.fgUiStereo.needsGpuDrain()&&h.fgUiFallback.texture(vr::Eye_Left)==retainedUi&&runtime.ends==ends,
            "FG projection: partial HUD failure retains pixels/read ownership and submits no partial End");
          fixture.fake.frameTime+=10;
          check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(nullptr,NativePresentationKind::Empty)==XR_SUCCESS&&
            runtime.ends==ends+1&&runtime.lastLayers==0&&h.fgEndPrepared(nullptr,NativePresentationKind::Empty)==XR_ERROR_CALL_ORDER_INVALID&&runtime.ends==ends+1,
            "FG projection: failure closes empty once, without an End retry");
          runtime.failWait=UINT32_MAX;retire();
        }
      }
      check(h.frameGeneration.close(2000)==S_OK&&!h.frameGeneration.independentUiProjection(),"FG projection: confirmed close clears negotiated capability");
      check(h.stereo.shutdown()==XR_SUCCESS&&h.fgUiStereo.shutdown()==XR_SUCCESS&&runtime.destroys==runtime.creates,
        "FG projection: both drained swapchain sets release exactly once");
    }
    fgprojection_fixture::active=nullptr;provider={};
  }
}
}
