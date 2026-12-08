#pragma once
// Real D3D constant bindings and copies; no supplied geometry-provider verdict.
inline void nativeHudProjectionCases(ID3D11Device* device,ID3D11DeviceContext* context) {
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
    phaseCheck(!measure(changed,measured),"nonrigid camera rows refuse");
    changed=scene;changed.clip[3]=.1f;
    phaseCheck(!measure(changed,measured),"different homogeneous denominator refuses");
    changed=scene;changed.clip[13]=2.f;
    phaseCheck(!measure(changed,measured),"unaccounted scene projection translation refuses");

    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
    context->QueryInterface(IID_PPV_ARGS(&context1));
    const UINT first=context1?16u:0u;
    std::array<float,2048> sceneBytes{};
    std::array<float,256> drawBytes{};
    std::memcpy(sceneBytes.data()+4*(first+233),scene.view,sizeof(scene.view));
    std::memcpy(sceneBytes.data()+4*(first+270),scene.clip,sizeof(scene.clip));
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
        std::memcpy(otherCameraBytes.data()+4*(first+233),rotatedView,sizeof(rotatedView));
        std::memcpy(otherCameraBytes.data()+4*(first+270),rotatedClip,sizeof(rotatedClip));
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
    sceneBytes[4*(first+270)]=1.25f;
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
