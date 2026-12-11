#pragma once
#include "../../src/d3d11/native_hud_projection_gpu.h"

#ifdef EDVR_NATIVE_HUD_PHASE_TEST
namespace native_hud_projection_test {
constexpr DWORD kAfterMapFault=0xe0421526;
struct MapProbe {
    Microsoft::WRL::ComPtr<ID3D11Buffer> first,last;
    unsigned calls=0,unmaps=0;
    bool fault=true,privateScope=true;
};
inline MapProbe* mapProbe=nullptr;
inline void afterMap(ID3D11DeviceContext*,ID3D11Buffer* buffer) {
    auto& probe=*mapProbe;
    if(!probe.first)probe.first=buffer;
    probe.last=buffer;++probe.calls;
    probe.privateScope=probe.privateScope && edvr::g_flatComputeInternal;
    if(probe.fault){probe.fault=false;RaiseException(kAfterMapFault,0,0,nullptr);}
}
inline void afterUnmap(ID3D11DeviceContext*,ID3D11Buffer*) {++mapProbe->unmaps;}
// POD-only outer catcher: the Reader must clean its mapping before this runs.
inline bool faultingRead(edvr::native_hud_projection::Reader* reader,ID3D11DeviceContext* context,
                         edvr::native_hud_projection::Reader::Snapshot* out) {
    __try {return reader->read(context,0,4,*out,true);}
    __except(GetExceptionCode()==kAfterMapFault?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH) {return false;}
}
} // namespace native_hud_projection_test
#endif

