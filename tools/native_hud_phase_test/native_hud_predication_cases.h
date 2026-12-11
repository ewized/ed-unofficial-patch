#pragma once

// Use an issued occlusion predicate and verify its effect on real color writes
// before exercising both production phase replays.
BOOL proveNativeHudPredicate(Rig& rig, ID3D11Predicate* predicate, UINT vertices) {
    auto* ctx = rig.ctx.Get();
    const float black[4] = {};
    auto readDraw = [&](ID3D11Predicate* bound, BOOL value) {
        ctx->ClearRenderTargetView(rig.eye[0].rtv.Get(), black);
        ctx->SetPredication(bound, value);
        ctx->Draw(vertices, 0);
        ctx->SetPredication(nullptr, FALSE);
        const auto color = pixels(rig, rig.eye[0].tex.Get());
        return std::any_of(color.begin(), color.end(), [](uint32_t pixel) { return (pixel & 0x00ffffffu) != 0; });
    };
    const bool unboundWrites = readDraw(nullptr, FALSE);
    const bool falseWrites = readDraw(predicate, FALSE);
    const bool trueWrites = readDraw(predicate, TRUE);
    if (!unboundWrites || falseWrites == trueWrites)
        throw std::runtime_error("WARP predicate must suppress exactly one polarity of a draw with visible output");
    return falseWrites ? TRUE : FALSE;
}

