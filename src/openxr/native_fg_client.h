#pragma once
#include "../common/native_frame_generation.h"
#include "eye_capture.h"
#include "native_trace.h"
#include "native_fg_import_pins.h"
#include "native_fg_presentation.h"
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cmath>
#include <exception>
#include <optional>
#include <thread>
#include <openxr/openxr.h>

namespace edvr::openxr {
// Every method is serialized by the existing XR owner. Imported provider
// resources use a bounded allocation cache; independent import pins cover
// ALL queued reads into private images even after cache eviction.
class NativeFgClient final {
 public:
  struct Images {
    EyeCapture phases[EDVR_FG_MAX_PHASES];
    EyeCapture nativeUi;
    EyeCapture nativeWorld;
    EdvrFgBatch metadata{};
    unsigned next=0;
    bool ready=false;
  };
  struct PollCounts {
    uint64_t noExport=0,priorImportPending=0,futurePose=0,providerFencePending=0;
    uint64_t imported=0,behindBeforeCopy=0,textureOpens=0,eyeCopies=0,textureCacheHits=0;
  };
  const PollCounts& pollCounts() const {return counts_;}
  ~NativeFgClient() {
    close(0);
    // Like EyeCapture's owner contract: ModuleBackend retains a whole failed
    // Generation. Destruction without a proved close must not drop GPU pins.
    if(importPins_.pending())std::terminate();
  }
  HRESULT acquire(HMODULE provider,ID3D11Device* game,uint64_t generation,bool independentUi=false,bool transparentUi=false) {
    if(table_.context)return E_PENDING;
    if(!provider||!game||!generation||(transparentUi&&!independentUi))return E_INVALIDARG;
    auto entry=GetProcAddress(provider,"edvrAcquireNativeFrameGeneration");
    if(!owned(provider,entry))return E_NOINTERFACE;
    EdvrFgRequest request{sizeof(request),transparentUi?EDVR_NATIVE_FRAME_GENERATION_VERSION_3:
      independentUi?EDVR_NATIVE_FRAME_GENERATION_VERSION_2:EDVR_NATIVE_FRAME_GENERATION_VERSION_1,game,generation};
    EdvrFgTable candidate{sizeof(candidate),EDVR_NATIVE_FRAME_GENERATION_VERSION_1};
    const HRESULT hr=reinterpret_cast<EdvrAcquireNativeFrameGeneration>(entry)(&request,&candidate);
    if(hr!=S_OK)return FAILED(hr)?hr:E_NOINTERFACE;
    if(candidate.size!=sizeof(candidate)||candidate.version!=EDVR_NATIVE_FRAME_GENERATION_VERSION_1||!candidate.context||
       !owned(provider,candidate.getStatus)||!owned(provider,candidate.beginSource)||!owned(provider,candidate.poll)||
       !owned(provider,candidate.retain)||!owned(provider,candidate.release)||!owned(provider,candidate.retire)||
       !owned(provider,candidate.discard)||!owned(provider,candidate.invalidate)||!owned(provider,candidate.close))return E_NOINTERFACE;
    table_=candidate;independentUi_=independentUi;transparentUi_=transparentUi;owner_=std::this_thread::get_id();return S_OK;
  }
  bool acquired()const{return table_.context!=nullptr;}
  bool healthy()const{return !quarantined_;}
  bool independentUiProjection()const{return table_.context&&independentUi_;}
  bool transparentUiProjection()const{return table_.context&&transparentUi_;}
  // Acquisition itself runs through the trusted producer rendezvous. The
  // host transfers the otherwise-unused CPU table to its one XR owner once.
  void bindOwner(){if(!device_&&!pending_.token)owner_=std::this_thread::get_id();}
  HRESULT status(EdvrFgStatus& out) {
    out={sizeof(out),EDVR_NATIVE_FRAME_GENERATION_VERSION_1};
    if(!onOwner()||!table_.context)return S_FALSE;
    const HRESULT collected=collectImportPins();if(FAILED(collected))return collected;
    const HRESULT hr=table_.getStatus(table_.context,&out);
    if(hr==S_OK&&(out.size!=sizeof(out)||out.version!=EDVR_NATIVE_FRAME_GENERATION_VERSION_1||
       (out.requestedMultiplier!=0&&!nativeFgFixedMultiplier(out.requestedMultiplier))))return E_UNEXPECTED;
    return hr;
  }
  HRESULT begin(const EdvrFgSource& source) {return onOwner()&&table_.context?table_.beginSource(table_.context,&source):E_UNEXPECTED;}
  HRESULT initializeConsumer(ID3D11Device* device,ID3D11DeviceContext* context) {
    if(!onOwner()||!device||!context)return E_INVALIDARG;
    if(device_)return device_.Get()==device&&context_.Get()==context?S_OK:E_UNEXPECTED;
    Microsoft::WRL::ComPtr<ID3D11Device5> device5;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> context4;
    HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&device5));if(FAILED(hr))return hr;
    hr=context->QueryInterface(IID_PPV_ARGS(&context4));if(FAILED(hr))return hr;
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    hr=device->QueryInterface(IID_PPV_ARGS(&dxgi));if(FAILED(hr))return hr;
    hr=dxgi->GetAdapter(&adapter);if(FAILED(hr))return hr;
    DXGI_ADAPTER_DESC desc{};hr=adapter->GetDesc(&desc);if(FAILED(hr))return hr;
    Microsoft::WRL::ComPtr<ID3D11Fence> retired;
    hr=device5->CreateFence(0,D3D11_FENCE_FLAG_SHARED,IID_PPV_ARGS(&retired));if(FAILED(hr))return hr;
    HANDLE handle=nullptr;hr=retired->CreateSharedHandle(nullptr,GENERIC_ALL,nullptr,&handle);if(FAILED(hr))return hr;
    device_=device;context_=context;device5_=device5;context4_=context4;retired_=retired;retiredHandle_=handle;luid_=desc.AdapterLuid;
    // EyeCapture initialization stores the device/context only. Full-eye
    // textures are allocated lazily by capture for the advertised phases.
    for(auto& image:images_.phases) {hr=image.initialize(device);if(FAILED(hr))return hr;}
    hr=images_.nativeUi.initialize(device);if(FAILED(hr))return hr;
    hr=images_.nativeWorld.initialize(device);if(FAILED(hr))return hr;
    return S_OK;
  }
  // A pending, not-yet-signalled provider fence is held without a GPU wait.
  // S_OK publishes either private images or a handle-free behind receipt.
  // Only batches still eligible for display open textures and submit reads.
  HRESULT poll(uint64_t generation,uint64_t reference,uint64_t config,unsigned multiplier,
               uint32_t width,uint32_t height,XrTime now,uint64_t history,uint64_t displayed,
               std::optional<EdvrFgBatch>& behind) {
    behind.reset();
    if(quarantined_)return E_PENDING;
    if(!onOwner()||!table_.context||!device_)return S_FALSE;
    if(!nativeFgFixedMultiplier(multiplier))return E_INVALIDARG;
    const HRESULT collected=collectImportPins();
    if(collected==S_FALSE)++counts_.priorImportPending;
    if(collected!=S_OK)return collected;
    if(images_.ready)return S_FALSE;
    if(!pending_.token) {
      pending_={sizeof(pending_),EDVR_FG_BATCH_VERSION_5};
      const HRESULT hr=table_.poll(table_.context,&pending_);
      if(hr!=S_OK){if(hr==S_FALSE)++counts_.noExport;pending_={};return hr;}
    }
    const auto& b=pending_;
    if(!edvrFgBatchProtocol(b.size,b.version)||!b.token||
       !b.allocationId||
       b.generation!=generation||b.referenceGeneration!=reference||b.configGeneration!=config||!history||b.historyGeneration!=history||
       !b.currentSequence||(b.generatedCount&&b.currentSequence<=b.previousSequence)||b.multiplier!=multiplier||
       !edvrFgBatchPhases(b.multiplier,b.generatedCount,b.phaseMask)||
       b.width!=width||b.height!=height||!width||!height||b.format!=DXGI_FORMAT_R8G8B8A8_UNORM||
       b.adapterLuidLow!=luid_.LowPart||b.adapterLuidHigh!=luid_.HighPart||
       !b.readyFence||!b.readyValue||b.currentPoseDisplayTime<=0||
       now-b.currentPoseDisplayTime>500000000||b.currentPoseDisplayTime-now>500000000||
       (b.generatedCount&&(b.previousPoseDisplayTime<=0||b.previousPoseDisplayTime>=b.currentPoseDisplayTime))||
       !validViews(b.currentViews)|| (b.generatedCount&&!validViews(b.previousViews))||
       !fgpresentation::validUiFlags(b.uiFlags,independentUi_,b.generatedCount!=0,transparentUi_)||b.reserved||
       (b.uiFlags&&(!b.generatedCount||!b.uiTextures[0]||!b.uiTextures[1]))||
       (b.uiFlags&&(!b.nativeWorldTextures[0]||!b.nativeWorldTextures[1]))||
       (!b.uiFlags&&(b.uiTextures[0]||b.uiTextures[1]||b.nativeWorldTextures[0]||b.nativeWorldTextures[1])))return discardPending(E_INVALIDARG);
    if(!validTextureHandles(b))return discardPending(E_INVALIDARG);
    if(b.currentPoseDisplayTime>now){++counts_.futurePose;return S_FALSE;}
    if(retiredValue_>=UINT64_MAX-1)return discardPending(E_UNEXPECTED);
    Microsoft::WRL::ComPtr<ID3D11Fence> ready;
    HRESULT hr=device5_->OpenSharedFence(b.readyFence,IID_PPV_ARGS(&ready));if(FAILED(hr))return discardPending(hr);
    const uint64_t completed=ready->GetCompletedValue();
    if(completed==UINT64_MAX)return discardPending(DXGI_ERROR_DEVICE_REMOVED);
    if(completed<b.readyValue){++counts_.providerFencePending;return S_FALSE;}
    // This endpoint already reached XR. Its provider fence proves completion
    // of the advertised phases. Discard without opening or reading pixels;
    // only a successful no-read disposition can return bootstrap evidence.
    if(b.currentSequence<=displayed) {
      const auto metadata=metadataOnly(b);
      hr=discardPending(S_OK);
      if(hr==S_OK){behind=metadata;++counts_.behindBeforeCopy;}
      return hr;
    }
    if(!importPins_.begin(Microsoft::WRL::ComPtr<IUnknown>(ready.Get())))return E_PENDING;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> inputs[EDVR_FG_MAX_PHASES][2];
    Microsoft::WRL::ComPtr<ID3D11Texture2D> nativeUi[2];
    Microsoft::WRL::ComPtr<ID3D11Texture2D> nativeWorld[2];
    Microsoft::WRL::ComPtr<ID3D11Device1> device1;
    hr=device_.As(&device1);if(FAILED(hr))return discardPending(hr);
    for(unsigned phase=0;phase<=b.generatedCount;++phase)for(unsigned eye=0;eye<2;++eye) {
      hr=importTexture(device1.Get(),b,phase*2+eye,b.textures[phase][eye],inputs[phase][eye]);
      if(FAILED(hr))return discardPending(hr);
    }
    if(b.uiFlags)for(unsigned eye=0;eye<2;++eye) {
      hr=importTexture(device1.Get(),b,2*EDVR_FG_MAX_PHASES+eye,b.uiTextures[eye],nativeUi[eye]);
      if(FAILED(hr))return discardPending(hr);
      hr=importTexture(device1.Get(),b,2*EDVR_FG_MAX_PHASES+2+eye,b.nativeWorldTextures[eye],nativeWorld[eye]);
      if(FAILED(hr))return discardPending(hr);
    }
    hr=context4_->Wait(ready.Get(),b.readyValue);if(FAILED(hr))return discardPending(hr);
    importPins_.readsMayStart();
    bool good=true;
    for(unsigned phase=0;phase<=b.generatedCount&&good;++phase)for(unsigned eye=0;eye<2&&good;++eye) {
      // The publisher explicitly preserves encoded SDR in normalized RGBA8.
      // EyeCapture's Gamma interpretation creates an sRGB SRV; the XR draw
      // then performs exactly the normal encoded-eye decode/encode path.
      const vr::Texture_t texture{inputs[phase][eye].Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
      good=images_.phases[phase].capture(vr::EVREye(eye),&texture)==vr::VRCompositorError_None;
      if(good)++counts_.eyeCopies;
    }
    if(b.uiFlags)for(unsigned eye=0;eye<2&&good;++eye) {
      const vr::Texture_t texture{nativeUi[eye].Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
      good=images_.nativeUi.capture(vr::EVREye(eye),&texture)==vr::VRCompositorError_None;
      if(good)++counts_.eyeCopies;
      if(good){
        const vr::Texture_t worldTexture{nativeWorld[eye].Get(),vr::API_DirectX,vr::ColorSpace_Gamma};
        good=images_.nativeWorld.capture(vr::EVREye(eye),&worldTexture)==vr::VRCompositorError_None;
        if(good)++counts_.eyeCopies;
      }
    }
    // Even a partial copy owns provider GPU reads. Retire, never discard it.
    const uint64_t value=++retiredValue_;
    hr=context4_->Signal(retired_.Get(),value);context_->Flush();
    if(FAILED(hr)) {importPins_.quarantine();quarantined_=true;return hr;}
    if(!importPins_.signal(value)){quarantined_=true;return E_UNEXPECTED;}
    const HRESULT retirement=table_.retire(b.token,retiredHandle_,value);
    if(FAILED(retirement)){importPins_.quarantine();quarantined_=true;return retirement;}
    images_.metadata=metadataOnly(b);
    table_.release(b.token);pending_={};
    if(!good)return E_FAIL;
    if(!notedBatch_||(images_.metadata.generatedCount&&!notedGenerated_)) {
      const auto& batch=images_.metadata;
      nativeTracePrintf("native_fg_import,first=%u,first_generated=%u,sequence=%llu,previous_sequence=%llu,multiplier=%u,generated_count=%u,phase_mask=0x%X,kind=%s,output=%ux%u,format=%u,history=%llu,consumer_retire_value=%llu\n",
        unsigned(!notedBatch_),unsigned(batch.generatedCount&&!notedGenerated_),
        (unsigned long long)batch.currentSequence,(unsigned long long)batch.previousSequence,batch.multiplier,
        batch.generatedCount,batch.phaseMask,batch.generatedCount?"generated_ready":"native_only",batch.width,batch.height,batch.format,
        (unsigned long long)batch.historyGeneration,(unsigned long long)value);
      notedBatch_=true;if(batch.generatedCount)notedGenerated_=true;
    }
    images_.next=images_.metadata.generatedCount?1u:0u;images_.ready=true;++counts_.imported;return S_OK;
  }
  Images& images(){return images_;}
  // Nonblocking owner-side collection, including status calls while FG is Off.
  HRESULT collectImportPins() {
    if(!onOwner())return E_UNEXPECTED;
    if(quarantined_)return E_PENDING;
    if(!importPins_.pending())return S_OK;
    if(!retired_){importPins_.quarantine();quarantined_=true;return E_PENDING;}
    const auto done=retired_->GetCompletedValue();
    if(importPins_.collect(done))return S_OK;
    if(importPins_.quarantined()){quarantined_=true;return DXGI_ERROR_DEVICE_REMOVED;}
    return S_FALSE;
  }
  HRESULT invalidate(uint32_t reason) {
    if(!onOwner())return E_UNEXPECTED;
    importPins_.invalidate();
    importCache_.clear(); // Existing fence pins, never this cache, own queued GPU reads.
    images_.ready=false;
    if(pending_.token&&!quarantined_)discardPending(S_FALSE);
    return table_.context?table_.invalidate(table_.context,reason):S_FALSE;
  }
  // Manual Off can release local full-eye copies without closing the
  // provider. Keep every source and destination alive through import retirement.
  HRESULT releaseInactiveImages() {
    if(!onOwner())return E_ACCESSDENIED;
    if(pending_.token)return S_FALSE;
    const auto collected=collectImportPins();
    if(collected!=S_OK)return collected;
    importCache_.clear();
    for(auto& image:images_.phases)image.reset();
    images_.nativeUi.reset();images_.nativeWorld.reset();
    images_.ready=false;images_.next=0;images_.metadata={};
    return S_OK;
  }
  // The XR owner stops once. Give already-submitted import fences and the
  // provider's worker one shared deadline to finish, keeping both pinned until
  // the provider confirms closure. A failure leaves the owner intact.
  HRESULT close(DWORD timeoutMs) {
    if(!table_.context)return S_FALSE;
    if(!onOwner())return E_ACCESSDENIED;
    if(timeoutMs==INFINITE)return E_INVALIDARG;
    const auto began=GetTickCount64();
    for(;;) {
      if(quarantined_)return E_PENDING;
      const HRESULT collected=collectImportPins();
      if(FAILED(collected))return collected;
      if(collected==S_OK) {
        if(!closing_) {
          const HRESULT invalidated=invalidate(1);
          if(FAILED(invalidated))return invalidated;
          closing_=true;
        }
        const HRESULT result=table_.close(table_.context);
        if(result==S_OK)break;
        if(result!=E_PENDING&&result!=S_FALSE)return FAILED(result)?result:E_UNEXPECTED;
      }
      if(GetTickCount64()-began>=timeoutMs)return E_PENDING;
      Sleep(1);
    }
    closing_=false;
    for(auto& image:images_.phases)image.shutdown();
    images_.nativeUi.shutdown();
    images_.nativeWorld.shutdown();
    importCache_.clear();
    table_={};independentUi_=false;transparentUi_=false;device5_.Reset();context4_.Reset();retired_.Reset();context_.Reset();device_.Reset();
    if(retiredHandle_){CloseHandle(retiredHandle_);retiredHandle_=nullptr;}return S_OK;
  }
 private:
  using ImportedTexture=Microsoft::WRL::ComPtr<ID3D11Texture2D>;
  using TextureDescription=std::array<uint32_t,11>;
  using ImportCache=NativeFgImportCache<ImportedTexture,TextureDescription>;
  // All callers already validated epochs, the advertised descriptor and the
  // provider fence. Revalidate actual descriptors on both hits and misses;
  // every selected resource then gets its own consumer-fence lifetime pin.
  HRESULT importTexture(ID3D11Device1* device,const EdvrFgBatch& batch,unsigned role,
                        HANDLE handle,ImportedTexture& output) {
    HRESULT opened=S_OK;
    const auto open=[&] {
      ImportedTexture texture;++counts_.textureOpens;
      opened=device->OpenSharedResource1(handle,IID_PPV_ARGS(&texture));
      if(FAILED(opened))texture.Reset();
      return texture;
    };
    const auto describe=[&](const ImportedTexture& texture,TextureDescription& fingerprint) {
      D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
      if(desc.Width!=batch.width||desc.Height!=batch.height||uint32_t(desc.Format)!=batch.format||
         desc.MipLevels!=1||desc.ArraySize!=1||desc.SampleDesc.Count!=1||desc.SampleDesc.Quality||
         desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)return false;
      fingerprint={desc.Width,desc.Height,desc.MipLevels,desc.ArraySize,uint32_t(desc.Format),
        desc.SampleDesc.Count,desc.SampleDesc.Quality,uint32_t(desc.Usage),desc.BindFlags,desc.CPUAccessFlags,desc.MiscFlags};
      return true;
    };
    const ImportCache::Signature signature{batch.width,batch.height,batch.format,
      batch.adapterLuidLow,uint32_t(batch.adapterLuidHigh)};
    const auto result=importCache_.resolve(batch.allocationId,signature,role,reinterpret_cast<uintptr_t>(handle),
      open,describe,output);
    if(result==ImportCache::Result::OpenFailed)return FAILED(opened)?opened:E_FAIL;
    if(result==ImportCache::Result::Invalid)return E_INVALIDARG;
    if(result==ImportCache::Result::Reused)++counts_.textureCacheHits;
    return importPins_.add(Microsoft::WRL::ComPtr<IUnknown>(output.Get()))?S_OK:E_OUTOFMEMORY;
  }
  static bool validTextureHandles(const EdvrFgBatch& batch) {
    HANDLE seen[2*EDVR_FG_MAX_PHASES+4]{};unsigned count=0;
    const auto distinct=[&](HANDLE handle) {
      if(!handle)return false;
      for(unsigned i=0;i<count;++i)if(seen[i]==handle)return false;
      seen[count++]=handle;return true;
    };
    for(unsigned phase=0;phase<=batch.generatedCount;++phase)
      for(auto handle:batch.textures[phase])if(!distinct(handle))return false;
    if(batch.uiFlags) {
      for(auto handle:batch.uiTextures)if(!distinct(handle))return false;
      for(auto handle:batch.nativeWorldTextures)if(!distinct(handle))return false;
    }
    return true;
  }
  static EdvrFgBatch metadataOnly(EdvrFgBatch batch) {
    batch.token=nullptr;batch.readyFence=nullptr;
    for(auto& pair:batch.textures)for(auto& handle:pair)handle=nullptr;
    for(auto& handle:batch.uiTextures)handle=nullptr;
    for(auto& handle:batch.nativeWorldTextures)handle=nullptr;
    return batch;
  }
  PollCounts counts_{};
  bool onOwner()const{return owner_==std::this_thread::get_id();}
  template<class T>static bool owned(HMODULE provider,T address) {
    if(!address)return false;HMODULE actual=nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
      reinterpret_cast<LPCWSTR>(address),&actual)&&actual==provider;
  }
  static bool validViews(const EdvrFgView(&views)[2]) {
    for(const auto& view:views) {
      double q=0;for(float v:view.orientation){if(!std::isfinite(v))return false;q+=double(v)*v;}
      if(q<.9||q>1.1)return false;
      for(float v:view.position)if(!std::isfinite(v))return false;
      for(float v:view.fov)if(!std::isfinite(v)||std::fabs(v)>=1.57f)return false;
      if(view.fov[0]>=view.fov[1]||view.fov[3]>=view.fov[2])return false;
    }return true;
  }
  HRESULT discardPending(HRESULT result) {
    if(!importPins_.cancelBeforeReads()){importPins_.quarantine();quarantined_=true;return E_PENDING;}
    if(pending_.token) {
      const HRESULT hr=table_.discard(pending_.token);
      if(hr!=S_OK){quarantined_=true;return FAILED(hr)?hr:E_UNEXPECTED;}
      table_.release(pending_.token);
    }
    pending_={};return result;
  }
  EdvrFgTable table_{};EdvrFgBatch pending_{};Images images_;
  std::thread::id owner_{};LUID luid_{};
  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
  Microsoft::WRL::ComPtr<ID3D11Device5> device5_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext4> context4_;
  Microsoft::WRL::ComPtr<ID3D11Fence> retired_;
  HANDLE retiredHandle_=nullptr;uint64_t retiredValue_=0;bool quarantined_=false,closing_=false;
  bool notedBatch_=false,notedGenerated_=false,independentUi_=false,transparentUi_=false;
  NativeFgImportPins<Microsoft::WRL::ComPtr<IUnknown>> importPins_;
  ImportCache importCache_;
};
} // namespace edvr::openxr
