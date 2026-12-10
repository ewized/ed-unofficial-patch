#pragma once
#include "../../src/d3d11/native_hud_constants.h"
#include "../../src/d3d11/native_hud_projection_gpu.h"
#include "../../src/d3d11/flat_shader_capture.h"
#include <cstdio>
#include <thread>
#include <vector>

// Actual WARP buffers and Map/Unmap/Update/copy/command-list operations with
// their production observer calls. This tests the mirror, not provider wiring.
template<class Check>
void nativeHudConstantCases(ID3D11Device* device,ID3D11DeviceContext* context,Check check) {
    namespace cb=edvr::native_hud_constants;
    using Microsoft::WRL::ComPtr;
    struct Restore {
        bool enabled=edvr::native_hud_phase::enabled.load();
        ~Restore(){cb::reset();edvr::native_hud_phase::enabled.store(enabled);}
    } restore;
    for(bool fg:{false,true}) {
        edvr::native_hud_phase::enabled.store(fg);
        check(edvr::flatProbeShaderRetain(false,true,'v') && edvr::flatProbeShaderRetain(false,true,'p'),
              "VR-only retains original VS/PS with FG initially off or on");
        for(char stage:{'h','d','g','c'})
            check(!edvr::flatProbeShaderRetain(false,true,stage),"VR-only does not retain extra shader stages");
        for(char stage:{'v','p','h','d','g','c'})
            check(edvr::flatProbeShaderRetain(true,false,stage) && !edvr::flatProbeShaderRetain(false,false,stage),
                  "flat scope retains existing stages; absent scope retains none");
    }
    check(edvr::flatProbeShaderFits(2047,15u*1024u*1024u,1024u*1024u) &&
          !edvr::flatProbeShaderFits(2048,0,1) && !edvr::flatProbeShaderFits(0,16u*1024u*1024u,1),
          "shared original-bytecode retention keeps existing 2048-blob and 16 MiB budgets");
    cb::reset();edvr::native_hud_phase::enabled.store(true);
    auto hr=[&](HRESULT value,const char* what){check(SUCCEEDED(value),what);return SUCCEEDED(value);};
    std::array<uint32_t,64> data{};for(unsigned i=0;i<data.size();++i)data[i]=1000+i;
    auto create=[&](D3D11_USAGE usage,const void* initial,bool observe=true,UINT width=64*sizeof(uint32_t)) {
        D3D11_BUFFER_DESC d{};d.ByteWidth=width;d.Usage=usage;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(usage==D3D11_USAGE_DYNAMIC)d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        D3D11_SUBRESOURCE_DATA init{initial,0,0};ComPtr<ID3D11Buffer> b;
        if(hr(device->CreateBuffer(&d,initial?&init:nullptr,&b),"constant buffer CreateBuffer") && observe)
            cb::observeCreateBuffer(b.Get(),&d,initial);
        return b;
    };
    auto dynamic=create(D3D11_USAGE_DYNAMIC,data.data());
    uint32_t value=0;
    check(cb::copy(context,dynamic.Get(),12,4,&value) && value==1003,"initial data immediately supplies exact original bytes");
    std::array<uint32_t,4> range{};
    check(cb::copy(context,dynamic.Get(),16,sizeof(range),range.data()) && range[0]==1004 && range[3]==1007,"copy preserves exact byte range");
    value=0xcccccccc;
    check(!cb::copy(context,dynamic.Get(),sizeof(data)-2,4,&value) && value==0xcccccccc,"out-of-bounds request preserves output");
    check(!cb::copy(context,dynamic.Get(),UINT32_MAX,4,&value) && !cb::copy(context,dynamic.Get(),0,0,&value),"overflow and empty range refuse");
    std::vector<uint32_t> maximum(cb::kMaxBytes/4,17);
    auto maximumBuffer=create(D3D11_USAGE_DEFAULT,maximum.data(),true,cb::kMaxBytes);
    check(cb::copy(context,maximumBuffer.Get(),cb::kMaxBytes-4,4,&value) && value==17,
          "64 KiB buffer bound includes its final complete word");
    check(!cb::copy(context,maximumBuffer.Get(),cb::kMaxBytes,4,&value),"64 KiB buffer has no readable byte past its end");

    auto write=[&](ID3D11Buffer* b,D3D11_MAP type,const std::array<uint32_t,64>& bytes,bool partial=false) {
        D3D11_MAPPED_SUBRESOURCE m{};const HRESULT result=context->Map(b,0,type,0,&m);
        cb::observeMap(context,b,0,type,result,&m);
        if(!hr(result,"real constant buffer Map"))return false;
        value=0xcccccccc;
        check(!cb::copy(context,b,0,4,&value) && value==0xcccccccc,"mapped buffer is unavailable before publication");
        if(partial)std::memcpy(static_cast<uint8_t*>(m.pData)+40,bytes.data()+10,4);
        else std::memcpy(m.pData,bytes.data(),sizeof(bytes));
        cb::observeUnmap(context,b,0);context->Unmap(b,0);return true;
    };
    data[0]=2000;data[10]=2010;
    write(dynamic.Get(),D3D11_MAP_WRITE_DISCARD,data);
    check(cb::copy(context,dynamic.Get(),0,4,&value) && value==2000,"WRITE_DISCARD publishes before real Unmap");
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    const bool noOverwrite=SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options))) &&
        options.MapNoOverwriteOnDynamicConstantBuffer;
    if(noOverwrite) {
        data[10]=3010;write(dynamic.Get(),D3D11_MAP_WRITE_NO_OVERWRITE,data,true);
        std::array<uint32_t,64> read{};
        check(cb::copy(context,dynamic.Get(),0,sizeof(read),read.data()) && read==data,
              "NO_OVERWRITE preserves unchanged mapped bytes and publishes changed range");
    } else std::puts("native HUD constants: SKIP real CB NO_OVERWRITE (device capability unavailable)");

    auto plain=create(D3D11_USAGE_DEFAULT,data.data());
    auto update=[&](ID3D11Buffer* b,const std::array<uint32_t,64>& bytes) {
        cb::observeUpdate(context,b,0,nullptr,bytes.data());context->UpdateSubresource(b,0,nullptr,bytes.data(),0,0);
    };
    data[0]=4000;update(plain.Get(),data);
    check(cb::copy(context,plain.Get(),0,4,&value) && value==4000,"full UpdateSubresource publishes current CPU data");
    D3D11_MAPPED_SUBRESOURCE failedMap{};
    const HRESULT failed=context->Map(plain.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&failedMap);
    cb::observeMap(context,plain.Get(),0,D3D11_MAP_WRITE_DISCARD,failed,&failedMap);
    check(FAILED(failed) && cb::copy(context,plain.Get(),0,4,&value) && value==4000,"failed Map preserves previous valid publication");
    if(SUCCEEDED(failed)){cb::observeUnmap(context,plain.Get(),0);context->Unmap(plain.Get(),0);}

    auto unknown=create(D3D11_USAGE_DEFAULT,data.data(),false);
    uint32_t first=0x11111111,second=0x22222222,third=0x33333333;
    cb::Range ranges[]={{plain.Get(),0,4,&first},{plain.Get(),40,4,&second},{unknown.Get(),0,4,&third}};
    check(!cb::copyRanges(context,ranges,3) && first==0x11111111 && second==0x22222222 && third==0x33333333,
          "one unknown range leaves every output untouched");
    update(unknown.Get(),data);
    check(cb::copyRanges(context,ranges,3) && first==data[0] && second==data[10] && third==data[0],
          "multiple ranges and repeated same-CB ranges share one coherent snapshot");
    std::thread rangeInvalidation([&]{cb::invalidate(unknown.Get());});rangeInvalidation.join();
    first=11;second=22;third=33;
    check(!cb::copyRanges(context,ranges,3) && first==11 && second==22 && third==33,
          "foreign-thread invalidation of one range prevents every output publication");update(unknown.Get(),data);
    ranges[2].offset=UINT32_MAX;first=11;second=22;third=33;
    check(!cb::copyRanges(context,ranges,3) && first==11 && second==22 && third==33,
          "late invalid range cannot partially replace earlier outputs");ranges[2].offset=0;
    check(!cb::copyRanges(context,nullptr,1) && !cb::copyRanges(context,ranges,0) &&
          !cb::copyRanges(context,ranges,cb::kMaxRanges+1),"range-list shape is bounded");

    cb::invalidate(plain.Get());context->CopyResource(plain.Get(),unknown.Get());
    check(!cb::copy(context,plain.Get(),0,4,&value),"CopyResource invalidates rather than guessing GPU bytes");update(plain.Get(),data);
    cb::invalidate(plain.Get());context->CopySubresourceRegion(plain.Get(),0,0,0,0,unknown.Get(),0,nullptr);
    check(!cb::copy(context,plain.Get(),0,4,&value),"CopySubresourceRegion invalidates original bytes");update(plain.Get(),data);
    ComPtr<ID3D11DeviceContext1> context1;context->QueryInterface(IID_PPV_ARGS(&context1));
    if(context1) {
        cb::invalidate(plain.Get());context1->CopySubresourceRegion1(plain.Get(),0,0,0,0,unknown.Get(),0,nullptr,0);
        check(!cb::copy(context,plain.Get(),0,4,&value),"CopySubresourceRegion1 invalidates original bytes");
        data[0]=5000;cb::observeUpdate(context,plain.Get(),0,nullptr,data.data(),0);
        context1->UpdateSubresource1(plain.Get(),0,nullptr,data.data(),0,0,0);
        check(cb::copy(context,plain.Get(),0,4,&value) && value==5000,"full UpdateSubresource1 publishes known bytes");
    } else std::puts("native HUD constants: SKIP context1 operations (interface unavailable)");
    D3D11_BOX partial{0,0,0,16,1,1};
    cb::observeUpdate(context,plain.Get(),0,&partial,data.data());
    check(!cb::copy(context,plain.Get(),0,4,&value),"partial CPU update invalidates untouched-byte uncertainty");update(plain.Get(),data);
    cb::observeUpdate(context,plain.Get(),0,nullptr,data.data(),0,false);
    check(!cb::copy(context,plain.Get(),0,4,&value),"internal update does not certify private bytes as original");update(plain.Get(),data);

    bool foreignRead=false;
    std::thread foreign([&] {
        uint32_t other=0;foreignRead=cb::copy(context,plain.Get(),0,4,&other);
        cb::invalidate(plain.Get());
    });foreign.join();
    check(!foreignRead && !cb::copy(context,plain.Get(),0,4,&value),"foreign-thread reads refuse and invalidation reaches the owner");update(plain.Get(),data);
    std::thread foreignUpdate([&]{cb::observeUpdate(context,plain.Get(),0,nullptr,data.data());});foreignUpdate.join();
    check(!cb::copy(context,plain.Get(),0,4,&value),"foreign-thread publication invalidates instead of warming cache");update(plain.Get(),data);

    ComPtr<ID3D11DeviceContext> deferred;hr(device->CreateDeferredContext(0,&deferred),"real deferred context");
    cb::observeUpdate(deferred.Get(),plain.Get(),0,nullptr,data.data());
    deferred->UpdateSubresource(plain.Get(),0,nullptr,data.data(),0,0);
    check(!cb::copy(context,plain.Get(),0,4,&value),"recorded deferred update never becomes immediate evidence");
    ComPtr<ID3D11CommandList> commands;hr(deferred->FinishCommandList(FALSE,&commands),"real command list");
    update(plain.Get(),data);cb::invalidate();context->ExecuteCommandList(commands.Get(),TRUE);
    check(!cb::copy(context,plain.Get(),0,4,&value) && !cb::copy(context,dynamic.Get(),0,4,&value),
          "ExecuteCommandList invalidates all retained originals");

    update(plain.Get(),data);D3D11_MAPPED_SUBRESOURCE open{};
    const HRESULT opened=context->Map(dynamic.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&open);
    cb::observeMap(context,dynamic.Get(),0,D3D11_MAP_WRITE_DISCARD,opened,&open);
    if(hr(opened,"open mapping invalidated by unknown work")) {
        std::memcpy(open.pData,data.data(),sizeof(data));cb::invalidate();
        cb::observeUnmap(context,dynamic.Get(),0);context->Unmap(dynamic.Get(),0);
        check(!cb::copy(context,dynamic.Get(),0,4,&value),"unknown mutation cancels open publication ticket");
    }

    // A caller-created buffer while disabled becomes available only after a
    // new witnessed full write. No existing shader binding implies its bytes.
    edvr::native_hud_phase::enabled.store(false);
    auto cold=create(D3D11_USAGE_DYNAMIC,data.data());
    edvr::native_hud_phase::enabled.store(true);
    check(!cb::copy(context,cold.Get(),0,4,&value),"off-to-on creation miss requests GPU fallback");
    write(cold.Get(),D3D11_MAP_WRITE_DISCARD,data);
    check(cb::copy(context,cold.Get(),0,4,&value) && value==data[0],"next full mapped write warms preexisting buffer");

    cb::reset();std::vector<ComPtr<ID3D11Buffer>> many;
    for(unsigned i=0;i<cb::kBuffers+1;++i)many.push_back(create(D3D11_USAGE_DEFAULT,data.data()));
    check(cb::copy(context,many.back().Get(),0,4,&value),"bounded cache admits recent buffer");
    check(!cb::copy(context,many.front().Get(),0,4,&value),"65th buffer evicts old evidence without retaining unbounded history");
    auto* retained=many.back().Get();many.back().Reset();
    check(cb::copy(context,retained,0,4,&value),"mirror retains COM identity after external reference release");
    ComPtr<ID3D11Buffer> stillAlive=retained;
    cb::reset();
    check(!cb::copy(context,stillAlive.Get(),0,4,&value),"reset removes evidence despite another live external owner");

    ComPtr<ID3D11Device> otherDevice;ComPtr<ID3D11DeviceContext> otherContext;
    if(hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&otherDevice,nullptr,&otherContext),
          "second native constant device")) {
        check(!cb::copy(otherContext.Get(),many[1].Get(),0,4,&value),"foreign device context cannot read retained source");
    }

    // The actual projection reader must avoid all GPU copies/Map on a warm
    // coherent three-range hit, then use fresh GPU bytes after invalidation.
    cb::reset();
    std::array<float,2048> sceneData{};std::array<float,256> drawData{};
    for(unsigned i=0;i<12;++i)sceneData[232*4+i]=float(i+1);
    for(unsigned i=0;i<16;++i){sceneData[269*4+i]=float(100+i);drawData[4*4+i]=float(200+i);}
    auto sceneBuffer=create(D3D11_USAGE_DEFAULT,sceneData.data(),true,sizeof(sceneData));
    auto drawBuffer=create(D3D11_USAGE_DEFAULT,drawData.data(),true,sizeof(drawData));
    ID3D11Buffer* bindings[]={drawBuffer.Get(),sceneBuffer.Get()};context->VSSetConstantBuffers(0,2,bindings);
    edvr::native_hud_projection::Reader reader;edvr::native_hud_projection::Reader::Snapshot snapshot;
    const auto initialReads=reader.gpuReads();
    check(reader.read(context,0,4,snapshot) && snapshot.cpuMirror && reader.gpuReads()==initialReads &&
          std::memcmp(snapshot.scene.view,sceneData.data()+232*4,48)==0 &&
          std::memcmp(snapshot.scene.clip,sceneData.data()+269*4,64)==0 &&
          std::memcmp(snapshot.draw,drawData.data()+4*4,64)==0,
          "projection reader takes coherent original CB0/CB1 mirror with zero GPU reads");
    sceneData[232*4]=501;sceneData[269*4]=502;drawData[4*4]=503;
    cb::invalidate(sceneBuffer.Get());cb::invalidate(drawBuffer.Get());
    context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,sceneData.data(),0,0);
    context->UpdateSubresource(drawBuffer.Get(),0,nullptr,drawData.data(),0,0);
    check(reader.read(context,0,4,snapshot) && !snapshot.cpuMirror && reader.gpuReads()==initialReads+1 &&
          std::memcmp(snapshot.scene.view,sceneData.data()+232*4,48)==0 &&
          std::memcmp(snapshot.scene.clip,sceneData.data()+269*4,64)==0 &&
          std::memcmp(snapshot.draw,drawData.data()+4*4,64)==0,
          "invalidated projection mirror falls back to fresh ordered GPU capture");
    cb::observeUpdate(context,sceneBuffer.Get(),0,nullptr,sceneData.data());
    cb::observeUpdate(context,drawBuffer.Get(),0,nullptr,drawData.data());
    check(reader.read(context,0,4,snapshot) && snapshot.cpuMirror && reader.gpuReads()==initialReads+1,
          "next witnessed full writes restore zero-GPU projection reads");
    // Revisions describe observed mutations even when no CPU bytes can be
    // published. They must not acquire the validity semantics of lookup().
    auto sameRevision=[](const cb::Revision& a,const cb::Revision& b) {
        return a.identityGeneration==b.identityGeneration && a.writeGeneration==b.writeGeneration &&
            a.bankEpoch==b.bankEpoch;
    };
    {
        edvr::FlatProjectionShadowBank<2,256> bank;
        int identity=0;cb::Revision before{},after{},sentinel{91,92,93};
        check(bank.registerBuffer(&identity,1,256) && bank.revision(&identity,1,before),
              "bank revision exists before any valid byte publication");
        edvr::FlatProjectionShadowView view{};
        check(!bank.lookup(&identity,1,view),"invalid bank revision does not publish bytes");
        check(bank.invalidate(&identity,1) && bank.revision(&identity,1,after) &&
              after.writeGeneration>before.writeGeneration,"invalid-to-invalid mutation advances bank revision");
        before=after;
        check(bank.beginMap(&identity,1) && bank.revision(&identity,1,after) &&
              after.writeGeneration>before.writeGeneration && !bank.lookup(&identity,1,view),
              "bank revision remains available while mapping without exposing bytes");
        before=after;
        check(!bank.finishMapFull(&identity,1,nullptr,256) && bank.revision(&identity,1,after) &&
              after.writeGeneration>before.writeGeneration && !bank.lookup(&identity,1,view),
              "failed map completion advances revision and keeps bytes invalid");
        check(!bank.revision(&identity,2,sentinel) && sameRevision(sentinel,{91,92,93}),
              "wrong lifetime refuses bank revision and preserves output");
        before=after;
        check(bank.releaseBuffer(&identity,1) && !bank.revision(&identity,1,sentinel) &&
              bank.registerBuffer(&identity,2,256) && bank.revision(&identity,2,after) &&
              after.identityGeneration!=before.identityGeneration,"recycled identity has a distinct lifetime revision");
        before=after;bank.reset();
        check(bank.registerBuffer(&identity,2,256) && bank.revision(&identity,2,after) &&
              after.bankEpoch!=before.bankEpoch,"bank reset distinguishes otherwise identical revisions");
    }
    {
        auto revisionBuffer=create(D3D11_USAGE_DYNAMIC,data.data());
        cb::Revision before{},after{},sentinel{91,92,93};
        check(cb::revision(context,revisionBuffer.Get(),before),"native revision reads registered initial data");
        const auto readsBeforeRevision=reader.gpuReads();
        bool stable=true;
        for(unsigned i=0;i<4096;++i)
            stable=cb::revision(context,revisionBuffer.Get(),after) && sameRevision(before,after) && stable;
        check(stable && reader.gpuReads()==readsBeforeRevision,"4096 revision-only reads stay stable without GPU reads");
        cb::invalidate(revisionBuffer.Get());
        check(cb::revision(context,revisionBuffer.Get(),after) && after.identityGeneration==before.identityGeneration &&
              after.writeGeneration>before.writeGeneration,"same-buffer invalidation advances available native revision");
        value=0xcccccccc;
        check(!cb::copy(context,revisionBuffer.Get(),0,4,&value) && value==0xcccccccc,
              "available invalid revision never certifies bytes");
        before=after;cb::invalidate(revisionBuffer.Get());
        check(cb::revision(context,revisionBuffer.Get(),after) && after.writeGeneration>before.writeGeneration,
              "repeated unknown writes advance revision while already invalid");
        before=after;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT mappedResult=context->Map(revisionBuffer.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
        cb::observeMap(context,revisionBuffer.Get(),0,D3D11_MAP_WRITE_DISCARD,mappedResult,&mapped);
        if(hr(mappedResult,"real Map for revision transitions")) {
            check(cb::revision(context,revisionBuffer.Get(),after) && after.writeGeneration>before.writeGeneration &&
                  !cb::copy(context,revisionBuffer.Get(),0,4,&value),"mapped native revision advances without publishing bytes");
            before=after;std::memcpy(mapped.pData,data.data(),sizeof(data));
            cb::observeUnmap(context,revisionBuffer.Get(),0);context->Unmap(revisionBuffer.Get(),0);
            check(cb::revision(context,revisionBuffer.Get(),after) && after.writeGeneration>before.writeGeneration &&
                  cb::copy(context,revisionBuffer.Get(),0,4,&value) && value==data[0],
                  "Unmap advances native revision and publishes exact completed bytes");
        }
        before=after;
        cb::observeMap(context,revisionBuffer.Get(),0,D3D11_MAP_WRITE_DISCARD,E_FAIL,nullptr);
        check(cb::revision(context,revisionBuffer.Get(),after) && sameRevision(before,after),
              "failed Map is not a mutation and keeps revision stable");
        before=after;
        cb::observeUpdate(context,revisionBuffer.Get(),0,&partial,data.data());
        check(cb::revision(context,revisionBuffer.Get(),after) && after.writeGeneration>before.writeGeneration,
              "unknown partial update advances revision without publishing bytes");
        before=after;bool foreignRevision=true;
        std::thread revisionThread([&] {
            foreignRevision=cb::revision(context,revisionBuffer.Get(),sentinel);
            cb::invalidate(revisionBuffer.Get());
        });revisionThread.join();
        check(!foreignRevision && sameRevision(sentinel,{91,92,93}) &&
              cb::revision(context,revisionBuffer.Get(),after) && after.writeGeneration>before.writeGeneration,
              "foreign revision refuses unchanged output while foreign invalidation advances owner revision");
        check(!cb::revision(deferred.Get(),revisionBuffer.Get(),sentinel) && sameRevision(sentinel,{91,92,93}),
              "deferred context cannot query immediate revision");
        if(otherContext)check(!cb::revision(otherContext.Get(),revisionBuffer.Get(),sentinel) &&
              sameRevision(sentinel,{91,92,93}),"foreign device cannot query immediate revision");
        auto demanded=create(D3D11_USAGE_DEFAULT,data.data(),false);
        check(cb::revision(context,demanded.Get(),before) && !cb::copy(context,demanded.Get(),0,4,&value),
              "revision demands unknown scene CB registration without inventing bytes");
        cb::observeUpdate(context,demanded.Get(),0,nullptr,data.data());
        check(cb::revision(context,demanded.Get(),after) && after.writeGeneration>before.writeGeneration &&
              cb::copy(context,demanded.Get(),0,4,&value),"demanded scene CB observes subsequent full write");
        before=after;cb::invalidate();
        check(cb::revision(context,demanded.Get(),after) && after.writeGeneration>before.writeGeneration,
              "all-buffer invalidation advances registered scene revision");
        before=after;cb::reset();
        check(cb::revision(context,demanded.Get(),after) && after.identityGeneration!=before.identityGeneration &&
              !cb::copy(context,demanded.Get(),0,4,&value),"store reset cannot recycle lifetime revision or valid bytes");
        check(!cb::revision(context,nullptr,sentinel) && !cb::revision(nullptr,demanded.Get(),sentinel) &&
              sameRevision(sentinel,{91,92,93}),"null revision arguments preserve output");
        edvr::native_hud_phase::enabled.store(false);
        check(!cb::revision(context,demanded.Get(),sentinel) && sameRevision(sentinel,{91,92,93}),
              "disabled native phase refuses revision and clears retained state");
        edvr::native_hud_phase::enabled.store(true);
    }
    cb::reset();context->ClearState();
}