// Direct reader regression: the same original CB1 range supplies camera rows
// and both candidate origins, through either one CPU transaction or one GPU Map.
template<class Check>
void nativeHudProjectionRebaseCases(ID3D11Device* device,ID3D11DeviceContext* context,Check check) {
    using Microsoft::WRL::ComPtr;
    namespace cb=edvr::native_hud_constants;
    using Reader=edvr::native_hud_projection::Reader;
    ComPtr<ID3D11DeviceContext1> context1;context->QueryInterface(IID_PPV_ARGS(&context1));
    struct Restore {
        ID3D11DeviceContext* context;ID3D11DeviceContext1* context1;
        ComPtr<ID3D11Buffer> buffers[2];UINT first[2]{},count[2]{};
        bool enabled=edvr::native_hud_phase::enabled.load();
        Restore(ID3D11DeviceContext* c,ID3D11DeviceContext1* c1):context(c),context1(c1) {
            ID3D11Buffer* raw[2]{};
            if(c1)c1->VSGetConstantBuffers1(0,2,raw,first,count);else c->VSGetConstantBuffers(0,2,raw);
            for(unsigned i=0;i<2;++i)buffers[i].Attach(raw[i]);
        }
        ~Restore() {
            ID3D11Buffer* raw[]={buffers[0].Get(),buffers[1].Get()};
            if(context1)context1->VSSetConstantBuffers1(0,2,raw,first,count);else context->VSSetConstantBuffers(0,2,raw);
            cb::reset();edvr::native_hud_phase::enabled.store(enabled);
        }
    } restore(context,context1.Get());
    cb::reset();edvr::native_hud_phase::enabled.store(true);
    const UINT first=context1?16u:0u;
    std::array<float,2048> scene{};std::array<float,256> draw{};
    for(unsigned i=0;i<12;++i)scene[4*(first+232)+i]=float(i+1);
    for(unsigned i=0;i<16;++i){scene[4*(first+269)+i]=float(100+i);draw[4*(first+4)+i]=float(200+i);}
    const float rebase[]={1234.5f,-22.f,9.25f,1.f};
    const float scenePosition[]={9876.f,-4321.f,77.f,1.f};
    std::memcpy(scene.data()+4*(first+274),rebase,sizeof(rebase));
    std::memcpy(scene.data()+4*(first+240),scenePosition,sizeof(scenePosition));
    auto create=[&](const void* data,UINT bytes) {
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=bytes;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA init{data,0,0};ComPtr<ID3D11Buffer> b;
        check(SUCCEEDED(device->CreateBuffer(&desc,&init,&b)),"rebase fixture creates original CB");return b;
    };
    auto sceneBuffer=create(scene.data(),sizeof(scene)),drawBuffer=create(draw.data(),sizeof(draw));
    if(!sceneBuffer || !drawBuffer)return;
    auto bind=[&] {
        ID3D11Buffer* raw[]={drawBuffer.Get(),sceneBuffer.Get()};
        if(context1){UINT starts[]={first,first},counts[]={16,336};context1->VSSetConstantBuffers1(0,2,raw,starts,counts);}
        else context->VSSetConstantBuffers(0,2,raw);
    };
    bind();Reader reader;Reader::Snapshot gpu;
    check(reader.read(context,0,4,gpu,true) && gpu.hasRebase && !gpu.cpuMirror && reader.gpuReads()==1 &&
          std::memcmp(gpu.rebase,rebase,sizeof(rebase))==0 &&
          std::memcmp(gpu.scenePosition,scenePosition,sizeof(scenePosition))==0 &&
          std::memcmp(gpu.scene.view,scene.data()+4*(first+232),sizeof(gpu.scene.view))==0 &&
          std::memcmp(gpu.scene.clip,scene.data()+4*(first+269),sizeof(gpu.scene.clip))==0 &&
          std::memcmp(gpu.draw,draw.data()+4*(first+4),sizeof(gpu.draw))==0,
          "GPU origin rows 240 and 274 share the exact ranged CB1 camera snapshot and CB0 draw");
    Reader::Snapshot ordinary;ordinary.hasRebase=true;ordinary.rebase[0]=77;ordinary.scenePosition[0]=88;
    const float zeros[4]{};
    check(reader.read(context,0,4,ordinary) && !ordinary.hasRebase &&
          std::memcmp(ordinary.rebase,zeros,sizeof(zeros))==0 &&
          std::memcmp(ordinary.scenePosition,zeros,sizeof(zeros))==0 && ordinary.sceneFirst==first && ordinary.drawFirst==first,
          "default reader call keeps old ranges and clears optional rebase output");
    scene[4*(first+274)]=2468.f;scene[4*(first+240)]=43210.f;
    context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,scene.data(),0,0);
    Reader::Snapshot fresh;
    check(reader.read(context,0,4,fresh,true) && fresh.rebase[0]==2468.f && fresh.scenePosition[0]==43210.f &&
          gpu.rebase[0]==1234.5f && gpu.scenePosition[0]==9876.f,
          "both GPU origin rows are current and earlier snapshots remain unchanged");
    D3D11_BUFFER_DESC desc{};sceneBuffer->GetDesc(&desc);cb::observeCreateBuffer(sceneBuffer.Get(),&desc,scene.data());
    drawBuffer->GetDesc(&desc);cb::observeCreateBuffer(drawBuffer.Get(),&desc,draw.data());
    const auto beforeMirror=reader.gpuReads();Reader::Snapshot mirrored;
    check(reader.read(context,0,4,mirrored,true) && mirrored.cpuMirror && mirrored.hasRebase &&
          mirrored.rebase[0]==2468.f && reader.gpuReads()==beforeMirror &&
          std::memcmp(mirrored.scenePosition,scene.data()+4*(first+240),sizeof(mirrored.scenePosition))==0 &&
          std::memcmp(mirrored.scene.view,fresh.scene.view,sizeof(fresh.scene.view))==0 &&
          mirrored.sceneBuffer==sceneBuffer && mirrored.drawBuffer==drawBuffer,
          "one CPU mirror transaction includes both origins with no GPU read");
    // An unknown draw CB forces the whole transaction onto the GPU. Mutate all
    // values so mixing known old CPU camera rows with GPU rebase is detectable.
    scene[4*(first+232)]=333;scene[4*(first+269)]=444;scene[4*(first+274)]=555;
    scene[4*(first+240)]=777;draw[4*(first+4)]=666;
    cb::invalidate(sceneBuffer.Get());cb::invalidate(drawBuffer.Get());
    context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,scene.data(),0,0);
    context->UpdateSubresource(drawBuffer.Get(),0,nullptr,draw.data(),0,0);
    sceneBuffer->GetDesc(&desc);cb::observeCreateBuffer(sceneBuffer.Get(),&desc,scene.data());
    check(reader.read(context,0,4,fresh,true) && !fresh.cpuMirror && fresh.hasRebase &&
          reader.gpuReads()==beforeMirror+1 && fresh.scene.view[0]==333 && fresh.scene.clip[0]==444 &&
          fresh.rebase[0]==555 && fresh.scenePosition[0]==777 && fresh.draw[0]==666,
          "partial CPU mirror miss falls back to one fresh complete GPU snapshot");
    // A physical 274-row buffer contains both legacy camera ranges but not
    // row 274; no old output or GPU-read counter may change on this refusal.
    auto shortBuffer=create(scene.data(),274*16);
    if(!shortBuffer)return;
    ID3D11Buffer* shortRaw=shortBuffer.Get();context->VSSetConstantBuffers(1,1,&shortRaw);
    Reader::Snapshot refused=fresh;const auto beforeRefusal=reader.gpuReads();
    check(!reader.read(context,0,4,refused,true) && refused.rebase[0]==555 && refused.scenePosition[0]==777 && refused.scene.view[0]==333 &&
          refused.draw[0]==666 && refused.hasRebase && refused.sceneBuffer==fresh.sceneBuffer &&
          reader.gpuReads()==beforeRefusal,
          "CB1 shorter than 275 rows refuses rebase without changing any output");
    check(reader.read(context,0,4,ordinary) && !ordinary.hasRebase,
          "same 274-row CB remains supported by the default legacy read");
    if(context1) {
        bind();UINT count=272;ID3D11Buffer* raw=sceneBuffer.Get();context1->VSSetConstantBuffers1(1,1,&raw,&first,&count);
        refused=fresh;
        check(!reader.read(context,0,4,refused,true) && refused.rebase[0]==555 && refused.scenePosition[0]==777 && refused.hasRebase,
              "short declared CB1 window refuses optional rebase without output mutation");
        bind();
        ComPtr<ID3D11Buffer> got;UINT gotFirst=0,gotCount=0;context1->VSGetConstantBuffers1(1,1,&got,&gotFirst,&gotCount);
        check(got==sceneBuffer && gotFirst==first && gotCount==336,"rebase reads preserve original first/count bindings");
    }
