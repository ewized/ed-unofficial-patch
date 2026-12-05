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
template<class Check> void runFgComposedProjectionCases(Check check,ID3D11Device* device,ID3D11DeviceContext* context) {
  using Microsoft::WRL::ComPtr;
  using namespace fgbootstrap_fixture;
  constexpr unsigned maxPhases=6,uiRole=2*maxPhases,worldRole=uiRole+2,resourceCount=worldRole+2;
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
  constexpr uint32_t stereoHudColors[2]={0xff404080,0xff804040};
  const auto worldColor=[](unsigned phase,unsigned eye){return 0xff302010u+phase*0x00040302u+eye*0x000a0503u;};
  for(unsigned role=0;role<resourceCount&&shared;++role) {
    const unsigned eye=role%2,phase=role/2;uint32_t pixels[16]{};
    if(role<uiRole) {
      for(auto& value:pixels)value=worldColor(phase,eye);
      // The provider has already recomposed these markers into every phase.
      // Distinct stereo positions expose any second HUD blend or peer copy.
      pixels[5]=hudColors[eye];pixels[8+2-eye]=stereoHudColors[eye];
    } else if(role<worldRole)for(auto& value:pixels)value=0xff00ffffu;
    else for(auto& value:pixels)value=worldColor(0,eye);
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
  check(shared,"FG projection: shared complete phases and distinct poisoned legacy planes");if(!shared)return;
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
  {
    launch_fixture::Fixture fixture;auto& h=fixture.host;
    provider={};provider.allowed=true;
    const bool acquired=h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK&&
      h.frameGeneration.initializeConsumer(device,context)==S_OK;
    check(acquired&&provider.requestVersion==EDVR_NATIVE_FRAME_GENERATION_VERSION_4,
      "FG composed contract: runtime explicitly requests the V4 NVIDIA UIR composed-output contract");
    if(acquired) {
      DXGI_ADAPTER_DESC adapterDesc{};producerAdapter->GetDesc(&adapterDesc);
      for(unsigned flags:{EDVR_FG_UI_NATIVE_COVERAGE,EDVR_FG_UI_NATIVE_PROJECTION,EDVR_FG_UI_NATIVE_ALPHA_PROJECTION}) {
        auto& b=provider.batch;b={sizeof(EdvrFgBatch),EDVR_FG_BATCH_VERSION_5};b.token=&provider;b.allocationId=701;
        b.generation=h.runtimeGeneration;b.referenceGeneration=h.poses.read().originGeneration;
        b.configGeneration=7;b.historyGeneration=3;b.previousSequence=70;b.currentSequence=71;
        b.currentPoseDisplayTime=1000000000;b.previousPoseDisplayTime=b.currentPoseDisplayTime-20;
        b.multiplier=2;b.generatedCount=1;b.phaseMask=3;b.width=b.height=4;
        b.format=DXGI_FORMAT_R8G8B8A8_UNORM;b.readyFence=readyHandle;b.readyValue=1;b.uiFlags=flags;
        b.adapterLuidLow=adapterDesc.AdapterLuid.LowPart;b.adapterLuidHigh=adapterDesc.AdapterLuid.HighPart;
        for(unsigned eye=0;eye<2;++eye) {
          auto& a=b.previousViews[eye];auto& z=b.currentViews[eye];a.orientation[3]=z.orientation[3]=1;
          a.fov[0]=z.fov[0]=a.fov[3]=z.fov[3]=-.7f;a.fov[1]=z.fov[1]=a.fov[2]=z.fov[2]=.7f;
          for(unsigned phase=0;phase<2;++phase)b.textures[phase][eye]=handles[2*phase+eye];
          b.uiTextures[eye]=handles[uiRole+eye];b.nativeWorldTextures[eye]=handles[worldRole+eye];
        }
        provider.taken=false;std::optional<EdvrFgBatch> behind;
        const auto result=h.frameGeneration.poll(b.generation,b.referenceGeneration,b.configGeneration,2,4,4,
          b.currentPoseDisplayTime+30,b.historyGeneration,70,behind);
        check(result==E_INVALIDARG&&!h.frameGeneration.images().ready&&!behind,
          "FG composed contract: separate legacy or independent HUD planes are rejected before presentation");
        h.frameGeneration.images().ready=false;
        const auto until=GetTickCount64()+2000;
        while(h.frameGeneration.collectImportPins()==S_FALSE&&GetTickCount64()<until)Sleep(1);
      }
    }
    check(h.frameGeneration.close(2000)==S_OK,"FG composed contract: importer drains and closes after rejection");
    provider={};
  }
  for(bool unorm:{false,true}) {
    fgprojection_fixture::Runtime runtime;runtime.device=device;runtime.context=context;runtime.unorm=unorm;
    fgprojection_fixture::active=&runtime;
    const Dispatch frameApi{launch_fixture::poll,launch_fixture::beginSession,launch_fixture::endSession,
      launch_fixture::wait,launch_fixture::beginFrame,fgprojection_fixture::end};
    launch_fixture::Fixture fixture(false,&frameApi);auto& h=fixture.host;
    provider={};provider.allowed=true;provider.rejectRequest2=provider.rejectRequest3=true;
    const bool acquired=h.frameGeneration.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration,true,true)==S_OK;
    check(acquired&&provider.requestVersion==EDVR_NATIVE_FRAME_GENERATION_VERSION_4,
      "FG projection: former projection hints cannot override the explicit V4 composed-output contract");
    if(!acquired)continue;
    fixture.fake.shouldRender=true;
    for(auto& size:h.sizes){size={XR_TYPE_VIEW_CONFIGURATION_VIEW};size.recommendedImageRectWidth=size.recommendedImageRectHeight=4;
      size.maxImageRectWidth=size.maxImageRectHeight=4;size.maxSwapchainSampleCount=1;}
    const auto initialCreates=runtime.creates;h.fpsLayerCount=1;
    const bool initialized=fixture.initialized&&
      h.stereo.initialize(fgprojection_fixture::dispatch(),h.session,device,h.sizes,nullptr,nullptr,true)==XR_SUCCESS&&
      h.frameGeneration.initializeConsumer(device,context)==S_OK;
    check(initialized&&runtime.creates==initialCreates+2,
      "FG projection: complete output requires exactly one stereo swapchain set under a one-layer budget");
    if(!initialized){h.frameGeneration.close(2000);continue;}
    DXGI_ADAPTER_DESC adapterDesc{};
    check(SUCCEEDED(producerAdapter->GetDesc(&adapterDesc)),"FG projection: source adapter identity");
    const fgbootstrap::Epoch epoch{h.runtimeGeneration,7,h.poses.read().originGeneration,3};
    h.fgConfig=7;h.fgHistory=3;
    auto& storage=h.frameGeneration.images();
    const auto retire=[&] {
      check(h.stereo.drain()==XR_SUCCESS,"FG projection: one presentation read owner drains");
      storage.ready=false;const auto until=GetTickCount64()+2000;HRESULT done;
      while((done=h.frameGeneration.collectImportPins())==S_FALSE&&GetTickCount64()<until)Sleep(1);
      check(done==S_OK,"FG projection: all composed phase copies retire before the next import");
    };
    for(unsigned multiplier:{2u,5u,6u}) {
      auto& b=provider.batch;b={sizeof(EdvrFgBatch),EDVR_FG_BATCH_VERSION_5};b.token=&provider;b.allocationId=700;
      b.generation=epoch.generation;b.referenceGeneration=epoch.reference;b.configGeneration=epoch.config;b.historyGeneration=epoch.history;
      b.previousSequence=70;b.currentSequence=71;b.currentPoseDisplayTime=1000000000;b.previousPoseDisplayTime=b.currentPoseDisplayTime-10*multiplier;
      b.multiplier=multiplier;b.generatedCount=multiplier-1;b.phaseMask=edvrFgFullPhaseMask(multiplier);
      b.width=b.height=4;b.format=DXGI_FORMAT_R8G8B8A8_UNORM;b.readyFence=readyHandle;b.readyValue=1;
      b.adapterLuidLow=adapterDesc.AdapterLuid.LowPart;b.adapterLuidHigh=adapterDesc.AdapterLuid.HighPart;
      for(unsigned eye=0;eye<2;++eye) {
        auto& a=b.previousViews[eye];auto& z=b.currentViews[eye];
        a.orientation[1]=std::sin(-.08f);a.orientation[3]=std::cos(-.08f);
        z.orientation[1]=std::sin(.12f);z.orientation[3]=std::cos(.12f);
        a.position[0]=eye?.032f:-.032f;z.position[0]=a.position[0]+.025f;
        a.fov[0]=z.fov[0]=-.7f;a.fov[1]=z.fov[1]=.8f;a.fov[2]=z.fov[2]=.6f;a.fov[3]=z.fov[3]=-.65f;
        for(unsigned phase=0;phase<multiplier;++phase)b.textures[phase][eye]=handles[2*phase+eye];
      }
      provider.taken=false;std::optional<EdvrFgBatch> behind;const auto now=b.currentPoseDisplayTime+(2*multiplier-1)*10;
      const auto copies=h.frameGeneration.pollCounts().eyeCopies;
      check(h.frameGeneration.poll(epoch.generation,epoch.reference,epoch.config,multiplier,4,4,now,epoch.history,70,behind)==S_OK&&
        storage.ready&&!storage.metadata.uiFlags&&h.frameGeneration.pollCounts().eyeCopies==copies+2*multiplier,
        "FG projection: importer accepts exact complete stereo phases without any native HUD/world side copies");
      if(!storage.ready)continue;
      h.fgBootstrap.clear();h.fgBootstrap.sync(epoch);h.fgDisplayedSequence=70;EdvrFgStatus status{};status.historyGeneration=3;
      check(h.fgPrepareImages(status,now,10,true)==fghandoff::Images::Generated&&storage.next==multiplier-1,
        "FG projection: translated and rotated composed output admits the original last 2x/5x/6x phase");
      for(unsigned phase=0;phase<multiplier;++phase) {
        XrCompositionLayerProjection composed{};const auto endsBefore=runtime.ends;
        const auto drawn=h.fgRenderPrepared(phase,composed);
        check(drawn==XR_SUCCESS&&composed.viewCount==2&&runtime.ends==endsBefore,
          "FG projection: complete native or generated stereo is prepared before the sole End");
        if(drawn!=XR_SUCCESS)continue;
        check(composed.layerFlags==0&&h.uiSubmissionSequence==0&&h.uiSubmissionTime==0,
          "FG projection: complete output carries no independent HUD blend flag or native-HUD pose identity");
        for(unsigned eye=0;eye<2;++eye) {
          const auto expected=fgschedule::view(phase?b.previousViews[eye]:b.currentViews[eye],b.currentViews[eye],
            phase?float(phase)/multiplier:1.f);
          check(std::fabs(composed.views[eye].pose.position.x-expected.pose.position.x)<1e-6f&&
            std::fabs(composed.views[eye].pose.orientation.y-expected.pose.orientation.y)<1e-6f&&
            composed.views[eye].fov.angleLeft==expected.fov.angleLeft,
            "FG projection: UI and world share the phase's exact physical pose and FOV");
          const auto chain=composed.views[eye].subImage.swapchain;
          check(fgprojection_fixture::pixel(chain,0,0)==worldColor(phase,eye)&&
            fgprojection_fixture::pixel(chain,1,1)==hudColors[eye]&&
            fgprojection_fixture::pixel(chain,2-eye,2)==stereoHudColors[eye]&&
            fgprojection_fixture::pixel(chain,1+eye,2)==worldColor(phase,eye),
            "FG projection: already-composed HUD markers and stereo disparity survive exactly once without legacy-plane pixels");
        }
        fixture.fake.frameTime=now+phase;
        check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&composed,
          phase?NativePresentationKind::Generated:NativePresentationKind::Native)==XR_SUCCESS&&
          runtime.ends==endsBefore+1&&runtime.lastLayers==1&&runtime.layerTypes[0]==XR_TYPE_COMPOSITION_LAYER_PROJECTION,
          "FG projection: every native/generated phase submits one complete projection and no duplicated HUD");
      }
      retire();
    }
    check(provider.retired==3&&provider.discarded==0&&provider.released==3,
      "FG projection: each composed import retires exactly once after its queued reads");
    XrCompositionLayerProjection composed{};
    const bool retained=SUCCEEDED(h.fgFallback.initialize(device))&&storage.phases[0].exchangeBuffers(h.fgFallback);
    check(retained,"FG projection: complete native endpoint alone supplies the retained fallback");
    if(retained) {
      h.fgFallbackTime=storage.metadata.currentPoseDisplayTime;
      for(unsigned eye=0;eye<2;++eye)h.fgFallbackViews[eye]=fgschedule::view(storage.metadata.currentViews[eye],storage.metadata.currentViews[eye],1.f);
      check(h.fgRenderFallback(composed)==XR_SUCCESS&&
        fgprojection_fixture::pixel(composed.views[1].subImage.swapchain,1,1)==hudColors[1]&&
        composed.views[1].pose.position.x==h.fgFallbackViews[1].pose.position.x,
        "FG projection: repeated fallback retains the complete real native UI pixels and matching source pose");
      fixture.fake.frameTime+=10;
      check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&composed,NativePresentationKind::Repeated)==XR_SUCCESS&&runtime.lastLayers==1,
        "FG projection: retained repeats use the same single-projection topology");
      fixture.fake.shouldRender=false;fixture.fake.frameTime+=10;
      check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&composed,NativePresentationKind::Repeated)==XR_SUCCESS&&runtime.lastLayers==0,
        "FG projection: no-render still ends once with zero layers");
      fixture.fake.shouldRender=true;
      const bool features=h.features.acquire(GetModuleHandleW(nullptr),device,h.runtimeGeneration)==S_OK;
      check(features,"FG projection: existing provider admits the real comfort fade");
      if(features) {
        h.featureFrameKnown=true;h.featureFrame.fadeAlpha=.5f;
        check(h.fgRenderPrepared(1,composed)==XR_ERROR_VALIDATION_FAILURE&&h.fgRenderFallback(composed)==XR_SUCCESS,
          "FG projection: fading rejects generated presentation and draws the complete native fallback");
        fixture.fake.frameTime+=10;
        check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(&composed,NativePresentationKind::Repeated)==XR_SUCCESS&&runtime.lastLayers==1,
          "FG projection: one complete native projection carries the comfort fade");
        h.featureFrameKnown=false;h.features.close();retire();
      }
      // A timeout on the right eye retains the previous complete fallback and
      // its GPU ownership. A half-rendered stereo pair never reaches End.
      runtime.failWait=initialCreates+1;const auto ends=runtime.ends;
      const auto* retainedEye=h.fgFallback.texture(vr::Eye_Left);
      check(h.fgRenderFallback(composed)==XR_TIMEOUT_EXPIRED&&h.stereo.needsGpuDrain()&&
        h.fgFallback.texture(vr::Eye_Left)==retainedEye&&runtime.ends==ends,
        "FG projection: partial stereo failure retains source pixels and read ownership before any End");
      fixture.fake.frameTime+=10;
      check(h.boundary.waitAndBegin()==XR_SUCCESS&&h.fgEndPrepared(nullptr,NativePresentationKind::Empty)==XR_SUCCESS&&
        runtime.ends==ends+1&&runtime.lastLayers==0&&h.fgEndPrepared(nullptr,NativePresentationKind::Empty)==XR_ERROR_CALL_ORDER_INVALID&&runtime.ends==ends+1,
        "FG projection: render failure closes empty once without an End retry");
      runtime.failWait=UINT32_MAX;retire();
    }
    check(h.frameGeneration.close(2000)==S_OK,"FG projection: composed provider closes after read retirement");
    check(h.stereo.shutdown()==XR_SUCCESS&&runtime.destroys==runtime.creates,
      "FG projection: the sole drained stereo swapchain set releases exactly once");
    fgprojection_fixture::active=nullptr;provider={};
  }
}
}
