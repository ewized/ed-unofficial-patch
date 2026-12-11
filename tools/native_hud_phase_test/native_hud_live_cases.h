#pragma once
#include <filesystem>
// Synthetic original shaders, actual production geometry reader and replay.
// Only the known VS clip-recipe declaration is fixture-specific. GPU constants,
// source identity, head/reference transforms and phase pixels use production paths.
namespace {
void nativeHudLiveCases(Rig& rig) {
    using namespace edvr;
    const auto checksBefore=g_checks,failuresBefore=g_fails,issuesBefore=replayIssues,callsBefore=geometryProviderCalls;
    const auto savedProvider=g_nativeHudGeometryProvider.load();
    const auto savedCamera=native_hud_camera::pairProvider.load();
    const auto savedVs=g_nativeHudTestVs,savedPs=g_nativeHudTestPs;
    const bool savedRecipe=g_nativeHudTestOriginalProjection;
    const bool savedOnFoot=g_nativeOnFootActive.load();
    const auto vsBytes=compileCode(
        "cbuffer Original:register(b0){float4 rows[8];}"
        "float4 main(float4 p:POSITION):SV_Position{float4 v=float4(p.xyz,1);"
        "return float4(dot(v,rows[4]),dot(v,rows[5]),p.w,dot(v,rows[7]));}","vs_5_0");
    const auto psBytes=compileCode(
        "cbuffer Material:register(b0){float4 color;}"
        "float4 main(float4 p:SV_Position):SV_Target{"
        "return float4(color.rgb*(p.x<32?1:.5),color.a);}","ps_5_0");
    const auto vsHash=remember('v',vsBytes),psHash=remember('p',psBytes);
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    phaseCheck(SUCCEEDED(rig.dev->CreateVertexShader(vsBytes.data(),vsBytes.size(),nullptr,&vs)),"live provider original metric VS created");
    phaseCheck(SUCCEEDED(rig.dev->CreatePixelShader(psBytes.data(),psBytes.size(),nullptr,&ps)),"live provider original material PS created");
    const D3D11_INPUT_ELEMENT_DESC input{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    phaseCheck(SUCCEEDED(rig.dev->CreateInputLayout(&input,1,vsBytes.data(),vsBytes.size(),&layout)),"live provider original input layout created");
    const auto buffer=[&](UINT bytes,UINT flags){
        ComPtr<ID3D11Buffer> out;D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=bytes;desc.BindFlags=flags;desc.Usage=D3D11_USAGE_DEFAULT;
        phaseCheck(SUCCEEDED(rig.dev->CreateBuffer(&desc,nullptr,&out)),"live provider original GPU buffer created");
        if(!out)throw std::runtime_error("live provider GPU buffer");
        return out;
    };
    auto vertices=buffer(6*16,D3D11_BIND_VERTEX_BUFFER);
    auto projection=buffer(8*16,D3D11_BIND_CONSTANT_BUFFER);
    auto scene=buffer(275*16,D3D11_BIND_CONSTANT_BUFFER);
    auto material=buffer(16,D3D11_BIND_CONSTANT_BUFFER);
    ComPtr<ID3D11BlendState> blends[3];
    for(unsigned op=0;op<3;++op){
        D3D11_BLEND_DESC desc{};auto& rt=desc.RenderTarget[0];
        rt.BlendEnable=TRUE;rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.SrcBlend=op==2?D3D11_BLEND_ZERO:D3D11_BLEND_ONE;
        rt.DestBlend=op==0?D3D11_BLEND_INV_SRC_ALPHA:op==1?D3D11_BLEND_ONE:D3D11_BLEND_SRC_COLOR;
        rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        phaseCheck(SUCCEEDED(rig.dev->CreateBlendState(&desc,&blends[op])),"live provider ordered blend created");
    }
    g_nativeHudTestVs=vsHash;g_nativeHudTestPs=psHash;g_nativeHudTestOriginalProjection=true;
    g_nativeOnFootActive.store(false);
    uiLayerSetNativeHudGeometryProvider(&nativeHudLiveGeometry);
    native_hud_phase::enabled.store(true);native_hud_phase::sourceProvider.store(&phaseProvider);
    native_hud_camera::pairProvider.store(&fixtureWorldCamera);
    sourceAvailable=true;
    std::array<std::array<float,4>,8> drawRows{};
    std::array<std::array<float,4>,275> sceneRows{};
    unsigned publishedPhases=0,comparedPixels=0,refusedSources=0;

    // Build the original shader's positive-Z projection independently of the
    // phase matrix. RawFov's top is negative; projectB uses view Y upwards.
    const auto uploadProjection=[&](unsigned eye){
        const auto& t=pairSource.temporalCurrent.frusta[eye];
        const double l=t[0]-g_stubs.jx*(double(t[1])-t[0])/kEyeW;
        const double r=t[1]-g_stubs.jx*(double(t[1])-t[0])/kEyeW;
        const double top=t[2]+g_stubs.jy*(double(t[3])-t[2])/kEyeH;
        const double bottom=t[3]+g_stubs.jy*(double(t[3])-t[2])/kEyeH;
        const float sx=float(2/(r-l)),sy=float(2/(bottom-top));
        const float cx=float(-(r+l)/(r-l)),cy=float(-(bottom+top)/(bottom-top));
        drawRows={};sceneRows={};
        drawRows[4]={sx,0,cx,0};drawRows[5]={0,sy,cy,0};
        drawRows[6]={0,0,0,.025f};drawRows[7]={0,0,1,0};
        sceneRows[232][0]=sceneRows[233][1]=sceneRows[234][2]=1;
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
            sceneRows[269+row][column]=drawRows[4+column][row];
        // Fixture B's world basis has a zero origin. The live reader requires
        // CB1[274] from the same snapshot as the clip camera.
        sceneRows[274]={0,0,0,0};
        rig.ctx->UpdateSubresource(projection.Get(),0,nullptr,drawRows.data(),0,0);
        rig.ctx->UpdateSubresource(scene.Get(),0,nullptr,sceneRows.data(),0,0);
    };
    const auto beginSource=[&](unsigned multiplier,uint64_t sequence){
        g_stubs.seq=sequence;g_stubs.jx=.3125f;g_stubs.jy=-.28125f;
        sourcePair(multiplier,sequence);g_fgSceneSafety.reset();doorFrame(rig,sequence-1);
        stageFixtureWorldCamera(0);stageFixtureWorldCamera(1);
        for(auto& eye:g_eye){eye.door.fullW=kDoorW;eye.door.fullH=kDoorH;}
    };
    // This returns after the real native take but before its phase reissues,
    // allowing negatives to mutate actual bound data at the reader boundary.
    const auto takeOriginal=[&](unsigned eye,unsigned op){
        bindGame(rig,int(eye),blends[op].Get());
        const D3D11_RECT scissor{0,0,LONG(kEyeW),LONG(kEyeH)};rig.ctx->RSSetScissorRects(1,&scissor);
        rig.ctx->VSSetShader(vs.Get(),nullptr,0);rig.ctx->PSSetShader(ps.Get(),nullptr,0);
        rig.ctx->IASetInputLayout(layout.Get());rig.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const auto& m=materials[op];
        const V points[6]={{-.32,-.25,-m.depth},{-.32,.25,-m.depth},{.32,.25,-m.depth},
                           {-.32,-.25,-m.depth},{.32,.25,-m.depth},{.32,-.25,-m.depth}};
        std::array<std::array<float,4>,6> data{};
        for(unsigned i=0;i<6;++i){
            const auto clip=projectB(eye,points[i],m.z);
            data[i]={(clip[0]-drawRows[4][2]*clip[3])/drawRows[4][0],
                     (clip[1]-drawRows[5][2]*clip[3])/drawRows[5][1],clip[3],clip[2]};
        }
        rig.ctx->UpdateSubresource(vertices.Get(),0,nullptr,data.data(),0,0);
        rig.ctx->UpdateSubresource(material.Get(),0,nullptr,m.c,0,0);
        ID3D11Buffer* v=vertices.Get();UINT stride=16,offset=0;rig.ctx->IASetVertexBuffers(0,1,&v,&stride,&offset);
        ID3D11Buffer* cb[2]={projection.Get(),scene.Get()};rig.ctx->VSSetConstantBuffers(0,2,cb);
        ID3D11Buffer* color=material.Get();rig.ctx->PSSetConstantBuffers(0,1,&color);
        auto& vsSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];vsSlot.ptr=vs.Get();vsSlot.hash=vsHash;++vsSlot.gen;
        auto& psSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)];psSlot.ptr=ps.Get();psSlot.hash=psHash;++psSlot.gen;
        phaseCheck(uiLayerDecide(rig.ctx.Get(),int(UiLayerFamily::kPanel),true,false),"live provider original decision admitted");
        phaseCheck(uiLayerBegin(rig.ctx.Get()),"live provider original take begins");
        rig.ctx->Draw(6,0);uiLayerEnd(rig.ctx.Get());
        if(uiLayerMultiplyBegin(rig.ctx.Get())){rig.ctx->Draw(6,0);uiLayerEnd(rig.ctx.Get());}
    };
    const auto replay=[&]{
        const auto before=take(rig.ctx.Get());
        phaseCheck(g_nativeHudGeometryProvider.load()==&nativeHudLiveGeometry,"phase reissue selects production provider directly");
        uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
        uiLayerSeedDrawOutcome(true,false,true,true);
        phaseCheck(same(before,take(rig.ctx.Get())),"production geometry read and phase reissue preserve native pipeline");
        ID3D11Buffer* cb[2]{};rig.ctx->VSGetConstantBuffers(0,2,cb);
        phaseCheck(cb[0]==projection.Get() && cb[1]==scene.Get(),"original projection and scene CBs remain bound");
        for(auto* b:cb)if(b)b->Release();
    };
    const auto publish=[&](unsigned eye,unsigned multiplier,uint64_t sequence,bool expected){
        auto& native=g_eye[eye];native.temporalOut=rig.frame[eye].tex.Get();native.temporalOutSeq=sequence;
        native.submitted=rig.eye[eye].tex.Get();native.submittedSeq=sequence;native.door.doorSeq=sequence;native.doorFromPass=true;
        for(unsigned phase=1;phase<multiplier;++phase){
            struct Captured{ComPtr<ID3D11Texture2D> layer,multiply;unsigned calls=0;} captured;
            const auto sink=+[](void* cookie,const UiLayerFgPlanes& planes) noexcept {
                auto& c=*static_cast<Captured*>(cookie);++c.calls;c.layer=planes.layer;c.multiply=planes.multiply;return true;
            };
            const uint32_t region[4]={0,0,kDoorW,kDoorH};const float uv[4]={0,0,1,1};UiLayerFgInfo info;
            const bool ok=uiLayerFgCapturePhaseTo(rig.ctx.Get(),sequence,eye,rig.frame[eye].tex.Get(),region,uv,phase,pairSource,sink,&captured,&info);
            phaseCheck(ok==expected && captured.calls==(expected?1u:0u),"live source publication agrees with complete geometry evidence");
            if(!expected || !captured.layer || !captured.multiply){
                phaseCheck(!expected,"live positive publication contains both operator planes");continue;
            }
            ++publishedPhases;
            const auto layer=pixels(rig,captured.layer.Get()),mult=pixels(rig,captured.multiply.Get());
            for(unsigned y=0;y<kDoorH;++y)for(unsigned x=0;x<kDoorW;++x){
                float color[3]{},transmission=1,multiply[3]={1,1,1};bool edge=false;
                for(unsigned op=0;op<3;++op){
                    const auto h=hit(eye,phase,multiplier,x,y,materials[op].depth);edge|=h.edge;
                    if(!h.inside)continue;
                    const float gain=h.x<32?1.f:.5f;
                    for(unsigned c=0;c<3;++c){
                        const double value=materials[op].c[c]*gain;
                        color[c]=quantize(op==0?value+color[c]*(1-materials[op].c[3]):op==1?color[c]+value:color[c]*value);
                        if(op==2)multiply[c]=quantize(multiply[c]*value);
                    }
                    if(op==0)transmission=quantize(transmission*(1-materials[op].c[3]));
                }
                if(edge)continue;++comparedPixels;const auto at=y*kDoorW+x;
                for(unsigned c=0;c<3;++c){
                    phaseCheck(std::abs(int((layer[at]>>(8*c))&255)-int(std::lround(color[c]*255)))<=2,"production-provider phase color matches independent ray/plane oracle");
                    phaseCheck(std::abs(int((mult[at]>>(8*c))&255)-int(std::lround(multiply[c]*255)))<=2,"production-provider phase multiply matches independent ray/plane oracle");
                }
                phaseCheck(std::abs(int(layer[at]>>24)-int(std::lround(transmission*255)))<=1,"production-provider phase transmittance matches ordered oracle");
            }
        }
    };

    for(unsigned multiplier:{2u,3u}){
        const uint64_t sequence=700+multiplier;beginSource(multiplier,sequence);
        for(unsigned eye=0;eye<2;++eye){
            uploadProjection(eye);
            for(unsigned op=0;op<3;++op){
                takeOriginal(eye,op);const auto issues=replayIssues;replay();
                phaseCheck(!g_nativeHudPhases[eye].failure && replayIssues==issues+(multiplier-1)*(op==2?2:1),"production provider reissues every ordered phase draw at 2x/3x");
            }
            publish(eye,multiplier,sequence,true);
        }
    }
    // A successful read of these same objects must not cache their approval.
    // Corrupt one bound buffer after a successful phase draw, then repair it:
    // the source must remain poisoned, and publication must not call the sink.
    for(unsigned negative=0;negative<3;++negative){
        const uint64_t sequence=710+negative;beginSource(3,sequence);uploadProjection(0);
        takeOriginal(0,0);replay();phaseCheck(!g_nativeHudPhases[0].failure,"negative control first proves same-resource live admission");
        takeOriginal(0,1);
        const auto frozen=pairSource;
        if(negative==0){sceneRows[269][0]*=1.25f;rig.ctx->UpdateSubresource(scene.Get(),0,nullptr,sceneRows.data(),0,0);}
        if(negative==1){drawRows[4][0]*=1.25f;rig.ctx->UpdateSubresource(projection.Get(),0,nullptr,drawRows.data(),0,0);}
        if(negative==2){
            ++pairSource.temporalCurrent.recommendedWidth;
            native_hud_phase::DrawGeometry geometry;
            phaseCheck(!nativeHudLiveGeometry(rig.ctx.Get(),frozen,0,vsHash,psHash,fixtureArguments,geometry),"production provider rechecks current source after reading valid GPU constants");
        }
        const auto issues=replayIssues;replay();
        phaseCheck(g_nativeHudPhases[0].failure && replayIssues==issues,"changed actual CB or source epoch refuses further phase draws");
        uploadProjection(0);if(negative==2)pairSource=frozen;
        replay();phaseCheck(g_nativeHudPhases[0].failure && replayIssues==issues,"repair cannot clear incomplete source admission");
        publish(0,3,sequence,false);++refusedSources;
        phaseCheck(!g_stoodDown && !g_crispStoodDown && !g_weaponsStoodDown,"bad live geometry does not disable native presentation");
    }
    beginSource(2,718);uploadProjection(0);takeOriginal(0,0);
    fixtureWorldCameras[0].previous.valid=false;
    namespace fs=std::filesystem;
    const auto logDir=fs::temp_directory_path()/(L"edup-hud-pair-"+std::to_wstring(GetCurrentProcessId()));
    const bool logDirCreated=fs::create_directory(logDir);
    const bool logOpened=logDirCreated&&Log::get().open(logDir.wstring(),L"hudpair");
    phaseCheck(logOpened,"missing pair fixture opens a private log");
    const bool savedGameplay=panelProbeGameplay;
    const bool savedDiagnostics=native_hud_camera::diagnosticProbesEnabled.exchange(false);
    panelProbeGameplay=false;
    const auto readsBeforeMiss=g_nativeHudProjectionReader.gpuReads();
    native_hud_phase::DrawGeometry missingPair;
    phaseCheck(!nativeHudLiveGeometry(rig.ctx.Get(),pairSource,0,vsHash,psHash,fixtureArguments,missingPair) &&
        std::strcmp(g_nativeHudGeometryDetail,"world_camera_pair")==0 &&
        g_nativeHudProjectionReader.gpuReads()==readsBeforeMiss,
        "missing previous world camera refuses before any projection readback");
    if(logOpened) {
        constexpr char enablingDiagnostics[]="fixture enabling HUD camera diagnostics";
        Log::get().note("%s",enablingDiagnostics);
        native_hud_camera::diagnosticProbesEnabled.store(true);
        nativeHudLiveGeometry(rig.ctx.Get(),pairSource,0,vsHash,psHash,fixtureArguments,missingPair);
        nativeHudLiveGeometry(rig.ctx.Get(),pairSource,0,vsHash,psHash,fixtureArguments,missingPair);
        panelProbeGameplay=true;
        nativeHudLiveGeometry(rig.ctx.Get(),pairSource,0,vsHash,psHash,fixtureArguments,missingPair);
        Log::get().close();
        const auto identity="previous_sequence="+std::to_string(pairSource.previous.sequence)+
                            " current_sequence="+std::to_string(pairSource.current.sequence);
        unsigned disabledReports=0,unconfirmedReports=0,confirmedReports=0;
        for(const auto& file:fs::directory_iterator(logDir)) {
            if(file.path().extension()!=L".log")continue;
            std::ifstream log(file.path());
            std::string line;
            bool diagnosticsEnabled=false;
            while(std::getline(log,line)) {
                if(line.find(enablingDiagnostics)!=std::string::npos)diagnosticsEnabled=true;
                if(line.find("native HUD camera pair unavailable")==std::string::npos||
                   line.find(identity)==std::string::npos)continue;
                if(!diagnosticsEnabled)++disabledReports;
                if(line.find("sample=0")!=std::string::npos&&line.find("session=unconfirmed")!=std::string::npos)++unconfirmedReports;
                if(line.find("sample=1")!=std::string::npos&&line.find("session=journal")!=std::string::npos)++confirmedReports;
            }
        }
        phaseCheck(disabledReports==0,"developer mode off suppresses missing-pair probe output");
        phaseCheck(unconfirmedReports==1&&confirmedReports==1&&g_nativeHudProjectionReader.gpuReads()==readsBeforeMiss,
            "unconfirmed session reports exact missing pair once without spending matrix quota or reading GPU buffers");
    }
    panelProbeGameplay=savedGameplay;
    native_hud_camera::diagnosticProbesEnabled.store(savedDiagnostics);
    if(logDirCreated)fs::remove_all(logDir);
    // A fresh source recovers with the repaired resources and real provider.
    beginSource(2,720);uploadProjection(1);takeOriginal(1,0);const auto recoveredIssues=replayIssues;replay();
    phaseCheck(!g_nativeHudPhases[1].failure && replayIssues==recoveredIssues+1,"fresh live source recovers after same-resource rejection");
    phaseCheck(publishedPhases==6 && comparedPixels>0 && refusedSources==3,"live provider covers both eyes and all 2x/3x phases plus three source refusals");
    phaseCheck(geometryProviderCalls==callsBefore,"live integration never calls the fixture geometry provider");
    std::printf("native HUD live provider WARP: phases=%u oracle_pixels=%u refused_sources=%u checks=%u failures=%u prior_failures=%u replay_issues=%u synthetic_original_shaders=1\n",
        publishedPhases,comparedPixels,refusedSources,g_checks-checksBefore,g_fails-failuresBefore,failuresBefore,replayIssues-issuesBefore);
    uiLayerSetNativeHudGeometryProvider(savedProvider);g_nativeHudTestVs=savedVs;g_nativeHudTestPs=savedPs;
    g_nativeHudTestOriginalProjection=savedRecipe;g_nativeOnFootActive.store(savedOnFoot);
    native_hud_camera::pairProvider.store(savedCamera);
}
} // namespace
