#pragma once
// The observed E904 contract on actual D3D depth/stencil resources. The shader
// is synthetic; projection evidence and phase replay use the live provider.
namespace {
struct StencilOracleHit {bool inside=false,edge=false;double x=0,y=0,z=0;};
StencilOracleHit stencilOracle(unsigned eye,unsigned phase,unsigned multiplier,unsigned x,unsigned y) {
    constexpr double plane=1.1;
    const auto g=geometry(eye);const double fraction=double(phase)/multiplier;
    const auto q=interpolate(g.a,g.b,fraction);V origin{};
    for(unsigned i=0;i<3;++i)origin[i]=g.pa[i]+fraction*(g.pb[i]-g.pa[i]);
    const auto& t=pairSource.temporalCurrent.frusta[eye];
    const auto ray=rotate(q,{t[0]+(double(t[1])-t[0])*(x+.5)/kDoorW,
                            t[3]+(double(t[2])-t[3])*(y+.5)/kDoorH,-1});
    const double travel=(-plane-origin[2])/ray[2];V point{};
    for(unsigned i=0;i<3;++i)point[i]=origin[i]+travel*ray[i];
    StencilOracleHit h;h.inside=travel>0 && std::fabs(point[0])<.32 && std::fabs(point[1])<.25;
    h.edge=std::fabs(std::fabs(point[0])-.32)<.025 || std::fabs(std::fabs(point[1])-.25)<.025;
    const auto clip=projectB(eye,point,0);h.x=(clip[0]/clip[3]*.5+.5)*kEyeW;
    h.y=(-clip[1]/clip[3]*.5+.5)*kEyeH;h.z=.025/clip[3];
    h.inside=h.inside && clip[3]>0 && h.x>=0 && h.x<kEyeW && h.y>=0 && h.y<kEyeH;
    // Stay clear of texel and triangle boundaries; no image tolerance hides a
    // wrong bit, comparison, eye, or use of phase coordinates for the B mask.
    h.edge=h.edge || std::fabs(h.x-std::round(h.x))<.04 || std::fabs(h.y-std::round(h.y))<.04;
    return h;
}
uint8_t stencilBits(unsigned eye,unsigned x,unsigned y) {
    return uint8_t(((x/7+y/5+eye)&1?0x80:0) | ((x*3+y*5+eye*11)&0x7f));
}
float stencilDepth(unsigned x,unsigned y) {return (x/11+y/9)%3==0?.2f:.005f;}
std::vector<uint8_t> stencilResourceBytes(Rig& rig,ID3D11Texture2D* texture,unsigned bytesPerPixel) {
    D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    phaseCheck(SUCCEEDED(rig.dev->CreateTexture2D(&desc,nullptr,&staging)),"stencil source staging allocation");
    if(!staging)throw std::runtime_error("stencil staging");
    rig.ctx->CopyResource(staging.Get(),texture);D3D11_MAPPED_SUBRESOURCE mapped{};
    phaseCheck(SUCCEEDED(rig.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"stencil source readback");
    if(!mapped.pData)throw std::runtime_error("stencil source map");
    std::vector<uint8_t> result(desc.Width*desc.Height*bytesPerPixel);
    for(unsigned y=0;y<desc.Height;++y)std::memcpy(result.data()+y*desc.Width*bytesPerPixel,
        static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch,desc.Width*bytesPerPixel);
    rig.ctx->Unmap(staging.Get(),0);return result;
}
void nativeHudStencilCases(Rig& rig) {
    using namespace edvr;
    const auto firstCheck=g_checks,firstFailure=g_fails,firstSynthetic=geometryProviderCalls;
    const auto priorProvider=g_nativeHudGeometryProvider.load();
    const auto priorCamera=native_hud_camera::pairProvider.load();
    const auto priorVs=g_nativeHudTestVs,priorPs=g_nativeHudTestPs;
    const bool priorRecipe=g_nativeHudTestOriginalProjection,priorFoot=g_nativeOnFootActive.load();
    const auto priorDsv=rig.dsv;
    const auto vb=compileCode("cbuffer Original:register(b0){float4 rows[8];}"
        "float4 main(float3 p:POSITION):SV_Position{float4 v=float4(p,1);"
        "return float4(dot(v,rows[4]),dot(v,rows[5]),dot(v,rows[6]),dot(v,rows[7]));}","vs_5_0");
    const auto pb=compileCode("cbuffer Material:register(b0){float4 color;}"
        "float4 main(float4 p:SV_Position):SV_Target{return float4(color.rgb*(p.x<32?1:.5),color.a);}","ps_5_0");
    const auto vh=remember('v',vb),ph=remember('p',pb);
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11InputLayout> layout;
    phaseCheck(SUCCEEDED(rig.dev->CreateVertexShader(vb.data(),vb.size(),nullptr,&vs)),"stencil metric original VS");
    phaseCheck(SUCCEEDED(rig.dev->CreatePixelShader(pb.data(),pb.size(),nullptr,&ps)),"stencil original material PS");
    D3D11_INPUT_ELEMENT_DESC input{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    phaseCheck(SUCCEEDED(rig.dev->CreateInputLayout(&input,1,vb.data(),vb.size(),&layout)),"stencil original position layout");
    const auto buffer=[&](UINT bytes,UINT flags){
        ComPtr<ID3D11Buffer> result;D3D11_BUFFER_DESC desc{};desc.ByteWidth=bytes;desc.BindFlags=flags;
        phaseCheck(SUCCEEDED(rig.dev->CreateBuffer(&desc,nullptr,&result)),"stencil fixture buffer");
        if(!result)throw std::runtime_error("stencil buffer");return result;
    };
    auto vertex=buffer(6*12,D3D11_BIND_VERTEX_BUFFER),projection=buffer(8*16,D3D11_BIND_CONSTANT_BUFFER);
    auto scene=buffer(275*16,D3D11_BIND_CONSTANT_BUFFER),material=buffer(16,D3D11_BIND_CONSTANT_BUFFER);
    const float color[4]={.25f,.125f,.375f,0};rig.ctx->UpdateSubresource(material.Get(),0,nullptr,color,0,0);
    D3D11_BLEND_DESC blendDesc{};auto& rt=blendDesc.RenderTarget[0];rt.BlendEnable=TRUE;
    rt.SrcBlend=rt.DestBlend=rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;
    rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> blend;
    phaseCheck(SUCCEEDED(rig.dev->CreateBlendState(&blendDesc,&blend)),"stencil additive material blend");
    D3D11_DEPTH_STENCIL_DESC contract{};contract.DepthEnable=TRUE;contract.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
    contract.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;contract.StencilEnable=TRUE;
    contract.StencilReadMask=0x80;contract.StencilWriteMask=0;
    contract.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_COMPARISON_EQUAL};
    contract.BackFace=contract.FrontFace;
    ComPtr<ID3D11DepthStencilState> state;
    phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilState(&contract,&state)),"observed E904 read-only stencil/depth state");
    auto depthOnlyContract=contract;depthOnlyContract.StencilEnable=FALSE;
    ComPtr<ID3D11DepthStencilState> depthOnlyState;
    phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilState(&depthOnlyContract,&depthOnlyState)),"same material nonstencil cache primer");
    g_nativeHudTestVs=vh;g_nativeHudTestPs=ph;g_nativeHudTestOriginalProjection=true;g_nativeOnFootActive.store(false);
    uiLayerSetNativeHudGeometryProvider(&nativeHudLiveGeometry);native_hud_camera::pairProvider.store(&fixtureWorldCamera);
    native_hud_phase::sourceProvider.store(&phaseProvider);native_hud_phase::enabled.store(true);sourceAvailable=true;
    unsigned phasePairs=0,depthOnlyPairs=0,d24Rejected=0,compared=0,passed=0,masked=0,depthRejected=0,wrongCoordinate=0,refused=0;
    uint64_t nextSequence=1000;
    // Prime the real shader cache through nonstencil replay, then alternate
    // the same original VS/PS objects into read-only stencil replay.
    for(DXGI_FORMAT format:{DXGI_FORMAT_D32_FLOAT,DXGI_FORMAT_D32_FLOAT_S8X24_UINT,DXGI_FORMAT_D24_UNORM_S8_UINT})
    for(unsigned multiplier:{2u,3u}) {
        const bool hasStencil=format!=DXGI_FORMAT_D32_FLOAT;
        const bool rejectD24=format==DXGI_FORMAT_D24_UNORM_S8_UINT;
        const auto sequence=nextSequence++;g_stubs.seq=sequence;g_stubs.jx=.3125f;g_stubs.jy=-.28125f;
        sourcePair(multiplier,sequence);g_fgSceneSafety.reset();doorFrame(rig,sequence-1);
        stageFixtureWorldCamera(0);stageFixtureWorldCamera(1);
        for(auto& eye:g_eye){eye.door.fullW=kDoorW;eye.door.fullH=kDoorH;}
        for(unsigned eye=0;eye<2;++eye){
            sourcePair(multiplier,sequence);stageFixtureWorldCamera(0);stageFixtureWorldCamera(1);
            const unsigned pixelBytes=format==DXGI_FORMAT_D32_FLOAT_S8X24_UINT?8u:4u;
            std::vector<uint8_t> initial(kEyeW*kEyeH*pixelBytes);
            for(unsigned y=0;y<kEyeH;++y)for(unsigned x=0;x<kEyeW;++x){
                auto* at=initial.data()+(y*kEyeW+x)*pixelBytes;const float z=stencilDepth(x,y);
                const uint32_t s=stencilBits(eye,x,y);
                if(pixelBytes==8){std::memcpy(at,&z,4);std::memcpy(at+4,&s,4);}
                else if(!hasStencil)std::memcpy(at,&z,4);
                else {const uint32_t packed=uint32_t(std::lround(double(z)*16777215.))|(s<<24);std::memcpy(at,&packed,4);}
            }
            D3D11_TEXTURE2D_DESC desc{};desc.Width=kEyeW;desc.Height=kEyeH;desc.MipLevels=desc.ArraySize=1;
            desc.Format=format;desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
            D3D11_SUBRESOURCE_DATA data{initial.data(),kEyeW*pixelBytes,0};ComPtr<ID3D11Texture2D> depth;
            phaseCheck(SUCCEEDED(rig.dev->CreateTexture2D(&desc,&data,&depth)),"typed original stencil source created");
            if(!depth)throw std::runtime_error("typed stencil depth");
            D3D11_DEPTH_STENCIL_VIEW_DESC view{};view.Format=format;view.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
            phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilView(depth.Get(),&view,&rig.dsv)),"original writable DSV with read-only draw contract");
            const auto beforeDepth=stencilResourceBytes(rig,depth.Get(),pixelBytes);
            const auto& t=pairSource.temporalCurrent.frusta[eye];
            const double l=t[0]-g_stubs.jx*(double(t[1])-t[0])/kEyeW,r=t[1]-g_stubs.jx*(double(t[1])-t[0])/kEyeW;
            const double top=t[2]+g_stubs.jy*(double(t[3])-t[2])/kEyeH,bottom=t[3]+g_stubs.jy*(double(t[3])-t[2])/kEyeH;
            std::array<std::array<float,4>,8> rows{};std::array<std::array<float,4>,275> sceneRows{};
            rows[4]={float(2/(r-l)),0,float(-(r+l)/(r-l)),0};
            rows[5]={0,float(2/(bottom-top)),float(-(bottom+top)/(bottom-top)),0};
            rows[6]={0,0,0,.025f};rows[7]={0,0,1,0};
            sceneRows[232][0]=sceneRows[233][1]=sceneRows[234][2]=1;
            for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)sceneRows[269+row][col]=rows[4+col][row];
            // Fixture B uses the origin at zero; keep that row bound with its camera.
            sceneRows[274]={0,0,0,0};
            rig.ctx->UpdateSubresource(projection.Get(),0,nullptr,rows.data(),0,0);
            rig.ctx->UpdateSubresource(scene.Get(),0,nullptr,sceneRows.data(),0,0);
            const V points[6]={{-.32,-.25,-1.1},{-.32,.25,-1.1},{.32,.25,-1.1},
                               {-.32,-.25,-1.1},{.32,.25,-1.1},{.32,-.25,-1.1}};
            std::array<std::array<float,3>,6> positions{};
            for(unsigned i=0;i<6;++i){const auto clip=projectB(eye,points[i],0);
                positions[i]={(clip[0]-rows[4][2]*clip[3])/rows[4][0],(clip[1]-rows[5][2]*clip[3])/rows[5][1],clip[3]};}
            rig.ctx->UpdateSubresource(vertex.Get(),0,nullptr,positions.data(),0,0);
            auto* originalState=hasStencil?state.Get():depthOnlyState.Get();
            bindGame(rig,int(eye),blend.Get(),originalState);
            rig.ctx->OMSetDepthStencilState(originalState,0); // observed E904 reference, not the helper's sentinel 7
            const D3D11_RECT scissor{0,0,LONG(kEyeW),LONG(kEyeH)};rig.ctx->RSSetScissorRects(1,&scissor);
            rig.ctx->VSSetShader(vs.Get(),nullptr,0);rig.ctx->PSSetShader(ps.Get(),nullptr,0);
            rig.ctx->IASetInputLayout(layout.Get());rig.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11Buffer* v=vertex.Get();UINT stride=12,offset=0;rig.ctx->IASetVertexBuffers(0,1,&v,&stride,&offset);
            ID3D11Buffer* cb[2]={projection.Get(),scene.Get()};rig.ctx->VSSetConstantBuffers(0,2,cb);
            ID3D11Buffer* m=material.Get();rig.ctx->PSSetConstantBuffers(0,1,&m);
            auto& vsSlot=detail::g_bindingSlots[size_t(BindSlot::Vs)];vsSlot.ptr=vs.Get();vsSlot.hash=vh;++vsSlot.gen;
            auto& psSlot=detail::g_bindingSlots[size_t(BindSlot::Ps)];psSlot.ptr=ps.Get();psSlot.hash=ph;++psSlot.gen;
            phaseCheck(uiLayerDecide(rig.ctx.Get(),int(UiLayerFamily::kPanel),true,false),"stencil original UI decision");
            phaseCheck(uiLayerBegin(rig.ctx.Get()),"stencil original UI take");rig.ctx->Draw(6,0);uiLayerEnd(rig.ctx.Get());
            native_hud_phase::DrawGeometry geometryEvidence;
            phaseCheck(nativeHudLiveGeometry(rig.ctx.Get(),pairSource,eye,vh,ph,fixtureArguments,geometryEvidence),
                       "stencil fixture uses actual live geometry qualification");
            const auto before=take(rig.ctx.Get());
            ID3D11ShaderResourceView* beforeViews[128]{};rig.ctx->PSGetShaderResources(0,128,beforeViews);
            const auto issues=replayIssues;
            uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
            if(g_nativeHudPhases[eye].failure && !rejectD24)std::printf("stencil diagnostic: format=%u multiplier=%u eye=%u refusal=%u geometry=%s\n",
                unsigned(format),multiplier,eye,g_nativeHudPhases[eye].failure,g_nativeHudGeometryDetail);
            if(rejectD24){
                phaseCheck(g_nativeHudPhases[eye].failure==15 && replayIssues==issues,
                           "unqualified D24 precision refuses before any phase replay");
            } else phaseCheck(!g_nativeHudPhases[eye].failure && replayIssues==issues+multiplier-1,
                              "observed E904 read-only stencil contract replays every phase");
            phaseCheck(same(before,take(rig.ctx.Get())),"stencil replay restores original pipeline and stencil reference");
            ID3D11ShaderResourceView* afterViews[128]{};rig.ctx->PSGetShaderResources(0,128,afterViews);
            for(unsigned slot=0;slot<128;++slot){phaseCheck(beforeViews[slot]==afterViews[slot],"depth and stencil private SRV bindings both restored");
                if(beforeViews[slot])beforeViews[slot]->Release();if(afterViews[slot])afterViews[slot]->Release();}
            phaseCheck(stencilResourceBytes(rig,depth.Get(),pixelBytes)==beforeDepth,"phase capture and replay never modify original depth or stencil bytes");
            uiLayerSeedDrawOutcome(true,false,true,true);
            if(rejectD24){++d24Rejected;continue;}
            const auto compare=[&](ID3D11Texture2D* image,unsigned phase){
                const auto imagePixels=pixels(rig,image);unsigned passCount=0,maskCount=0,depthCount=0;const auto beforePixels=g_fails;bool detailed=false;
                for(unsigned y=0;y<kDoorH;++y)for(unsigned x=0;x<kDoorW;++x){
                    const auto h=stencilOracle(eye,phase,multiplier,x,y);if(h.edge)continue;
                    bool visible=false;
                    if(h.inside){const unsigned sx=unsigned(h.x),sy=unsigned(h.y);
                        const bool stencilPass=!hasStencil || (stencilBits(eye,sx,sy)&0x80)==0;
                        const bool depthPass=h.z>=stencilDepth(sx,sy);visible=stencilPass && depthPass;
                        if(visible)++passCount;else if(!stencilPass)++maskCount;else ++depthCount;
                        const unsigned wrongX=x*kEyeW/kDoorW,wrongY=y*kEyeH/kDoorH;
                        if(hasStencil && stencilPass!=((stencilBits(eye,wrongX,wrongY)&0x80)==0))++wrongCoordinate;
                    }
                    // The native synthetic PS is not registered for crisp SV_Position remapping;
                    // it reads private-layer X. The phase patch restores original-source X.
                    // Stencil and depth expectations always use the independent source-B ray.
                    const double materialX=phase==multiplier?double(x)+.5:h.x;
                    const uint32_t expected=visible?(materialX<32?0xff602040u:0xff301020u):0xff000000u;const uint32_t actual=imagePixels[y*kDoorW+x];
                    bool mismatch=false;for(unsigned c=0;c<4;++c)mismatch|=std::abs(int((actual>>(c*8))&255)-int((expected>>(c*8))&255))>1;
                    if(mismatch && !detailed){detailed=true;std::printf("stencil pixel: format=%u eye=%u phase=%u/%u at=%u,%u source=%.6f,%.6f z=%.6f inside=%u expected=%08X actual=%08X\n",
                        unsigned(format),eye,phase,multiplier,x,y,h.x,h.y,h.z,unsigned(h.inside),expected,actual);}
                    for(unsigned c=0;c<4;++c)phaseCheck(std::abs(int((actual>>(c*8))&255)-int((expected>>(c*8))&255))<=1,
                        "source-B stencil bit and GREATER_EQUAL depth match independent head-turn pixels");
                    ++compared;
                }
                phaseCheck(passCount && (!hasStencil || maskCount) && depthCount,"oracle exercises visible, stencil-masked and depth-rejected regions");
                if(g_fails!=beforePixels)std::printf("stencil image: format=%u eye=%u phase=%u/%u failures=%u\n",unsigned(format),eye,phase,multiplier,g_fails-beforePixels);
                passed+=passCount;masked+=maskCount;depthRejected+=depthCount;
            };
            // The native and generated images must preserve the same source-B
            // stencil selection, while the phase's eye moves independently.
            if(g_eye[eye].tex)compare(g_eye[eye].tex.Get(),multiplier);
            auto& native=g_eye[eye];native.temporalOut=rig.frame[eye].tex.Get();native.temporalOutSeq=sequence;
            native.submitted=rig.eye[eye].tex.Get();native.submittedSeq=sequence;native.door.doorSeq=sequence;native.doorFromPass=true;
            for(unsigned phase=1;phase<multiplier;++phase){
                struct Capture {ComPtr<ID3D11Texture2D> layer;unsigned calls=0;} captured;
                const auto sink=+[](void* cookie,const UiLayerFgPlanes& planes) noexcept {
                    auto& capture=*static_cast<Capture*>(cookie);capture.layer=planes.layer;++capture.calls;return true;};
                const uint32_t region[4]={0,0,kDoorW,kDoorH};const float uv[4]={0,0,1,1};UiLayerFgInfo info;
                const bool ok=uiLayerFgCapturePhaseTo(rig.ctx.Get(),sequence,eye,rig.frame[eye].tex.Get(),region,uv,phase,pairSource,sink,&captured,&info);
                phaseCheck(ok && captured.calls==1 && captured.layer,"stencil phase publishes complete original operator planes");
                if(captured.layer){if(hasStencil)++phasePairs;else ++depthOnlyPairs;compare(captured.layer.Get(),phase);}
            }
            // A single unsupported stencil mutation still poisons the source;
            // admitting the observed read-only case is never a global bypass.
            for(unsigned bad=0;hasStencil && bad<4;++bad){
                auto unsupported=contract;
                if(bad==0)unsupported.StencilWriteMask=0x80;
                if(bad==1)unsupported.FrontFace.StencilPassOp=D3D11_STENCIL_OP_REPLACE;
                if(bad==2)unsupported.BackFace.StencilFunc=D3D11_COMPARISON_NOT_EQUAL;
                if(bad==3)unsupported.FrontFace.StencilFunc=D3D11_COMPARISON_NOT_EQUAL;
                ComPtr<ID3D11DepthStencilState> badState;
                phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilState(&unsupported,&badState)),"unsupported stencil mutation state");
                rig.ctx->OMSetDepthStencilState(badState.Get(),0);
                const auto beforeBad=take(rig.ctx.Get());const auto badIssues=replayIssues;
                g_draw.seq=nextSequence++;sourcePair(multiplier,g_draw.seq);stageFixtureWorldCamera(eye);
                uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
                phaseCheck(g_nativeHudPhases[eye].failure && replayIssues==badIssues && same(beforeBad,take(rig.ctx.Get())),
                           "unsupported stencil writes, ops or face comparisons still refuse without replay");++refused;
            }
        }
    }
    unsigned cachedVariants=0;for(const auto& program:g_nativeHudPrograms)
        if(program.vsHash==vh && program.psHash==ph)++cachedVariants;
    phaseCheck(cachedVariants==2,"same original material owns separate nonstencil and stencil shader variants");
    phaseCheck(phasePairs==6 && depthOnlyPairs==6 && d24Rejected==4 && refused==16 && passed && masked && depthRejected && wrongCoordinate>10,
               "D32/D32S8 cover stereo 2x/3x and source coordinates; D24 refuses without replay");
    phaseCheck(geometryProviderCalls==firstSynthetic,"stencil proof never invokes synthetic geometry verdict");
    std::printf("native HUD stencil WARP: phase_pairs=%u depth_only_pairs=%u d24_rejected=%u pixels=%u visible=%u masked=%u depth_rejected=%u coordinate_controls=%u refused=%u checks=%u failures=%u\n",
        phasePairs,depthOnlyPairs,d24Rejected,compared,passed,masked,depthRejected,wrongCoordinate,refused,g_checks-firstCheck,g_fails-firstFailure);
    rig.dsv=priorDsv;uiLayerSetNativeHudGeometryProvider(priorProvider);native_hud_camera::pairProvider.store(priorCamera);
    g_nativeHudTestVs=priorVs;g_nativeHudTestPs=priorPs;g_nativeHudTestOriginalProjection=priorRecipe;g_nativeOnFootActive.store(priorFoot);
}
} // namespace