void nativeHudPredicationCases(Rig& rig) {
    using namespace edvr;
    const auto firstCheck = g_checks, firstFailure = g_fails;
    auto* ctx = rig.ctx.Get();
    const D3D11_QUERY_DESC desc{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    ComPtr<ID3D11Predicate> predicate;
    if (FAILED(rig.dev->CreatePredicate(&desc, &predicate)))
        throw std::runtime_error("WARP occlusion predicate creation");
    ctx->Begin(predicate.Get());
    ctx->End(predicate.Get());
    ctx->Flush();
    BOOL occluded = TRUE;
    HRESULT result = S_FALSE;
    const auto deadline = GetTickCount64() + 2000;
    do {
        result = ctx->GetData(predicate.Get(), &occluded, sizeof(occluded), D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (result == S_FALSE) Sleep(1);
    } while (result == S_FALSE && GetTickCount64() < deadline);
    if (result != S_OK || occluded)
        throw std::runtime_error("empty WARP occlusion predicate must resolve to zero visible samples");

    constexpr unsigned eye = 0;
    auto& native = g_eye[eye];
    auto& phases = g_nativeHudPhases[eye];
    g_stubs.jx = g_stubs.jy = 0;
    g_stubs.jitterOk = true;
    g_stubs.journalOnFoot = false;
    uiLayerSetNativeHudGeometryProvider(&geometryProvider);
    native_hud_phase::sourceProvider.store(&phaseProvider);
    native_hud_phase::enabled.store(true);

    const auto position = compileCode("float4 main(float4 p:POSITION):SV_Position{return p;}", "vs_5_0");
    const auto material = compileCode("float4 main(float4 p:SV_Position):SV_Target{"
        "return float4(.25,.5,.75,1)*(p.x<32?1:.5);}", "ps_5_0");
    const auto fullscreen = compileCode("struct O{float4 p:SV_Position;float2 uv:TEXCOORD;};"
        "O main(uint id:SV_VertexID){O o;o.uv=float2((id<<1)&2,id&2);"
        "o.p=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);return o;}", "vs_5_0");
    const auto tone = compileCode("Texture2D<float4> H:register(t0);SamplerState S:register(s0);"
        "float4 main(float4 p:SV_Position,float2 uv:TEXCOORD):SV_Target{"
        "float3 h=H.Sample(S,uv).rgb;return float4(h/(1+h),1);}", "ps_5_0");
    g_nativeHudTestVs = remember('v', position);
    g_nativeHudTestPs = remember('p', material);
    ComPtr<ID3D11VertexShader> geometryVs, toneVs;
    ComPtr<ID3D11PixelShader> geometryPs, tonePs;
    ComPtr<ID3D11InputLayout> layout;
    const D3D11_INPUT_ELEMENT_DESC element{"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    if (FAILED(rig.dev->CreateVertexShader(position.data(), position.size(), nullptr, &geometryVs)) ||
        FAILED(rig.dev->CreatePixelShader(material.data(), material.size(), nullptr, &geometryPs)) ||
        FAILED(rig.dev->CreateInputLayout(&element, 1, position.data(), position.size(), &layout)) ||
        FAILED(rig.dev->CreateVertexShader(fullscreen.data(), fullscreen.size(), nullptr, &toneVs)) ||
        FAILED(rig.dev->CreatePixelShader(tone.data(), tone.size(), nullptr, &tonePs)))
        throw std::runtime_error("WARP predication shaders or layout");
    const V points[] = {{-.32,-.25,-1.1}, {-.32,.25,-1.1}, {.32,.25,-1.1},
        {-.32,-.25,-1.1}, {.32,.25,-1.1}, {.32,-.25,-1.1}};
    std::array<std::array<float,4>,6> vertices{};
    sourcePair(2, 2200);
    for (unsigned i = 0; i < vertices.size(); ++i) vertices[i] = projectB(eye, points[i], .25);
    const D3D11_BUFFER_DESC bufferDesc{UINT(sizeof(vertices)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER};
    const D3D11_SUBRESOURCE_DATA vertexData{vertices.data(), 0, 0};
    ComPtr<ID3D11Buffer> vertex;
    if (FAILED(rig.dev->CreateBuffer(&bufferDesc, &vertexData, &vertex)))
        throw std::runtime_error("WARP predication vertices");

    const auto checkGameState = [&](const Snap& before, BOOL value, const char* message) {
        ComPtr<ID3D11Predicate> bound;
        BOOL boundValue = !value;
        ctx->GetPredication(&bound, &boundValue);
        phaseCheck(bound.Get() == predicate.Get() && boundValue == value && same(before, take(ctx)) &&
            !detail::g_uiLayerIssueBlocked, message);
    };
    for (bool predicated : {false, true}) {
        const uint64_t sequence = 2200 + unsigned(predicated);
        sourcePair(2, sequence);
        g_stubs.seq = sequence;
        doorFrame(rig, sequence - 1);
        bindGame(rig, eye, rig.premul.Get());
        const D3D11_RECT full{0, 0, LONG(kEyeW), LONG(kEyeH)};
        ctx->RSSetScissorRects(1, &full);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(layout.Get());
        const UINT stride = 16, offset = 0;
        ctx->IASetVertexBuffers(0, 1, vertex.GetAddressOf(), &stride, &offset);
        ctx->VSSetShader(geometryVs.Get(), nullptr, 0);
        ctx->PSSetShader(geometryPs.Get(), nullptr, 0);
        auto& vs = detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];
        auto& ps = detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)];
        vs.ptr = geometryVs.Get(); vs.hash = g_nativeHudTestVs; ++vs.gen;
        ps.ptr = geometryPs.Get(); ps.hash = g_nativeHudTestPs; ++ps.gen;

        const BOOL value = predicated ? proveNativeHudPredicate(rig, predicate.Get(), 6) : FALSE;
        ctx->SetPredication(predicated ? predicate.Get() : nullptr, value);
        if (!uiLayerDecide(ctx, int(UiLayerFamily::kPanel), true, false) || !uiLayerBegin(ctx))
            throw std::runtime_error("WARP predication geometry must reach ordinary native admission");
        ctx->Draw(6, 0);
        uiLayerEnd(ctx);
        const auto before = take(ctx);
        const auto issues = replayIssues, providers = geometryProviderCalls, nativeDraws = native.draws;
        uiLayerNativeHudPhases(ctx, issue, ctx, fixtureArguments);
        if (predicated) {
            std::printf("suppressed geometry: predicate_value=%d replays=%u phase_draws=%u refusal=%u\n",
                value, replayIssues - issues, phases.eyes[0].draws, phases.failure);
            phaseCheck(phases.failure && replayIssues == issues && geometryProviderCalls == providers &&
                !phases.eyes[0].draws && !phases.eyes[0].seq,
                "suppressed geometry refuses the source before provider, replay or phase draw count");
            phaseCheck(native.draws == nativeDraws, "predicated geometry preserves the ordinary native draw count");
            checkGameState(before, value, "predicated geometry preserves native pipeline, predicate and value");
        } else {
            phaseCheck(!phases.failure && replayIssues == issues + 1 && phases.eyes[0].draws == 1 &&
                phases.eyes[0].seq == sequence, "unpredicated geometry issues and counts the same eligible phase draw");
        }
        ctx->SetPredication(nullptr, FALSE);
    }
    for (bool predicated : {false, true}) {
        const uint64_t sequence = 2210 + unsigned(predicated);
        sourcePair(2, sequence);
        g_stubs.seq = sequence;
        native_hud_phase::Source selected;
        if (!nativeHudFrame(eye, sequence, selected)) throw std::runtime_error("WARP predication tone source");
        native.door.fullW = kDoorW; native.door.fullH = kDoorH;
        auto& phase = phases.eyes[0];
        const auto seedHdr = [&] {
            auto& layer = g_eye[eye];
            layer.door.fullW = kDoorW; layer.door.fullH = kDoorH;
            if (!ensureLayerFor(ctx, eye) || !ensureHdrLayerFor(ctx, eye))
                throw std::runtime_error("WARP predication HDR layer");
            const float light[4] = {.25f, .5f, .75f, .5f};
            ctx->ClearRenderTargetView(layer.hdrRtv.Get(), light);
            layer.hdrSeq = sequence; layer.hdrDraws = 1;
            layer.seq = layer.hdrToneSeq = 0; layer.draws = layer.wDraws = 0;
        };
        std::swap(native, phase);
        seedHdr();
        std::swap(native, phase);
        seedHdr();
        bindGame(rig, eye);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(toneVs.Get(), nullptr, 0);
        ctx->PSSetShader(tonePs.Get(), nullptr, 0);
        auto* input = native.hdrSrv.Get();
        ctx->PSSetShaderResources(0, 1, &input);
        auto& sr = detail::g_bindingSlots[static_cast<size_t>(BindSlot::PsSrv0)];
        sr.ptr = input; ++sr.gen;
        const BOOL value = predicated ? proveNativeHudPredicate(rig, predicate.Get(), 3) : FALSE;
        ctx->SetPredication(predicated ? predicate.Get() : nullptr, value);
        crispArm(eye, sequence, 0, rig.eye[eye].tex.Get(), native.hdrTex.Get(), 11, 12);
        const auto pending = g_crispPending;
        const auto before = take(ctx);
        const auto nativeTone = native.hdrToneSeq;
        struct ToneDraw { ID3D11DeviceContext* context; unsigned issues = 0; } draw{ctx};
        uiLayerNativeHudTonePhases(ctx, +[](void* cookie) {
            auto& call = *static_cast<ToneDraw*>(cookie);
            ++call.issues;
            call.context->Draw(3, 0);
        }, &draw);
        if (predicated) {
            std::printf("suppressed tone: predicate_value=%d replays=%u phase_draws=%u tone_seq=%llu refusal=%u\n",
                value, draw.issues, phase.draws, static_cast<unsigned long long>(phase.hdrToneSeq), phases.failure);
            phaseCheck(phases.failure && !draw.issues && !phase.hdrToneSeq && !phase.draws,
                "suppressed tone refuses the source before replay or phase publication");
            phaseCheck(std::memcmp(&pending, &g_crispPending, sizeof(pending)) == 0 &&
                detail::g_uiLayerCrispPending && native.hdrToneSeq == nativeTone,
                "predicated phase tone preserves ordinary native tone pending and publication");
            checkGameState(before, value, "predicated tone preserves native pipeline, predicate and value");
        } else {
            phaseCheck(!phases.failure && draw.issues && phase.hdrToneSeq == sequence && phase.draws == 1,
                "unpredicated tone issues and publishes the same eligible phase draw");
        }
        ctx->SetPredication(nullptr, FALSE);
    }
    std::printf("native HUD phase predication WARP: checks=%u failures=%u hardware=0\n",
        g_checks - firstCheck, g_fails - firstFailure);
}