#ifdef EDVR_NATIVE_HUD_PHASE_TEST
    {
        using namespace native_hud_projection_test;
        bind();cb::invalidate();
        const bool savedInternal=edvr::g_flatComputeInternal;
        for(bool wasInternal:{false,true}) {
            edvr::g_flatComputeInternal=wasInternal;
            Reader faultReader;MapProbe probe;mapProbe=&probe;
            faultReader.afterMapForTest=&afterMap;
            faultReader.afterUnmapForTest=&afterUnmap;
            Reader::Snapshot result;result.scene.view[0]=-123.f;result.rebase[0]=-456.f;
            const auto beforeFault=faultReader.gpuReads();
            check(!faultingRead(&faultReader,context,&result) && probe.calls==1 && probe.first &&
                  result.scene.view[0]==-123.f && result.rebase[0]==-456.f && faultReader.gpuReads()==beforeFault,
                  "real staging Map then SEH leaves output and completed-read count unchanged");
            check(probe.unmaps==1,"after-Map SEH completes exactly one real Unmap");
            check(edvr::g_flatComputeInternal==wasInternal,"after-Map SEH restores original private-call scope");
            // Keep the fixture usable even for the old implementation's red run.
            edvr::g_flatComputeInternal=wasInternal;
            scene[4*(first+232)]=888;
            context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,scene.data(),0,0);
            check(faultReader.read(context,0,4,result,true) && probe.calls==2 && probe.unmaps==2 && probe.first==probe.last &&
                  probe.privateScope && result.scene.view[0]==888 && result.rebase[0]==555 &&
                  result.scenePosition[0]==777 && result.draw[0]==666 && faultReader.gpuReads()==beforeFault+1,
                  "after-Map SEH unmaps automatically and next read reuses the same staging buffer");
            if(probe.calls<2 && probe.first)context->Unmap(probe.first.Get(),0);
            faultReader.afterMapForTest=nullptr;
            faultReader.afterUnmapForTest=nullptr;
            faultReader.recover();faultReader.recover();
            check(faultReader.read(context,0,4,result,true) && faultReader.gpuReads()==beforeFault+2 &&
                  result.scene.view[0]==888 && edvr::g_flatComputeInternal==wasInternal,
                  "explicit recovery is repeatable and a new private read succeeds");
            mapProbe=nullptr;
        }
        edvr::g_flatComputeInternal=savedInternal;
    }
#endif
}

