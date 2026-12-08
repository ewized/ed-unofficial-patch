// Included inside the GPU fixture namespace. These cases drive the production
// publisher and transport with synthetic, fenced world-only backend outputs.
Pixel phaseHud(unsigned phase, unsigned eye, unsigned x, unsigned y, bool mult) {
    const unsigned left = 7 + phase * 23 + eye * 5;
    if (x < left || x >= left + 19 || y < 3 + eye * 5 || y >= 40) return emptyLayer;
    switch ((y / 6) % 5) {
    case 0: return Pixel{static_cast<unsigned char>(45 + phase * 25), 8, 3, 96}; // opacity
    case 1: return Pixel{8, static_cast<unsigned char>(35 + eye * 20), 12, 255}; // additive
    case 2: return emptyLayer; // colored multiply only
    case 3: return emptyLayer; // neutral
    default:
        // Coverage and colored multiply meet inside one output footprint.
        return x % 3 == 0 && mult ? Pixel{0, 0, 0, 255} : Pixel{18, 7, 4, 64};
    }
}
Pixel phaseMultiply(unsigned phase, unsigned eye, unsigned x, unsigned y) {
    const unsigned left = 7 + phase * 23 + eye * 5;
    if (x < left || x >= left + 19 || y < 3 + eye * 5 || y >= 40 || (y / 6) % 5 == 3)
        return emptyMultiply;
    if ((y / 6) % 5 == 2) return Pixel{64, static_cast<unsigned char>(128 + eye * 32), 224, 255};
    if ((y / 6) % 5 == 4) return x % 3 == 0 ? Pixel{32, 210, 96, 255} : emptyMultiply;
    return emptyMultiply;
}