// Real D3D constant bindings and copies; no supplied geometry-provider verdict.
inline void nativeHudProjectionCases(ID3D11Device* device,ID3D11DeviceContext* context) {
    nativeHudProjectionRebaseCases(device,context,phaseCheck);
    using namespace edvr;
    using namespace native_hud_projection;
    Scene scene;
    scene.view[0]=scene.view[5]=scene.view[10]=1.f;
    const openxr::RawFov expected{-1.1f,.9f,-.8f,1.2f};
    scene.clip[0]=1.f;scene.clip[5]=1.f;scene.clip[8]=.1f;scene.clip[9]=-.2f;
    scene.clip[14]=.025f;scene.clip[11]=1.f;
    Measured measured;
    phaseCheck(measure(scene,measured) && matches(measured,expected),"original scene matrix yields its asymmetric lens");
    float draw[16]{};
    for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)draw[col*4+row]=scene.clip[row*4+col];
    draw[3]=125.f;draw[7]=-38.f;draw[15]=100.f;
    phaseCheck(sameSpatialProjection(scene,draw,false),"model translation is retained without changing the lens proof");
    phaseCheck(uniformProjection(draw,false,measured),"translated original matrix retains measured lens");
    phaseCheck(metricDepth(draw,false,measured),"model translation preserves the scene's metric depth law");
    auto modelScale=std::array<float,16>{};
    std::copy(draw,draw+16,modelScale.begin());
    for(unsigned row=0;row<4;++row)for(unsigned component=0;component<3;++component)modelScale[row*4+component]*=3.f;
    phaseCheck(uniformProjection(modelScale.data(),false,measured) && metricDepth(modelScale.data(),false,measured),
        "uniform model scaling preserves metric projection without forcing unit model axes");
    auto globalScale=modelScale;
    for(float& value:globalScale)value*=100.f;
    phaseCheck(uniformProjection(globalScale.data(),false,measured) && !metricDepth(globalScale.data(),false,measured),
        "homogeneous clip scaling keeps the lens but loses the scene's metric depth coefficient");
    draw[0]*=1.2f;
    phaseCheck(!sameSpatialProjection(scene,draw,false) && !uniformProjection(draw,false,measured),"different horizontal projection fails both checks");
    draw[0]/=1.2f;
    auto changed=scene;changed.view[1]=.5f;
    phaseCheck(measure(changed,measured) && matches(measured,expected),
        "unrelated view rows cannot override the shader-bound projection");
    changed=scene;changed.clip[3]=.1f;
    phaseCheck(!measure(changed,measured),"different homogeneous denominator refuses");
    changed=scene;changed.clip[13]=2.f;
    phaseCheck(!measure(changed,measured),"unaccounted scene projection translation refuses");

    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
    context->QueryInterface(IID_PPV_ARGS(&context1));
    const UINT first=context1?16u:0u;
    std::array<float,2048> sceneBytes{};
    std::array<float,256> drawBytes{};
    std::memcpy(sceneBytes.data()+4*(first+232),scene.view,sizeof(scene.view));
    std::memcpy(sceneBytes.data()+4*(first+269),scene.clip,sizeof(scene.clip));
    std::memcpy(drawBytes.data()+4*(first+4),draw,sizeof(draw));
    Microsoft::WRL::ComPtr<ID3D11Buffer> sceneBuffer,drawBuffer;
    D3D11_BUFFER_DESC desc{};desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    desc.ByteWidth=sizeof(sceneBytes);D3D11_SUBRESOURCE_DATA initial{sceneBytes.data(),0,0};
    phaseCheck(SUCCEEDED(device->CreateBuffer(&desc,&initial,&sceneBuffer)),"scene constant buffer created");
    desc.ByteWidth=sizeof(drawBytes);initial.pSysMem=drawBytes.data();
    phaseCheck(SUCCEEDED(device->CreateBuffer(&desc,&initial,&drawBuffer)),"draw constant buffer created");
    if(!sceneBuffer || !drawBuffer)return;
    ID3D11Buffer* bindings[2]={drawBuffer.Get(),sceneBuffer.Get()};
    if(context1){UINT starts[2]={first,first},counts[2]={16,336};context1->VSSetConstantBuffers1(0,2,bindings,starts,counts);}
    else context->VSSetConstantBuffers(0,2,bindings);
    Reader reader;Reader::Snapshot snapshot;
    phaseCheck(reader.read(context,0,4,snapshot),"read original ranged constant bindings at the draw");
    phaseCheck(snapshot.sceneBuffer==sceneBuffer && snapshot.drawBuffer==drawBuffer &&
        snapshot.sceneFirst==first && snapshot.drawFirst==first,"snapshot retains exact source identities and range origins");
    phaseCheck(std::memcmp(snapshot.scene.view,scene.view,sizeof(scene.view))==0 &&
        std::memcmp(snapshot.scene.clip,scene.clip,sizeof(scene.clip))==0 &&
        std::memcmp(snapshot.draw,draw,sizeof(draw))==0,"GPU copy returns shader-visible ranges exactly");
    phaseCheck(measure(snapshot.scene,measured) && matches(measured,expected),"actual GPU readback qualifies expected lens");
    Microsoft::WRL::ComPtr<ID3D11InputLayout> priorLayout,positionLayout;
    Microsoft::WRL::ComPtr<ID3D11Buffer> priorVertex,positionVertex;
    UINT priorStride=0,priorOffset=0;
    context->IAGetInputLayout(&priorLayout);
    context->IAGetVertexBuffers(0,1,&priorVertex,&priorStride,&priorOffset);
    const auto positionShader=compileCode("float4 main(float3 p:POSITION):SV_Position{return float4(p,1);}","vs_5_0");
    const D3D11_INPUT_ELEMENT_DESC positionInput{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    phaseCheck(SUCCEEDED(device->CreateInputLayout(&positionInput,1,positionShader.data(),positionShader.size(),&positionLayout)),
        "original flight HUD layout supplies implicit homogeneous one");
    EyeDrawSnapshot::rememberLayout(positionLayout.Get(),&positionInput,1,0xB7790CBFC6554097ull);
    context->IASetInputLayout(positionLayout.Get());
    const float positionValues[18]{};
    D3D11_BUFFER_DESC positionDesc{};positionDesc.ByteWidth=sizeof(positionValues);
    positionDesc.Usage=D3D11_USAGE_IMMUTABLE;positionDesc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA positionData{positionValues,0,0};
    phaseCheck(SUCCEEDED(device->CreateBuffer(&positionDesc,&positionData,&positionVertex)),"original flight HUD vertex buffer created");
    ID3D11Buffer* positionBinding=positionVertex.Get();const UINT positionStride=12,positionOffset=0;
    context->IASetVertexBuffers(0,1,&positionBinding,&positionStride,&positionOffset);
    // Enter the production callback with original GPU constants and the same
    // immutable source announcement used by the UI owner. No replacement
    // geometry-provider callback supplies the verdict in these cases.
    const auto savedPair=pairSource;const auto savedDraw=edvr::g_draw;
    const auto savedSource=native_hud_phase::sourceProvider.load();
    const auto savedCamera=edvr::native_hud_camera::pairProvider.load();
    const auto savedHeadState=edvr::g_nativeOnFootActive.load();
    edvr::g_nativeOnFootActive.store(false);g_draw.jx=g_draw.jy=0;
    native_hud_phase::sourceProvider.store(&phaseProvider);
    edvr::native_hud_camera::pairProvider.store(&fixtureWorldCamera);
    D3D11_VIEWPORT vp{0,0,64,64,0,1};context->RSSetViewports(1,&vp);
    for(unsigned multiplier:{2u,3u}){
        sourcePair(multiplier,600+multiplier);
        stageFixtureWorldCamera(0);
        for(unsigned endpoint=0;endpoint<2;++endpoint)for(unsigned eye=0;eye<2;++eye){
            auto& temporal=endpoint?pairSource.temporalCurrent:pairSource.temporalPrevious;
            auto& fg=endpoint?pairSource.current:pairSource.previous;
            const float values[4]={expected.left,expected.right,expected.top,expected.bottom};
            std::memcpy(temporal.frusta[eye],values,sizeof(values));
            fg.views[eye].fov[0]=std::atan(expected.left);fg.views[eye].fov[1]=std::atan(expected.right);
            fg.views[eye].fov[2]=std::atan(expected.bottom);fg.views[eye].fov[3]=std::atan(expected.top);
        }
        native_hud_phase::DrawGeometry geometry;
        phaseCheck(nativeHudLiveGeometry(context,pairSource,0,0xB7790CBFC6554097ull,
            0x8DEF46452FA459F5ull,fixtureArguments,geometry),"production callback qualifies current GPU projection at 2x/3x");
        phaseCheck(geometry.verifiedGeometry && geometry.clipWIsMetres && geometry.verifiedProjection &&
            geometry.sequence==pairSource.current.sequence,"live callback retains source identity with measured geometry");
        auto scaledBytes=drawBytes;
        for(unsigned i=0;i<16;++i)scaledBytes[4*(first+4)+i]*=100.f;
        context->UpdateSubresource(drawBuffer.Get(),0,nullptr,scaledBytes.data(),0,0);
        phaseCheck(!nativeHudLiveGeometry(context,pairSource,0,0xB7790CBFC6554097ull,
            0x8DEF46452FA459F5ull,fixtureArguments,geometry),"same visible lens with 100x homogeneous scale cannot claim metric distance");
        context->UpdateSubresource(drawBuffer.Get(),0,nullptr,drawBytes.data(),0,0);
        auto otherCameraBytes=sceneBytes;
        float rotatedView[12];matrix(turn(.4,-.2),{},rotatedView);
        float rotatedClip[16]{};
        for(unsigned row=0;row<3;++row)for(unsigned component=0;component<4;++component)
            for(unsigned k=0;k<3;++k)rotatedClip[row*4+component]+=rotatedView[row*4+k]*scene.clip[k*4+component];
        rotatedClip[14]=scene.clip[14];
        std::memcpy(otherCameraBytes.data()+4*(first+232),rotatedView,sizeof(rotatedView));
        std::memcpy(otherCameraBytes.data()+4*(first+269),rotatedClip,sizeof(rotatedClip));
        context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,otherCameraBytes.data(),0,0);
        phaseCheck(!nativeHudLiveGeometry(context,pairSource,0,0xB7790CBFC6554097ull,
            0x8DEF46452FA459F5ull,fixtureArguments,geometry),"same lens from another camera cannot borrow the temporal B pose");
        context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,sceneBytes.data(),0,0);
        auto stale=pairSource;--stale.current.sequence;
        phaseCheck(!nativeHudLiveGeometry(context,stale,0,0xB7790CBFC6554097ull,
            0x8DEF46452FA459F5ull,fixtureArguments,geometry),"production callback rejects stale source rather than inheriting approval");
        const float original=pairSource.temporalCurrent.frusta[0][0];pairSource.temporalCurrent.frusta[0][0]-=.1f;
        phaseCheck(!nativeHudLiveGeometry(context,pairSource,0,0xB7790CBFC6554097ull,
            0x8DEF46452FA459F5ull,fixtureArguments,geometry),"production callback rejects a mismatched actual draw lens");
        pairSource.temporalCurrent.frusta[0][0]=original;
    }
    pairSource=savedPair;g_draw=savedDraw;native_hud_phase::sourceProvider.store(savedSource);
    edvr::native_hud_camera::pairProvider.store(savedCamera);
    context->IASetInputLayout(priorLayout.Get());
    ID3D11Buffer* restoredVertex=priorVertex.Get();context->IASetVertexBuffers(0,1,&restoredVertex,&priorStride,&priorOffset);
    edvr::g_nativeOnFootActive.store(savedHeadState);
    sceneBytes[4*(first+269)]=1.25f;
    context->UpdateSubresource(sceneBuffer.Get(),0,nullptr,sceneBytes.data(),0,0);
    Reader::Snapshot updated;
    phaseCheck(reader.read(context,0,4,updated) && updated.scene.clip[0]==1.25f &&
        snapshot.scene.clip[0]==1.f,"same-resource write is observed; previous immutable snapshot remains unchanged");
    phaseCheck(measure(updated.scene,measured) && !matches(measured,expected),"new write cannot reuse a previous projection approval");
    Microsoft::WRL::ComPtr<ID3D11Buffer> bound[2];ID3D11Buffer* raw[2]{};
    if(context1){
        UINT starts[2]{},counts[2]{};context1->VSGetConstantBuffers1(0,2,raw,starts,counts);
        phaseCheck(starts[0]==first && starts[1]==first && counts[0]==16 && counts[1]==336,"readback preserves exact constant-buffer windows");
    }else context->VSGetConstantBuffers(0,2,raw);
    bound[0].Attach(raw[0]);bound[1].Attach(raw[1]);
    phaseCheck(bound[0]==drawBuffer && bound[1]==sceneBuffer,"readback preserves original bound objects");
    if(context1){
        UINT count=16;ID3D11Buffer* value=sceneBuffer.Get();context1->VSSetConstantBuffers1(1,1,&value,&first,&count);
        Reader::Snapshot refused;refused.scene.clip[0]=77.f;
        phaseCheck(!reader.read(context,0,4,refused) && refused.scene.clip[0]==77.f,"short scene binding range refuses without changing output");
    }
    ID3D11Buffer* none[2]{};context->VSSetConstantBuffers(0,2,none);
    phaseCheck(!g_flatComputeInternal,"projection readback restores private-call scope");
}