void checkNativeHudPhases(Runtime& runtime, FrameGenerationInterop& interop, FrameGenerationOutput& output,
    Shared (&generated)[2][5], ID3D12CommandQueue* backendQueue, ID3D12Fence* backendFence,
    ID3D11Device1* consumer1, ID3D11Device5* consumer5, ID3D11DeviceContext4* consumerContext,
    ID3D11Fence* retired, HANDLE retiredHandle, std::vector<ComPtr<IUnknown>>& keepAlive) {
    constexpr FrameGenerationPlane hudRoles[][2] = {
        {FrameGenerationPlane::UiColorTransmittance, FrameGenerationPlane::UiMultiply},
        {FrameGenerationPlane::UiPhase1ColorTransmittance, FrameGenerationPlane::UiPhase1Multiply},
        {FrameGenerationPlane::UiPhase2ColorTransmittance, FrameGenerationPlane::UiPhase2Multiply}};
    uint64_t sequence = 1000, allocation = 0;
    // Missing each optional role, including each eye, must fail before output
    // work. Neutral captures remain mandatory when metadata marks HUD empty.
    for (unsigned scenario = 0; scenario < 23; ++scenario, ++sequence) {
        const bool missing = scenario < 9;
        const bool wrongExtent = scenario == 9;
        const unsigned multiplier = missing || wrongExtent || scenario == 21 || scenario == 22 ? 3u :
            (scenario % 2 ? 3u : 2u);
        const bool blank = scenario == 0 || scenario == 14 || scenario == 15 || scenario == 16 || scenario == 17;
        const bool empty = scenario == 0 || scenario == 16 || scenario == 17;
        const bool useMult = !blank && scenario != 12 && scenario != 13;
        const bool nativeOnly = scenario == 20;
        admission = scenario == 18 || scenario == 19 ? FrameGenerationNgxCompletion::Suppressed :
            scenario == 22 ? FrameGenerationNgxCompletion::Stale : FrameGenerationNgxCompletion::Ready;
        FrameGenerationOutputUi ui[2];
        for (auto& eye : ui) { eye.useMult = useMult; eye.empty = empty; }
        FrameGenerationOutputSource source;
        check(!source.nativeHudComposite, "native HUD composition is opt-in; default preserves legacy behavior");
        source.previous = metadata(sequence - 1); source.current = metadata(sequence);
        source.historyGeneration = 1; source.multiplier = multiplier; source.nativeHudComposite = true;
        Gate producerGate; Handle producerGateHandle; ComPtr<ID3D11Fence> producerGate11;
        ComPtr<ID3D11Device5> producer5; ComPtr<ID3D11DeviceContext4> producer4;
        if (scenario == 10) {
            hr(runtime.producer.As(&producer5), "native HUD producer fence interface");
            hr(runtime.producerContext.As(&producer4), "native HUD producer context interface");
            hr(producer5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&producerGate11)), "native HUD producer gate");
            hr(producerGate11->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &producerGateHandle.value), "native HUD producer gate handle");
            hr(interop.device12()->OpenSharedHandle(producerGateHandle.value, IID_PPV_ARGS(&producerGate.fence)), "native HUD producer gate import");
            hr(producer4->Wait(producerGate11.Get(), 1), "block native phase producer copies independently of ready world");
        }
        check(interop.begin(runtime.producerContext.Get(), sequence, 1), "begin native phase UI transaction");
        unsigned mask[2] = {frameGenerationRequiredPlanes, frameGenerationRequiredPlanes};
        for (unsigned eye = 0; eye < 2; ++eye) {
            std::vector<Pixel> colors(width * height);
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
                colors[y * width + x] = world(0, eye, x, y);
            std::vector<float> depth(width * height, .5f);
            std::vector<uint32_t> motion(width * height);
            const ComPtr<ID3D11Texture2D> core[] = {
                image(runtime.producer.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, colors.data(), width * sizeof(Pixel)),
                image(runtime.producer.Get(), DXGI_FORMAT_R32_FLOAT, depth.data(), width * sizeof(float)),
                image(runtime.producer.Get(), DXGI_FORMAT_R16G16_FLOAT, motion.data(), width * sizeof(uint32_t))};
            for (unsigned role = 0; role < 3; ++role) {
                check(interop.capture(runtime.producerContext.Get(), sequence, 1, eye, FrameGenerationPlane(role),
                    core[role].Get(), sequence * 100 + role + 1), "capture native HUD world and guides");
                keepAlive.emplace_back(core[role].Get());
            }
            for (unsigned phase = 0; phase < multiplier; ++phase) for (unsigned op = 0; op < 2; ++op) {
                if (missing && phase && (scenario == 0 ||
                    (eye == (scenario - 1) / 4 && (phase - 1) * 2 + op == (scenario - 1) % 4))) continue;
                const bool atHudExtent = !empty && (op == 0 || useMult);
                unsigned w = atHudExtent ? supersampledWidth : width;
                unsigned h = atHudExtent ? supersampledHeight : height;
                if (wrongExtent && eye == 1 && phase == 2 && op == 0) { w = width; h = height; }
                std::vector<Pixel> pixels(w * h);
                for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x)
                    pixels[y * w + x] = blank || (scenario == 12 && phase == 0) ? (op ? emptyMultiply : emptyLayer) : op ?
                        (useMult ? phaseMultiply(phase, eye, x, y) : emptyMultiply) : phaseHud(phase, eye, x, y, useMult);
                const auto texture = image(runtime.producer.Get(), DXGI_FORMAT_R8G8B8A8_UNORM,
                    pixels.data(), w * sizeof(Pixel), false, w, h);
                const auto role = hudRoles[phase][op];
                check(interop.capture(runtime.producerContext.Get(), sequence, 1, eye, role, texture.Get(),
                    sequence * 100 + eye * 10 + unsigned(role) + 1), "capture explicit native phase UI operator");
                mask[eye] |= frameGenerationPlaneBit(role);
                check(!interop.capture(runtime.producerContext.Get(), sequence, 1, eye, role, texture.Get(), 1),
                    "native phase capture cannot overwrite its immutable snapshot");
                // Mutate the original source after capture to expose aliasing.
                std::fill(pixels.begin(), pixels.end(), Pixel{255, 0, 255, 0});
                runtime.producerContext->UpdateSubresource(texture.Get(), 0, nullptr, pixels.data(), w * sizeof(Pixel), 0);
                keepAlive.emplace_back(texture.Get());
            }
        }
        if (mask[0] != mask[1]) {
            check(!interop.publish(runtime.producerContext.Get(), sequence, 1, frameGenerationNativeHudPlanes(multiplier)),
                "one missing phase operator in either eye cannot publish the native transport mask");
            check(interop.abort(runtime.producerContext.Get(), sequence, 1), "abort partial native phase pair behind producer fence");
            const auto abortStart = GetTickCount64();
            while (!interop.retired() && GetTickCount64() - abortStart < 3000) Sleep(1);
            check(interop.retired(), "partial phase abort releases only after actual producer retirement");
            continue;
        }
        auto captured = interop.publish(runtime.producerContext.Get(), sequence, 1, mask[0]);
        check(bool(captured), "publish exact native phase capture mask");
        if (!producerGate.fence)
            hr(backendQueue->Wait(captured->producerFence(), captured->producerValue()), "world-only backend waits complete phase capture");
        hr(backendQueue->Signal(backendFence, sequence), "fenced synthetic world-only backend");
        const auto start = GetTickCount64();
        while (backendFence->GetCompletedValue() < sequence && GetTickCount64() - start < 3000) Sleep(1);
        check(backendFence->GetCompletedValue() == sequence, "native HUD synthetic backend completes");
        FrameGenerationNgxTicket backend;
        backend.sequence = sequence; backend.generatedCount = multiplier - 1; backend.evaluationSucceeded = true;
        backend.completionFence = backendFence; backend.completionValue = sequence;
        auto owner = std::make_shared<SyntheticOwner>(); owner->fence = backendFence;
        for (unsigned eye = 0; eye < 2; ++eye) for (unsigned p = 0; p < multiplier - 1; ++p) {
            backend.generated[eye][p] = generated[eye][p].privateResource.Get();
            owner->resources[eye][p] = generated[eye][p].privateResource;
        }
        backend.lease = std::shared_ptr<FrameGenerationNgxLease>(owner, reinterpret_cast<FrameGenerationNgxLease*>(owner.get()));
        const auto reject = [&](const FrameGenerationNgxTicket& candidate, const FrameGenerationOutputSource& candidateSource,
                                FrameGenerationOutputFailure reason, const char* label) {
            const auto before = output.status();
            const auto pins = captured.use_count(), backendPins = backend.lease.use_count();
            const auto ticket = output.submit(captured, candidate, ui, candidateSource);
            check(!ticket.accepted && !ticket.unsafe && !ticket.lease && !ticket.finalFence &&
                output.status().failure == reason && !output.status().failed &&
                output.status().submitted == before.submitted && captured.use_count() == pins &&
                backend.lease.use_count() == backendPins, label);
        };
        if (missing || wrongExtent) {
            reject(backend, source, FrameGenerationOutputFailure::InvalidResource,
                "missing native phase planes or mismatched phase extent must reject before GPU publication");
            check(captured->cancel(), "rejected native phase source has no output GPU use");
            std::printf("nativeHUD scenario=%u missing=%u wrongExtent=%u rejection PASS\n", scenario, missing ? 1u : 0u, wrongExtent ? 1u : 0u);
            continue;
        }
        auto pending = backend; ++pending.completionValue;
        reject(pending, source, FrameGenerationOutputFailure::Pending, "native HUD cannot outrun backend completion fence");
        auto hudBearing = backend; hudBearing.uiRecomposed = true;
        reject(hudBearing, source, FrameGenerationOutputFailure::InvalidMetadata, "native HUD refuses already recomposed backend pixels");
        auto unsupported = source; unsupported.multiplier = 4;
        reject(backend, unsupported, FrameGenerationOutputFailure::InvalidMetadata, "native HUD multiplier above 3 fails metadata without clamping");
        auto stale = source; ++stale.historyGeneration;
        reject(backend, stale, FrameGenerationOutputFailure::InvalidMetadata, "native HUD rejects stale source history");
        auto projected = source; projected.independentUiProjection = true;
        reject(backend, projected, FrameGenerationOutputFailure::InvalidMetadata, "native composite cannot also export independent UI projection");
        const auto preparationCount = output.status().recompositionSubmitted;
        check(!output.prepareRecomposition(captured, ui, source).accepted &&
            output.status().failure == FrameGenerationOutputFailure::InvalidMetadata &&
            output.status().recompositionSubmitted == preparationCount,
            "native HUD uses world-only NGX and cannot prepare HUD-bearing NGX inputs");
        if (scenario == 22) {
            reject(backend, source, FrameGenerationOutputFailure::Stale, "native HUD rejects late backend admission");
            check(captured->cancel(), "stale completed backend has no publication read"); continue;
        }
        if (scenario == 21) {
            source.multiplier = 6;
            reject(backend, source, FrameGenerationOutputFailure::InvalidMetadata, "6x native HUD remains outside bounded contract");
            check(captured->cancel(), "unsupported multiplier has no publication read"); continue;
        }
        auto ticket = output.submit(captured, backend, ui, source, nativeOnly);
        check(ticket.accepted && !ticket.unsafe, "actual native HUD postcomposition submits fenced work");
        check(captured->retire(ticket.finalFence, ticket.finalValue), "all captured phase UI retires behind final composite fence");
        EdvrFgBatch batch{sizeof(EdvrFgBatch), EDVR_FG_BATCH_VERSION_5};
        auto notReady = ticket; ++notReady.finalValue;
        check(notReady.acquireBatch(&batch) == S_FALSE && !batch.token && !batch.phaseMask,
            "native phase handles remain hidden behind final publication fence");
        notReady = {};
        if (producerGate.fence) {
            Sleep(20);
            check(captured->producerFence()->GetCompletedValue() < captured->producerValue() &&
                ticket.exportStatus() == S_FALSE && ticket.acquireBatch(&batch) == S_FALSE && !batch.token,
                "ready generated world cannot bypass native phase producer fence");
            hr(producerGate.fence->Signal(1), "release native phase producer copies");
        }
        const auto readyStart = GetTickCount64();
        while (ticket.exportStatus() == S_FALSE && GetTickCount64() - readyStart < 3000) Sleep(1);
        check(ticket.acquireBatch(&batch) == S_OK && batch.token, "export actual completed native phase images");
        const unsigned phases = nativeOnly || admission == FrameGenerationNgxCompletion::Suppressed ? 1 : multiplier;
        check(batch.uiFlags == 0 && !batch.uiTextures[0] && !batch.uiTextures[1] &&
            !batch.nativeWorldTextures[0] && !batch.nativeWorldTextures[1],
            "native HUD exports only one composed image per phase without auxiliary HUD/world handles");
        check(batch.phaseMask == edvrFgFullPhaseMask(phases) && batch.generatedCount == phases - 1 &&
            ticket.generatedCount == phases - 1, "native phase readiness matches actual 2x/3x output and suppression");
        if (allocation) check(batch.allocationId == allocation || (scenario == 11 && batch.allocationId > allocation),
            "bounded slot reuse preserves identity; first 3x allocation may add phase 2 once");
        allocation = batch.allocationId;
        check(allocation != 0 && !std::memcmp(batch.currentViews, source.current.views, sizeof(batch.currentViews)),
            "native phase composition preserves current stereo view metadata and allocation identity");
        for (unsigned p = phases; p < EDVR_FG_MAX_PHASES; ++p)
            check(!batch.textures[p][0] && !batch.textures[p][1], "unsubmitted native phase handles stay blank across reused slots");
        check(!output.submit(captured, backend, ui, source).accepted &&
            output.status().failure == FrameGenerationOutputFailure::InvalidMetadata,
            "same native sequence cannot publish a reused allocation twice");
        ComPtr<ID3D11Fence> ready;
        hr(consumer5->OpenSharedFence(batch.readyFence, IID_PPV_ARGS(&ready)), "native HUD ready fence import");
        Gate gate; Handle gateHandle; ComPtr<ID3D11Fence> gate11;
        hr(interop.device12()->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&gate.fence)), "native HUD consumer gate");
        hr(interop.device12()->CreateSharedHandle(gate.fence.Get(), nullptr, GENERIC_ALL, nullptr, &gateHandle.value), "native HUD gate handle");
        hr(consumer5->OpenSharedFence(gateHandle.value, IID_PPV_ARGS(&gate11)), "native HUD gate import");
        hr(consumerContext->Wait(gate11.Get(), 1), "hold all native phase consumer reads");
        hr(consumerContext->Wait(ready.Get(), batch.readyValue), "native phase consumer waits final fence");
        std::vector<std::array<ComPtr<ID3D11Texture2D>, 2>> staging(phases);
        for (unsigned p = 0; p < phases; ++p) for (unsigned eye = 0; eye < 2; ++eye) {
            ComPtr<ID3D11Texture2D> imported;
            hr(consumer1->OpenSharedResource1(batch.textures[p][eye], IID_PPV_ARGS(&imported)), "native composed phase import");
            D3D11_TEXTURE2D_DESC desc{}; imported->GetDesc(&desc);
            check(desc.Width == width && desc.Height == height && desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM,
                "native composed phase remains full-eye stored UNORM");
            desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            hr(runtime.consumer->CreateTexture2D(&desc, nullptr, &staging[p][eye]), "native phase staging");
            consumerContext->CopyResource(staging[p][eye].Get(), imported.Get());
            keepAlive.emplace_back(imported.Get()); keepAlive.emplace_back(staging[p][eye].Get());
        }
        hr(consumerContext->Signal(retired, sequence), "native HUD consumer fence covers every stereo phase"); consumerContext->Flush();
        hr(frameGenerationOutputRetire(batch.token, retiredHandle, sequence), "native HUD attaches actual consumer retirement");
        frameGenerationOutputRelease(batch.token); batch.token = nullptr; ticket = {}; captured.reset();
        check(!output.drain(0), "native HUD output cannot reuse before all phase consumer reads finish");
        hr(gate.fence->Signal(1), "release native phase consumer reads");
        check(wait(retired, sequence), "native phase consumer retirement completes");
        unsigned jointEdge = 0;
        for (unsigned p = 0; p < phases; ++p) for (unsigned eye = 0; eye < 2; ++eye) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            HRESULT result = DXGI_ERROR_WAS_STILL_DRAWING; const auto mapStart = GetTickCount64();
            do {
                result = consumerContext->Map(staging[p][eye].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
                if (result != DXGI_ERROR_WAS_STILL_DRAWING) break;
                Sleep(1);
            } while (GetTickCount64() - mapStart < 3000);
            hr(result, "bounded native phase pixel readback");
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
                const auto scene = world(p, eye, x, y);
                const auto layerSample = [&](unsigned sx, unsigned sy) {
                    return blank || (scenario == 12 && p == 0) ? emptyLayer : phaseHud(p, eye, sx, sy, useMult);
                };
                const auto multSample = [&](unsigned sx, unsigned sy) { return useMult ? phaseMultiply(p, eye, sx, sy) : emptyMultiply; };
                const auto light = filterHud(x, y, !empty, layerSample);
                const auto attenuation = filterAttenuation(x, y, !empty, layerSample, multSample);
                const auto means = filterHud(x, y, !empty, multSample);
                const auto* actual = static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch + x * sizeof(Pixel);
                for (unsigned c = 0; c < 3; ++c) {
                    const auto expected = std::lround(std::clamp(light[c] + scene[c] * attenuation[c] / 255.f, 0.f, 255.f));
                    if (std::abs(int(actual[c]) - int(expected)) > 1)
                        std::printf("nativeHUD mismatch scenario=%u M=%u phase=%u eye=%u x=%u y=%u c=%u actual=%u expected=%ld\n",
                            scenario, multiplier, p, eye, x, y, c, unsigned(actual[c]), expected);
                    check(std::abs(int(actual[c]) - int(expected)) <= 1,
                        "actual publisher uses native phase p light plus generated world times joint T*M, within one UNORM byte");
                    if (std::abs(attenuation[c] - light[3] * means[c] / 255.f) > 2) ++jointEdge;
                }
                check(actual[3] == scene[3], "native phase UI preserves corresponding world alpha exactly");
            }
            consumerContext->Unmap(staging[p][eye].Get(), 0);
        }
        check(!useMult || jointEdge != 0, "colored joint coverage/multiply edge discriminates product of separate filtered means");
        check(output.collect() && output.drain(0), "native phase inputs and output allocation retire behind all fence proofs");
        std::printf("nativeHUD scenario=%u M=%u phases=%u eyes=2 useMult=%u blank=%u empty=%u jointEdge=%u allocation=%llu PASS\n",
            scenario, multiplier, phases, useMult ? 1u : 0u, blank ? 1u : 0u, empty ? 1u : 0u, jointEdge,
            static_cast<unsigned long long>(allocation));
    }
    admission = FrameGenerationNgxCompletion::Ready;
}
