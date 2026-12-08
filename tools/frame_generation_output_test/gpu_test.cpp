// Explicit standalone GPU correctness fixture for the REAL output publisher,
// exact production HUD shader, shared import and retirement callbacks. NGX
// admission alone is link-time substituted: phase inputs are synthetic, named
// as such in the receipt, and this rig never claims an NGX evaluation or XR flight.
#include "../../src/d3d11/frame_generation_output.h"
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace edvr;
using Microsoft::WRL::ComPtr;
namespace {
FrameGenerationNgxCompletion admission = FrameGenerationNgxCompletion::Ready;
unsigned checks = 0;
constexpr unsigned width = 64, height = 32;
constexpr unsigned supersampledWidth = width * 3 / 2, supersampledHeight = height * 3 / 2;
constexpr unsigned hudEdge = width / 4, supersampledHudEdge = hudEdge * 3 / 2 + 1;
void check(bool value, const char* label) {
    ++checks;
    if (!value) throw std::runtime_error(label);
}
void hr(HRESULT value, const char* label) {
    if (FAILED(value)) std::printf("HRESULT %s=0x%08lx\n", label, static_cast<unsigned long>(value));
    check(SUCCEEDED(value), label);
}
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { if (value) CloseHandle(value); }
};
HMODULE systemModule(const wchar_t* leaf) {
    wchar_t path[32768]{};
    const UINT length = GetSystemDirectoryW(path, 32768);
    check(length && length < 32000 && !wcscat_s(path, L"\\") && !wcscat_s(path, leaf), "System32 path");
    HMODULE module = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    wchar_t actual[32768]{};
    const DWORD count = module ? GetModuleFileNameW(module, actual, 32768) : 0;
    check(count && count < 32768 && !_wcsicmp(path, actual), "verified System32 graphics module");
    return module;
}
struct Runtime {
    using Factory = HRESULT (WINAPI*)(REFIID, void**);
    using Create = HRESULT (WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    Create create = nullptr;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D11Device> producer, consumer;
    ComPtr<ID3D11DeviceContext> producerContext, consumerContext;
    Runtime() {
        auto factory = reinterpret_cast<Factory>(GetProcAddress(systemModule(L"dxgi.dll"), "CreateDXGIFactory1"));
        create = reinterpret_cast<Create>(GetProcAddress(systemModule(L"d3d11.dll"), "D3D11CreateDevice"));
        check(factory && create, "System32 entry points");
        ComPtr<IDXGIFactory1> dxgi; hr(factory(IID_PPV_ARGS(&dxgi)), "DXGI factory");
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> candidate;
            const auto result = dxgi->EnumAdapters1(i, &candidate);
            if (result == DXGI_ERROR_NOT_FOUND) break;
            hr(result, "adapter enumeration");
            DXGI_ADAPTER_DESC1 desc{}; hr(candidate->GetDesc1(&desc), "adapter descriptor");
            if (desc.VendorId == 0x10de && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) { adapter = candidate; break; }
        }
        check(bool(adapter), "real NVIDIA adapter required, no WARP substitution");
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        hr(create(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &level, 1, D3D11_SDK_VERSION,
            &producer, nullptr, &producerContext), "standalone producer D3D11 device");
        hr(create(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &level, 1, D3D11_SDK_VERSION,
            &consumer, nullptr, &consumerContext), "separate same-adapter XR-style D3D11 device");
        check(producer.Get() != consumer.Get(), "consumer does not borrow producer context");
    }
};
using Pixel = std::array<unsigned char, 4>;
Pixel world(unsigned phase, unsigned eye, unsigned x, unsigned y) {
    return Pixel{static_cast<unsigned char>(20 + eye * 60 + phase * 12 + (x + y) % 16),
        static_cast<unsigned char>(40 + eye * 10 + phase * 7 + x % 8),
        static_cast<unsigned char>(60 + phase * 5 + y % 8), static_cast<unsigned char>(173 + eye * 24)};
}
constexpr Pixel emptyLayer{0, 0, 0, 255}, emptyMultiply{255, 255, 255, 255};
constexpr unsigned firstAlphaRoute = 18;
constexpr unsigned precisionPreparationRoute = 27;
bool alphaRoute(unsigned route) { return route >= firstAlphaRoute; }
bool alphaWorldVariant(unsigned route) { return route < 24 && alphaRoute(route) && route % 2 != 0; }
Pixel nativeWorld(unsigned route, unsigned eye, unsigned x, unsigned y) {
    if (route == precisionPreparationRoute) return Pixel{255, 80, 40, static_cast<unsigned char>(173 + eye * 24)};
    auto pixel = world(alphaWorldVariant(route) ? 8 : 0, eye, x, y);
    if (alphaWorldVariant(route)) pixel[3] = static_cast<unsigned char>(29 + eye * 19);
    return pixel;
}
bool emptyHud(unsigned route, unsigned eye) {
    return route == 11 || route == 24 || (route == 4 && eye == 1);
}
// Cover a supersampled HUD with multiply on the left, an empty right eye,
// then a supersampled HUD with a scene-sized neutral multiply on the right.
bool supersampledHud(unsigned route, unsigned eye) {
    return route == precisionPreparationRoute || ((route == 3 || route == 4) && eye == 0) || (route == 5 && eye == 1) ||
        ((route == 18 || route == 19) && eye == 0) ||
        ((route == 20 || route == 21) && eye == 1) || route == 22 || route == 23;
}
unsigned hudBoundary(bool supersampled) { return supersampled ? supersampledHudEdge : hudEdge; }
// Disjoint 2x2 source tiles under even output pixels at 150%. Their area
// weights are 4/9, 2/9, 2/9, 1/9. One or two one-step opacity samples
// therefore straddle half an RGBA8 step without relying on a tie rule.
Pixel precisionLayer(unsigned eye, unsigned x, unsigned y) {
    if (y < 6 || y > 7) return emptyLayer;
    for (unsigned tile = 0; tile < 6; ++tile) {
        const unsigned sourceX = (8 + tile * 8) * 3 / 2;
        if (x < sourceX || x > sourceX + 1) continue;
        const unsigned dx = x - sourceX, dy = y - 6;
        switch (tile) {
        case 0: return Pixel{static_cast<unsigned char>(12 + eye * 8), 6, 3, 128};
        case 1: return Pixel{4, 2, 1, static_cast<unsigned char>(dx == 0 && dy == 0 ? 254 : 255)};
        case 2: return Pixel{4, 2, 1, static_cast<unsigned char>(dx == dy ? 254 : 255)};
        case 3: return Pixel{12, 6, 3, 255}; // Additive light, exactly zero opacity.
        case 4: return Pixel{255, 0, 0, 127}; // Over followed by additive; red saturates.
        default: return Pixel{7, 2, 1, 0};
        }
    }
    return emptyLayer;
}
Pixel layer(unsigned eye, unsigned x, unsigned y, bool supersampled) {
    if (x < hudBoundary(supersampled)) return emptyLayer;
    return Pixel{static_cast<unsigned char>(12 + eye * 8 + x % 8), static_cast<unsigned char>(5 + y % 4),
        static_cast<unsigned char>(3 + eye), static_cast<unsigned char>(128 + eye * 16)};
}
Pixel hudLayer(unsigned route, unsigned eye, unsigned x, unsigned y, bool supersampled) {
    if (route == precisionPreparationRoute) return precisionLayer(eye, x, y);
    auto pixel = layer(eye, x, y, supersampled);
    if (alphaRoute(route) && x >= hudBoundary(supersampled)) {
        // Independently exercise opacity, translucency, and additive color.
        // Alpha stores transmittance: additive pixels retain RGB at alpha 1.
        constexpr unsigned char transmittance[] = {128, 0, 255, 64};
        pixel[3] = transmittance[(y / 4) % 4];
    }
    return pixel;
}
Pixel multiply(unsigned eye) { return Pixel{static_cast<unsigned char>(128 + eye * 32), 255, 64, 255}; }
Pixel multiplyAt(unsigned eye, unsigned x, bool supersampled) {
    return x < hudBoundary(supersampled) ? emptyMultiply : multiply(eye);
}
using FilteredPixel = std::array<float, 4>;
// At 150%, each output pixel straddles two source texels per axis. The
// full and half texel swap weights every pixel, including at the HUD edge.
template<class Sample>
FilteredPixel filterHud(unsigned x, unsigned y, bool supersampled, Sample sample) {
    if (!supersampled) {
        const auto pixel = sample(x, y);
        return {float(pixel[0]), float(pixel[1]), float(pixel[2]), float(pixel[3])};
    }
    const unsigned firstX = x * 3 / 2, firstY = y * 3 / 2;
    const unsigned xWeight[] = {2 - x % 2, 1 + x % 2}, yWeight[] = {2 - y % 2, 1 + y % 2};
    FilteredPixel filtered{};
    for (unsigned dy = 0; dy < 2; ++dy) for (unsigned dx = 0; dx < 2; ++dx) {
        const auto pixel = sample(firstX + dx, firstY + dy);
        for (unsigned c = 0; c < pixel.size(); ++c) filtered[c] += float(pixel[c] * xWeight[dx] * yWeight[dy]);
    }
    for (auto& channel : filtered) channel /= 9.f;
    return filtered;
}
// Integrate the rendered affine operator before reducing the footprint. A
// multiply correlated with coverage cannot use a product of filtered means.
template<class LayerSample, class MultSample>
FilteredPixel filterAttenuation(unsigned x, unsigned y, bool supersampled, LayerSample layerSample, MultSample multSample) {
    return filterHud(x, y, supersampled, [&](unsigned sx, unsigned sy) {
        const auto l = layerSample(sx, sy), m = multSample(sx, sy);
        return FilteredPixel{float(l[3])*m[0]/255.f, float(l[3])*m[1]/255.f,
            float(l[3])*m[2]/255.f, float(l[3])};
    });
}
ComPtr<ID3D11Texture2D> image(ID3D11Device* device, DXGI_FORMAT format, const void* pixels, UINT pitch,
                             bool shared = false, unsigned imageWidth = width, unsigned imageHeight = height) {
    D3D11_TEXTURE2D_DESC desc{}; desc.Width = imageWidth; desc.Height = imageHeight;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1; desc.Format = format;
    desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (shared) { desc.BindFlags |= D3D11_BIND_RENDER_TARGET; desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED; }
    D3D11_SUBRESOURCE_DATA data{pixels, pitch, 0};
    ComPtr<ID3D11Texture2D> result; hr(device->CreateTexture2D(&desc, pixels ? &data : nullptr, &result), "fixture texture");
    return result;
}
struct Shared {
    ComPtr<ID3D11Texture2D> alias;
    ComPtr<ID3D12Resource> resource, privateResource;
    Handle handle;
};
struct SyntheticOwner {
    ComPtr<ID3D12Resource> resources[2][3];
    ComPtr<ID3D12Fence> fence;
};
void openImage(ID3D12Device* device12, ID3D11Device* device11, Shared& target, const std::vector<Pixel>& pixels) {
    target.alias = image(device11, DXGI_FORMAT_R8G8B8A8_UNORM, pixels.data(), width * sizeof(Pixel), true);
    ComPtr<IDXGIResource1> sharing; hr(target.alias.As(&sharing), "generated fixture NT resource");
    hr(sharing->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
        &target.handle.value), "generated fixture NT handle");
    hr(device12->OpenSharedHandle(target.handle.value, IID_PPV_ARGS(&target.resource)), "generated fixture D3D12 import");
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT; heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    auto desc = target.resource->GetDesc(); desc.Alignment = 0; desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    hr(device12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr, IID_PPV_ARGS(&target.privateResource)), "synthetic private NGX-shaped output resource");
}
void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* image,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {image, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after}; list->ResourceBarrier(1, &barrier);
}
bool wait(ID3D11Fence* fence, uint64_t value) {
    const auto start = GetTickCount64();
    while (GetTickCount64() - start < 3000) {
        const auto done = fence->GetCompletedValue();
        if (done == UINT64_MAX) return false;
        if (done >= value) return true;
        Sleep(1);
    }
    return false;
}
struct Gate {
    ComPtr<ID3D12Fence> fence;
    ~Gate() { if (fence) fence->Signal(1); }
};
EdvrFgSource metadata(uint64_t sequence) {
    EdvrFgSource source{}; source.size = sizeof(source); source.version = EDVR_NATIVE_FRAME_GENERATION_VERSION_1;
    source.generation = source.referenceGeneration = source.configGeneration = 1; source.sequence = sequence;
    source.poseDisplayTime = static_cast<int64_t>(sequence * 10000000); source.width = width; source.height = height;
    for (unsigned e = 0; e < 2; ++e) {
        source.views[e].orientation[3] = 1; source.views[e].position[0] = e ? .03f : -.03f;
        source.views[e].fov[0] = source.views[e].fov[3] = -.8f;
        source.views[e].fov[1] = source.views[e].fov[2] = .8f;
    }
    return source;
}
void checkRecomposition(FrameGenerationOutput& output, ID3D12Device* device, ID3D12CommandQueue* queue,
    ID3D12Fence* producerGate, const std::shared_ptr<FrameGenerationInteropLease>& captured,
    const FrameGenerationOutputUi (&ui)[2], const FrameGenerationOutputSource& source,
    std::vector<ComPtr<IUnknown>>& keepAlive,unsigned route) {
    const auto initialOwners = captured.use_count();
    const auto initialStatus = output.status();
    FrameGenerationOutputUi invalid[] = {ui[0],ui[1]};invalid[0].empty=true;invalid[0].useMult=true;
    const auto unrepresentable=output.prepareRecomposition(captured,invalid,source);
    check(!unrepresentable.accepted && !unrepresentable.lease &&
        output.status().failure==FrameGenerationOutputFailure::InvalidMetadata &&
        output.status().recompositionSubmitted==initialStatus.recompositionSubmitted &&
        captured.use_count()==initialOwners,
        "contradictory empty UI and multiply metadata cannot submit NVIDIA preparation work");
    check(captured->producerFence()->GetCompletedValue() < captured->producerValue(),
        "the real producer queue is blocked ahead of source publication");
    FrameGenerationRecompositionTicket tickets[3];
    for (auto& ticket : tickets) {
        ticket = output.prepareRecomposition(captured, ui, source);
        check(ticket.accepted && !ticket.unsafe && ticket.lease && ticket.readyFence && ticket.readyValue,
            "private recomposition prepares both eyes behind a GPU fence");
        check(ticket.readyFence->GetCompletedValue() < ticket.readyValue,
            "private readiness cannot outrun the unsignalled input producer");
        for (unsigned eye = 0; eye < 2; ++eye) {
            const auto& surfaces = ticket.eyes[eye];
            check(surfaces.color && surfaces.ui && surfaces.color != surfaces.ui &&
                surfaces.color != surfaces.hudless && surfaces.ui != surfaces.hudless &&
                surfaces.hudless == captured->plane(eye, FrameGenerationPlane::Color)->resource12,
                "native RGBA and UI are private; HUD-less aliases the immutable source");
        }
    }
    check(captured.use_count() == initialOwners + 3, "each preparation owns its source through downstream reads");
    auto mismatched = source;
    ++mismatched.historyGeneration;
    const auto badHistory = output.prepareRecomposition(captured, ui, mismatched);
    check(!badHistory.accepted && !badHistory.lease &&
        output.status().failure == FrameGenerationOutputFailure::InvalidMetadata,
        "history-mismatched sources cannot enter the private preparation ring");
    bool wrongOwnerAccepted = true;
    std::thread foreign([&] { wrongOwnerAccepted = output.prepareRecomposition(captured, ui, source).accepted; });
    foreign.join();
    check(!wrongOwnerAccepted && output.status().failure == FrameGenerationOutputFailure::WrongThread,
        "preparation uses the existing output-worker owner");
    check(!output.prepareRecomposition(captured, ui, source).accepted &&
        output.status().failure == FrameGenerationOutputFailure::Busy,
        "pending or externally held preparations backpressure the bounded ring");

    // Model NGX refusing before queueing anything. Dropping its planned
    // input must leave the original source pinned until the prep fence.
    auto* abandonedFence = tickets[2].readyFence;
    const auto abandonedValue = tickets[2].readyValue;
    tickets[2] = {};
    check(output.collect() && captured.use_count() == initialOwners + 3 &&
        output.status().recompositionSubmitted == initialStatus.recompositionSubmitted + 3 &&
        output.status().recompositionRetired == initialStatus.recompositionRetired,
        "an accepted prep without NGX stays outstanding until its GPU fence");
    hr(producerGate->Signal(1), "release the real source producer queue");
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> consumer;
    hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "recomposition reader allocator");
    hr(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)),
        "separate recomposition consumer list");
    hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&consumer)), "recomposition consumer completion");
    ComPtr<ID3D12Resource> readback;
    constexpr UINT rowPitch = (width * sizeof(Pixel) + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) &
        ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
    constexpr UINT imageStride = (rowPitch * height + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) &
        ~(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC readDesc{};
    readDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; readDesc.Width = 6 * imageStride;
    readDesc.Height = readDesc.DepthOrArraySize = readDesc.MipLevels = 1;
    readDesc.SampleDesc.Count = 1;
    readDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &readDesc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)), "private recomposition readback");
    keepAlive.emplace_back(allocator.Get()); keepAlive.emplace_back(list.Get());
    keepAlive.emplace_back(consumer.Get()); keepAlive.emplace_back(readback.Get());
    for (unsigned eye = 0; eye < 2; ++eye) {
        const auto& surfaces = tickets[0].eyes[eye];
        ID3D12Resource* planes[] = {surfaces.color, surfaces.hudless, surfaces.ui};
        for (unsigned p = 0; p < 3; ++p) {
            auto* plane = planes[p];
            keepAlive.emplace_back(plane);
            transition(list.Get(), plane, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = readback.Get(); dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dst.PlacedFootprint = {UINT64((eye * 3 + p) * imageStride), {DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, rowPitch}};
            D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource = plane; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            transition(list.Get(), plane, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
        }
    }
    hr(list->Close(), "recomposition reader list close");
    hr(queue->Wait(abandonedFence, abandonedValue), "downstream queue waits every private preparation");
    ID3D12CommandList* lists[] = {list.Get()}; queue->ExecuteCommandLists(1, lists);
    hr(queue->Signal(consumer.Get(), 1), "downstream readback fence");
    const auto started = GetTickCount64();
    while (consumer->GetCompletedValue() == 0 && GetTickCount64() - started < 3000) Sleep(1);
    check(consumer->GetCompletedValue() == 1 && output.collect() && captured.use_count() == initialOwners + 2 &&
        output.status().recompositionRetired == initialStatus.recompositionRetired + 1,
        "fenced prep without NGX retires while consumer-owned source pins remain");
    check(!output.drain(0) && output.status().failure == FrameGenerationOutputFailure::OutstandingLease,
        "completed preparations with downstream owners block terminal drain");
    void* opaque = nullptr;
    const D3D12_RANGE reads{0, SIZE_T(readDesc.Width)};
    hr(readback->Map(0, &reads, &opaque), "map fenced private RGB planes");
    const auto* data = static_cast<const unsigned char*>(opaque);
    unsigned ordinaryPixels = 0, belowHalfPixels = 0, aboveHalfPixels = 0, saturatedPixels = 0;
    for (unsigned eye = 0; eye < 2; ++eye) for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
        const auto* color = data + eye * 3 * imageStride + y * rowPitch + x * sizeof(Pixel);
        const auto* hudless = color + imageStride;
        const auto* coverage = hudless + imageStride;
        const bool supersampled=supersampledHud(route,eye);
        const Pixel scene = nativeWorld(route, eye, x, y);
        const auto nativeHud = filterHud(x, y, supersampled, [&](unsigned sx, unsigned sy) {
            return ui[eye].empty ? emptyLayer : hudLayer(route,eye,sx,sy,supersampled);
        });
        const auto mult=filterHud(x,y,supersampled,[&](unsigned sx,unsigned) {
            return ui[eye].useMult && !ui[eye].empty ? multiplyAt(eye,sx,supersampled) : emptyMultiply;
        });
        const auto attenuation = filterAttenuation(x, y, supersampled,
            [&](unsigned sx, unsigned sy) { return ui[eye].empty ? emptyLayer : hudLayer(route,eye,sx,sy,supersampled); },
            [&](unsigned sx, unsigned) { return ui[eye].useMult && !ui[eye].empty ? multiplyAt(eye,sx,supersampled) : emptyMultiply; });
        const bool covered=nativeHud!=FilteredPixel{0,0,0,255} || attenuation!=FilteredPixel{255,255,255,255};
        check(std::memcmp(hudless, scene.data(), sizeof(scene)) == 0, "borrowed HUD-less is the exact stereo world");
        if (covered && coverage[3] == 0) std::printf(
            "prep coverage failure route=%u eye=%u x=%u y=%u layer=(%.9g,%.9g,%.9g,%.9g) multiply=(%.9g,%.9g,%.9g) UI8=(%u,%u,%u,%u)\n",
            route, eye, x, y, double(nativeHud[0]), double(nativeHud[1]), double(nativeHud[2]), double(nativeHud[3]),
            double(mult[0]), double(mult[1]), double(mult[2]), unsigned(coverage[0]), unsigned(coverage[1]),
            unsigned(coverage[2]), unsigned(coverage[3]));
        check(!covered||coverage[3]!=0,
            "HUD Panels: every non-neutral operator, including additive light, has NVIDIA UI coverage at native and supersampled sizes");
        check(coverage[3]!=0||(coverage[0]==0&&coverage[1]==0&&coverage[2]==0),
            "NVIDIA premultiplied UI never has visible RGB at zero opacity");
        const float opacitySteps = 255.f - nativeHud[3];
        const bool scalarTransmission = mult == FilteredPixel{255,255,255,255};
        if (covered && scalarTransmission && nativeHud[3] == 255.f)
            check(coverage[3] == 1, "additive HUD uses one RGBA8 alpha step instead of opaque world coverage");
        if (covered && scalarTransmission && opacitySteps > .5f) {
            // Rounding or conservative upward quantization may differ by one
            // byte. An opaque-everywhere export must not satisfy this check.
            check(std::abs(float(coverage[3]) - opacitySteps) <= 1.001f,
                "ordinary NVIDIA UI opacity is preserved within one RGBA8 step");
            ++ordinaryPixels;
        }
        if (covered && scalarTransmission && opacitySteps > 0.f && opacitySteps < .5f) ++belowHalfPixels;
        if (covered && scalarTransmission && opacitySteps > .5f && opacitySteps < 1.f) ++aboveHalfPixels;
        if (!covered) check(coverage[0] == 0 && coverage[1] == 0 && coverage[2] == 0 && coverage[3] == 0,
            "the exact neutral operator exports transparent black");
        for (unsigned c = 0; c < 3; ++c) {
            const float expected = nativeHud[c] + scene[c] * attenuation[c] / 255.f;
            // These are stored-space byte values, with no extra gamma decode.
            // The production full target is UNORM: clamp both the native blend
            // and UI-over-HUDless before comparing their quantized pixels.
            const float nativeClamped = (std::max)(0.f, (std::min)(255.f, expected));
            check(std::abs(int(color[c]) - int(std::lround(nativeClamped))) <= 1,
                "full native UNORM color is the physically clamped supersampled blend");
            const float recomposed=coverage[c]+scene[c]*(1.f-coverage[3]/255.f);
            check(std::abs(float(color[c]) - recomposed) <= 1.001f,
                "exported NVIDIA inputs satisfy the blend identity before an extra clamp");
            const float recomposedClamped = (std::max)(0.f, (std::min)(255.f, recomposed));
            check(std::abs(int(color[c])-int(std::lround(recomposedClamped)))<=1,
                "physically clamped stored-space NVIDIA UI blending reproduces native UNORM color");
            if (expected > 255.f) ++saturatedPixels;
        }
        check(color[3] == scene[3] && (covered || coverage[3]==0),
            "native alpha is preserved and neutral UI has zero NVIDIA coverage");
    }
    if (route == precisionPreparationRoute) {
        check(ordinaryPixels && belowHalfPixels && aboveHalfPixels && saturatedPixels,
            "preparation precision fixture exercises ordinary, below/above half-step and saturated inputs");
        for (unsigned eye = 0; eye < 2; ++eye) {
            const auto opacityAt = [&](unsigned x) {
                return 255.f - filterHud(x, 4, true, [&](unsigned sx, unsigned sy) {
                    return precisionLayer(eye, sx, sy);
                })[3];
            };
            const auto* uiRow = data + (eye * 3 + 2) * imageStride + 4 * rowPitch;
            check(std::abs(opacityAt(16) - 4.f / 9.f) < .0001f &&
                  std::abs(opacityAt(24) - 5.f / 9.f) < .0001f,
                "independent area oracle places opacity on both sides of half an RGBA8 step");
            check(uiRow[16 * sizeof(Pixel) + 3] != 0 && uiRow[24 * sizeof(Pixel) + 3] != 0,
                "fractional opacity that rounds to zero still receives NVIDIA UI coverage");
            std::printf("prep precision eye=%u belowHalfStep=%.6f aboveHalfStep=%.6f belowAlpha8=%u aboveAlpha8=%u ordinaryAlpha8=%u saturatedAlpha8=%u PASS\n",
                eye, double(opacityAt(16)), double(opacityAt(24)), unsigned(uiRow[16 * sizeof(Pixel) + 3]),
                unsigned(uiRow[24 * sizeof(Pixel) + 3]), unsigned(uiRow[8 * sizeof(Pixel) + 3]),
                unsigned(uiRow[40 * sizeof(Pixel) + 3]));
        }
        std::printf("prep precision ordinaryPixels=%u belowHalfPixels=%u aboveHalfPixels=%u saturatedChannels=%u noXRPublication=1 PASS\n",
            ordinaryPixels, belowHalfPixels, aboveHalfPixels, saturatedPixels);
    }
    const D3D12_RANGE noWrites{}; readback->Unmap(0, &noWrites);
    for (auto& ticket : tickets) ticket = {};
    check(output.collect() && captured.use_count() == initialOwners && output.drain(0) &&
        output.status().recompositionRetired == initialStatus.recompositionRetired + 3 &&
        output.status().submitted == initialStatus.submitted,
        "released consumers unpin the original source and allow complete drain");
}
#include "native_hud_phase_cases.h"

void run(bool nativeHudOnly = false) {
    Runtime runtime;
    FrameGenerationInterop interop;
    FrameGenerationInteropInit init; init.enabled = true; init.device11 = runtime.producer.Get();
    init.context = runtime.producerContext.Get(); init.renderThreadId = GetCurrentThreadId();
    init.colorWidth = init.guideWidth = width; init.colorHeight = init.guideHeight = height;
    check(interop.initialize(init), "actual immutable input adapter initialized");
    auto* device12 = interop.device12(); check(device12 != nullptr, "same-adapter D3D12 device");
    // Kept until successful final drain; any exception intentionally retains
    // the actual GPU objects until process exit, including setup-time failures.
    auto* keepAlive = new std::vector<ComPtr<IUnknown>>;
    keepAlive->reserve(256);
    const auto keep = [&](auto* object) { keepAlive->emplace_back(object); };
    keep(device12); keep(runtime.producer.Get()); keep(runtime.producerContext.Get());
    keep(runtime.consumer.Get()); keep(runtime.consumerContext.Get());
    auto* output = new FrameGenerationOutput;
    check(output->initialize(true, device12, width, height), "actual private D3D12 HUD/output publisher initialized");
    ComPtr<ID3D11Device1> consumer1; ComPtr<ID3D11Device5> consumer5; ComPtr<ID3D11DeviceContext4> context4;
    hr(runtime.consumer.As(&consumer1), "consumer NT resource interface");
    hr(runtime.consumer.As(&consumer5), "consumer shared fence interface");
    hr(runtime.consumerContext.As(&context4), "consumer private context fence interface");
    ComPtr<ID3D11Fence> retired;
    hr(consumer5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&retired)), "consumer retirement fence");
    keep(retired.Get());
    Handle retiredHandle; hr(retired->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &retiredHandle.value), "consumer NT fence handle");
    Shared generated[2][5];
    for (unsigned e = 0; e < 2; ++e) for (unsigned p = 0; p < 5; ++p) {
        std::vector<Pixel> pixels(width * height);
        for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) pixels[y * width + x] = world(p + 1, e, x, y);
        openImage(device12, runtime.producer.Get(), generated[e][p], pixels);
        keep(generated[e][p].resource.Get()); keep(generated[e][p].privateResource.Get());
    }
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue; ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> syntheticReady;
    hr(device12->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue)), "synthetic input private queue");
    hr(device12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "synthetic input allocator");
    hr(device12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)), "synthetic input command list");
    hr(device12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&syntheticReady)), "synthetic input completion");
    keep(queue.Get()); keep(allocator.Get()); keep(list.Get()); keep(syntheticReady.Get());
    for (auto& eye : generated) for (auto& item : eye) {
        transition(list.Get(), item.resource.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(item.privateResource.Get(), item.resource.Get());
        transition(list.Get(), item.privateResource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(list.Get(), item.resource.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
    }
    hr(list->Close(), "synthetic input close");
    ComPtr<ID3D11Device5> producer5; ComPtr<ID3D11DeviceContext4> producer4;
    ComPtr<ID3D11Fence> initialized11; ComPtr<ID3D12Fence> initialized12; Handle initializedHandle;
    hr(runtime.producer.As(&producer5), "producer setup fence interface");
    hr(runtime.producerContext.As(&producer4), "producer setup context fence interface");
    hr(producer5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&initialized11)), "producer setup fence");
    hr(initialized11->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &initializedHandle.value), "producer setup NT fence");
    hr(device12->OpenSharedHandle(initializedHandle.value, IID_PPV_ARGS(&initialized12)), "producer setup D3D12 fence import");
    keep(initialized12.Get()); keep(initialized11.Get());
    hr(producer4->Signal(initialized11.Get(), 1), "producer initialization signal"); producer4->Flush();
    hr(queue->Wait(initialized12.Get(), 1), "synthetic input barriers wait actual D3D11 initialization");
    ID3D12CommandList* lists[] = {list.Get()}; queue->ExecuteCommandLists(1, lists);
    hr(queue->Signal(syntheticReady.Get(), 1), "synthetic input signal");
    const auto syntheticStart = GetTickCount64();
    while (syntheticReady->GetCompletedValue() < 1 && GetTickCount64() - syntheticStart < 3000) Sleep(1);
    check(syntheticReady->GetCompletedValue() == 1, "synthetic inputs ready before admission stub");
    if (nativeHudOnly) {
        checkNativeHudPhases(runtime, interop, *output, generated, queue.Get(), syntheticReady.Get(),
            consumer1.Get(), consumer5.Get(), context4.Get(), retired.Get(), retiredHandle.value, *keepAlive);
        check(output->drain(2000), "native HUD final bounded drain"); delete output; delete keepAlive;
        return;
    }
    uint64_t previousAllocation=0;
    std::array<std::vector<Pixel>, 2> alphaBaseline[3];
    for (unsigned route = 0; route <= precisionPreparationRoute; ++route) {
        const uint64_t sequence = route + 2;
        admission = route == 1 || route == 26 ? FrameGenerationNgxCompletion::Suppressed :
            route == 2 ? FrameGenerationNgxCompletion::FailedEvaluation :
            route == 9 ? FrameGenerationNgxCompletion::Stale : FrameGenerationNgxCompletion::Ready;
        const unsigned multiplier = alphaRoute(route) ? (route < 24 ? (route < 20 ? 2 : route < 22 ? 5 : 6) : route == 24 ? 2 : 6) :
            route == 12 || route == 14 || route == 16 ? 5 :
            route == 13 || route == 15 || route == 17 ? 6 : route == 5 ? 3 : route >= 6 ? 4 : route >= 3 ? 2 : 4;
        const bool nativeOnly=route==0||route==8||route==17||route==25;
        const bool recomposed = route == 10;
        const bool translated = route >= 14;
        const bool independentUiProjection = route == 14 || route == 15 || route == 17 || alphaRoute(route);
        Gate producerGate;
        ComPtr<ID3D11Fence> producerGate11;
        Handle producerGateHandle;
        if (route == 3 || route == 4 || route == 5 || route == 18 || route == 20 || route == 22 || route == 24 || route == 25 ||
            route == precisionPreparationRoute) {
            hr(producer5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&producerGate11)), "real producer gate");
            hr(producerGate11->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &producerGateHandle.value),
                "producer gate NT handle");
            hr(device12->OpenSharedHandle(producerGateHandle.value, IID_PPV_ARGS(&producerGate.fence)),
                "same-adapter producer gate control");
            hr(producer4->Wait(producerGate11.Get(), 1), "pause immutable source producer before capture");
        }
        check(interop.begin(runtime.producerContext.Get(), sequence, 1), "begin immutable stereo source");
        std::array<std::array<ComPtr<ID3D11Texture2D>, 5>, 2> sources;
        for (unsigned e = 0; e < 2; ++e) {
            const bool supersampled = supersampledHud(route, e), empty = emptyHud(route, e);
            const unsigned hudWidth = supersampled ? supersampledWidth : width;
            const unsigned hudHeight = supersampled ? supersampledHeight : height;
            const unsigned multWidth = e == 0 && route != 4 && !alphaRoute(route) ? hudWidth : width;
            const unsigned multHeight = e == 0 && route != 4 && !alphaRoute(route) ? hudHeight : height;
            std::vector<Pixel> colors(width * height), layers(hudWidth * hudHeight);
            std::vector<Pixel> mults(multWidth * multHeight, emptyMultiply);
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
                colors[y * width + x] = nativeWorld(route, e, x, y);
            for (unsigned y = 0; y < hudHeight; ++y) for (unsigned x = 0; x < hudWidth; ++x)
                layers[y * hudWidth + x] = empty ? emptyLayer : hudLayer(route, e, x, y, supersampled);
            if ((e == 0 || alphaRoute(route)) && !empty)
                for (unsigned y = 0; y < multHeight; ++y) for (unsigned x = 0; x < multWidth; ++x)
                    mults[y * multWidth + x] = multiplyAt(e, x, supersampled);
            std::vector<float> depth(width * height, .5f); std::vector<uint32_t> motion(width * height, 0);
            sources[e][0] = image(runtime.producer.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, colors.data(), width * sizeof(Pixel));
            sources[e][1] = image(runtime.producer.Get(), DXGI_FORMAT_R32_FLOAT, depth.data(), width * sizeof(float));
            sources[e][2] = image(runtime.producer.Get(), DXGI_FORMAT_R16G16_FLOAT, motion.data(), width * sizeof(uint32_t));
            sources[e][3] = image(runtime.producer.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, layers.data(),
                hudWidth * sizeof(Pixel), false, hudWidth, hudHeight);
            sources[e][4] = image(runtime.producer.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, mults.data(),
                multWidth * sizeof(Pixel), false, multWidth, multHeight);
            for (unsigned p = 0; p < 5; ++p) check(interop.capture(runtime.producerContext.Get(), sequence, 1, e,
                FrameGenerationPlane(p), sources[e][p].Get(), sequence * 100 + e * 10 + p + 1), "capture actual immutable plane");
        }
        auto captured = interop.publish(runtime.producerContext.Get(), sequence, 1, 31);
        check(bool(captured), "publish exact paired source");
        FrameGenerationOutputSource source; source.previous = metadata(sequence - 1); source.current = metadata(sequence);
        source.historyGeneration = 1; source.multiplier = multiplier;
        check(!source.independentUiProjection,"provider sources default to unnegotiated legacy HUD composition");
        check(!source.transparentUiProjection,"provider sources default to legacy UI coverage, not transparent projection");
        source.independentUiProjection = independentUiProjection;
        source.transparentUiProjection = alphaRoute(route);
        if (recomposed)
            for (auto& eye : source.previous.views) eye.position[0] -= .03f;
        if (translated)
            for (auto& eye : source.previous.views) eye.position[0] -= .025f;
        FrameGenerationOutputUi ui[2]; ui[0].useMult = alphaRoute(route) ? route >= 25 : route != 11 && route != 4;
        ui[1].useMult = route >= 25;
        if (route == precisionPreparationRoute) ui[0].useMult = ui[1].useMult = false;
        ui[0].empty = emptyHud(route, 0);
        ui[1].empty = emptyHud(route, 1);
        if(route==0)source.previous={}; // First native seed has no publishable generated history.
        if (producerGate.fence) checkRecomposition(*output, device12, queue.Get(), producerGate.fence.Get(), captured, ui, source, *keepAlive,route);
        if (route == precisionPreparationRoute) {
            // This source exists only to test NVIDIA input preparation. All
            // original publication/XR-style retirement routes above still run.
            check(captured->cancel(), "release preparation-only immutable input after completed readback");
            captured.reset();
            check(interop.retired(), "preparation-only source retires without synthetic NGX or XR publication");
            continue;
        }
        hr(queue->Wait(captured->producerFence(), captured->producerValue()), "synthetic backend completion covers current immutable producer");
        hr(queue->Signal(syntheticReady.Get(), sequence), "synthetic backend source completion signal");
        const auto sourceStart = GetTickCount64();
        while (syntheticReady->GetCompletedValue() < sequence && GetTickCount64() - sourceStart < 3000) Sleep(1);
        check(syntheticReady->GetCompletedValue() == sequence, "synthetic source completion is actually fenced");
        FrameGenerationNgxTicket synthetic;
        synthetic.sequence = sequence; synthetic.generatedCount = multiplier - 1; synthetic.evaluationSucceeded = route != 2;
        synthetic.uiRecomposed = recomposed;
        synthetic.completionFence = syntheticReady.Get(); synthetic.completionValue = sequence;
        auto syntheticOwner = std::make_shared<SyntheticOwner>(); syntheticOwner->fence = syntheticReady;
        for (unsigned e = 0; e < 2; ++e) for (unsigned p = 0; p < 3; ++p) syntheticOwner->resources[e][p] = generated[e][p].privateResource;
        synthetic.lease = std::shared_ptr<FrameGenerationNgxLease>(syntheticOwner,
            reinterpret_cast<FrameGenerationNgxLease*>(syntheticOwner.get()));
        for (unsigned e = 0; e < 2; ++e) for (unsigned p = 0; p < multiplier - 1; ++p) synthetic.generated[e][p] = generated[e][p].privateResource.Get();
        if (alphaRoute(route) && !nativeOnly && admission == FrameGenerationNgxCompletion::Ready) {
            const auto expectNoGpuWork = [&](const FrameGenerationOutputUi (&candidateUi)[2],
                                             const FrameGenerationOutputSource& candidateSource) {
                const auto before = output->status();
                const auto inputOwners = captured.use_count(), backendOwners = synthetic.lease.use_count();
                const auto rejected = output->submit(captured, synthetic, candidateUi, candidateSource);
                const auto after = output->status();
                check(!rejected.accepted && !rejected.unsafe && !rejected.lease && !rejected.finalFence && !rejected.finalValue &&
                    after.failure == FrameGenerationOutputFailure::InvalidMetadata && !after.failed,
                    "unsupported transparent HUD contract fails closed as metadata, without accepted GPU work");
                check(after.submitted == before.submitted && after.recompositionSubmitted == before.recompositionSubmitted &&
                    after.busy == before.busy && captured.use_count() == inputOwners && synthetic.lease.use_count() == backendOwners,
                    "transparent contract rejection queues no publication/preparation and retains no input or backend lease");
            };
            auto unnegotiated = source; unnegotiated.independentUiProjection = false;
            expectNoGpuWork(ui, unnegotiated);
            if (route != 24) for (unsigned eye = 0; eye < 2; ++eye) {
                FrameGenerationOutputUi coloredMultiply[] = {ui[0], ui[1]};
                coloredMultiply[eye].useMult = true;
                expectNoGpuWork(coloredMultiply, source);
            }
        }
        if (route == 4 || route == 5) {
            FrameGenerationOutputUi mismatched[] = {ui[0], ui[1]};
            const unsigned eye = route == 4 ? 0 : 1;
            mismatched[eye].useMult = !mismatched[eye].useMult;
            const auto rejected = output->submit(captured, synthetic, mismatched, source, nativeOnly);
            check(!rejected.accepted && output->status().failure == FrameGenerationOutputFailure::InvalidResource &&
                !output->status().failed, "multiply extent must match the active HUD or neutral scene contract");
        }
        if (!recomposed) {
            auto hudBearing = synthetic;
            hudBearing.uiRecomposed = true;
            for (bool seed : {false, true}) {
            auto duplicateHud=source;duplicateHud.independentUiProjection=true;
            const auto rejected = output->submit(captured, hudBearing, ui, duplicateHud, seed);
                check(!rejected.accepted && !rejected.unsafe && !output->status().failed &&
                    output->status().failure == FrameGenerationOutputFailure::InvalidMetadata,
                    "recomposed backend output cannot also request an independent HUD projection");
            }
            hudBearing.lease.reset();
            const auto rejected = output->submit(captured, hudBearing, ui, source, nativeOnly);
            check(!rejected.accepted && !rejected.unsafe && !output->status().failed &&
                output->status().failure == FrameGenerationOutputFailure::InvalidMetadata,
                "unleased HUD-bearing metadata cannot bypass separate-HUD publication");
        }
        auto ticket = output->submit(captured, synthetic, ui, source,nativeOnly);
        if(route==9) {
            check(!ticket.accepted&&!ticket.unsafe&&output->status().failure==FrameGenerationOutputFailure::Stale&&
                !output->status().failed,"late fenced stale observation does not publish old pixels or terminally fault the publisher");
            check(captured->retire(synthetic.completionFence,synthetic.completionValue),
                "caller retires rejected stale input through its real completed backend fence");
            captured.reset();continue;
        }
        check(ticket.accepted && !ticket.unsafe && ticket.finalFence && ticket.finalValue, "actual output command submission and final fence");
        check(captured->retire(ticket.finalFence, ticket.finalValue), "source retires ONCE after final HUD fence, never NGX-only");
        EdvrFgBatch batch{sizeof(EdvrFgBatch),EDVR_FG_BATCH_VERSION_5};
        auto pending = ticket;
        ++pending.finalValue; // The next output submission has not been queued.
        check(pending.exportStatus() == S_FALSE && pending.acquireBatch(&batch) == S_FALSE && !batch.token,
            "an unsignaled final fence keeps both readiness and token transfer pending");
        pending = {};
        HRESULT exportReady = S_FALSE; const auto started = GetTickCount64();
        while (exportReady == S_FALSE && GetTickCount64() - started < 3000) { exportReady = ticket.exportStatus(); if (exportReady == S_FALSE) Sleep(1); }
        check(exportReady == S_OK && ticket.exportStatus() == S_OK && !batch.token, "repeated readiness polls leave the batch available");
        for(unsigned version:{EDVR_FG_BATCH_VERSION_2,EDVR_FG_BATCH_VERSION_3,EDVR_FG_BATCH_VERSION_4}) {
            struct alignas(EdvrFgBatch) Legacy {uint32_t size,version;unsigned char canary[416];} old{};
            old.size=version==2?392:version==3?408:416;old.version=version;
            std::memset(old.canary,0xa5,sizeof(old.canary));const auto before=old;
            check(ticket.acquireBatch(reinterpret_cast<EdvrFgBatch*>(&old))==E_INVALIDARG&&
                old.size==before.size&&old.version==before.version&&
                !std::memcmp(before.canary,old.canary,sizeof(old.canary))&&ticket.exportStatus()==S_OK,
                "legacy-sized export is rejected without a canary write or token transfer");
        }
        const HRESULT acquired = ticket.acquireBatch(&batch);
        hr(acquired, "acquire actually fenced output"); check(acquired == S_OK && batch.token, "one retained ABI batch transferred");
        check(ticket.exportStatus() == S_FALSE && ticket.acquireBatch(&batch) == S_FALSE, "transferred batch cannot advertise readiness or a second initial token");
        const bool hasGenerated = !nativeOnly && admission == FrameGenerationNgxCompletion::Ready;
        const bool hasSeparateUi = hasGenerated && !recomposed;
        check(ticket.generatedCount==(hasGenerated?multiplier-1:0),"internal ticket counts exactly the phases actually submitted");
        check(batch.allocationId!=0,"v5 exports a nonzero allocation-set incarnation");
        if(route==0||route==3||route==5||route==6||route==12||route==13)
            check(batch.allocationId>previousAllocation,"later generated/UI texture allocation refreshes the whole set identity");
        else check(batch.allocationId==previousAllocation,"plain output slot reuse preserves allocation identity");
        previousAllocation=batch.allocationId;
        const uint32_t expectedUiFlags = hasSeparateUi ?
            (alphaRoute(route) ? EDVR_FG_UI_NATIVE_ALPHA_PROJECTION :
                independentUiProjection ? EDVR_FG_UI_NATIVE_PROJECTION : EDVR_FG_UI_NATIVE_COVERAGE) : 0u;
        check(batch.uiFlags == expectedUiFlags,
            "generated alpha projection uses flag 4 alone; independent flag 2 and legacy flag 1 are preserved");
        if (translated) {
            check(!std::memcmp(batch.previousViews, source.previous.views, sizeof(batch.previousViews))&&
                !std::memcmp(batch.currentViews, source.current.views, sizeof(batch.currentViews))&&
                batch.previousPoseDisplayTime==source.previous.poseDisplayTime,
                "translated batches preserve both original world endpoints and native-B HUD pose metadata");
            for(unsigned eye=0;eye<2;++eye)
                check(std::abs(batch.currentViews[eye].position[0]-batch.previousViews[eye].position[0]-.025f)<.000001f,
                    "25 mm translation remains in the exported world pair without moving the native HUD endpoint");
            check(!hasGenerated||batch.generatedCount==multiplier-1,
                "translated 5x and 6x output publishes every requested generated phase");
        }
        check(batch.phaseMask == (hasGenerated ? edvrFgFullPhaseMask(multiplier) : 1u), "suppression/error never invents generated readiness");
        check(batch.generatedCount == (hasGenerated ? multiplier - 1 : 0u), "native-only batches advertise zero available generated frames");
        if (multiplier == 3) check(!batch.textures[3][0] && !batch.textures[3][1],
            "3x publishes both intermediate stereo phases without a fourth phase");
        const unsigned submittedPhases=hasGenerated?multiplier:1;
        for(unsigned p=submittedPhases;p<EDVR_FG_MAX_PHASES;++p)
            check(!batch.textures[p][0]&&!batch.textures[p][1],"unrequested phases never advertise allocated output textures");
        if(hasGenerated)for(unsigned eye=0;eye<2;++eye)
            check(batch.textures[multiplier-1][eye]&&batch.textures[multiplier-1][eye]!=batch.uiTextures[eye]&&
                batch.textures[multiplier-1][eye]!=batch.nativeWorldTextures[eye],
                "last requested SDK phase retains its own image independently of HUD and native-world roles");
        check(!std::memcmp(batch.currentViews, source.current.views, sizeof(batch.currentViews)) &&
            batch.currentPoseDisplayTime == source.current.poseDisplayTime, "physical endpoint pose metadata copied exactly");
        ComPtr<ID3D11Fence> ready; hr(consumer5->OpenSharedFence(batch.readyFence, IID_PPV_ARGS(&ready)), "XR-style shared ready fence import");
        check(ready->GetCompletedValue() >= batch.readyValue, "phase mask exposed only after actual ready completion");
        Gate gate; Handle gateHandle; ComPtr<ID3D11Fence> gate11;
        hr(device12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&gate.fence)), "consumer gate fence");
        keep(gate.fence.Get());
        hr(device12->CreateSharedHandle(gate.fence.Get(), nullptr, GENERIC_ALL, nullptr, &gateHandle.value), "consumer gate NT handle");
        hr(consumer5->OpenSharedFence(gateHandle.value, IID_PPV_ARGS(&gate11)), "consumer gate import");
        hr(context4->Wait(gate11.Get(), 1), "private consumer queue blocked for early-reuse falsifier");
        hr(context4->Wait(ready.Get(), batch.readyValue), "private consumer waits actual publication fence");
        const unsigned phases = hasGenerated ? multiplier : 1;
        const unsigned uiImage=phases,nativeWorldImage=phases+1;
        const unsigned imageCount=phases+(hasSeparateUi?2u:0u);
        std::vector<std::array<ComPtr<ID3D11Texture2D>, 2>> staging(imageCount);
        for (unsigned p = 0; p < imageCount; ++p) for (unsigned e = 0; e < 2; ++e) {
            ComPtr<ID3D11Texture2D> imported;
            const HANDLE image=p==nativeWorldImage?batch.nativeWorldTextures[e]:p==uiImage?batch.uiTextures[e]:batch.textures[p][e];
            hr(consumer1->OpenSharedResource1(image, IID_PPV_ARGS(&imported)), "same-adapter output texture import");
            keep(imported.Get());
            D3D11_TEXTURE2D_DESC desc{}; imported->GetDesc(&desc);
            check(desc.Width == width && desc.Height == height && desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM &&
                desc.SampleDesc.Count == 1 && desc.ArraySize == 1 && desc.MipLevels == 1, "full-eye typed UNORM import, no sRGB decode");
            desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            hr(runtime.consumer->CreateTexture2D(&desc, nullptr, &staging[p][e]), "consumer-owned readback texture");
            keep(staging[p][e].Get());
            runtime.consumerContext->CopyResource(staging[p][e].Get(), imported.Get());
        }
        hr(context4->Signal(retired.Get(), sequence), "consumer completion follows ALL phase reads"); context4->Flush();
        hr(frameGenerationOutputRetire(batch.token, retiredHandle.value, sequence), "production batch retirement callback imports consumer fence");
        check(frameGenerationOutputDiscard(batch.token) == E_UNEXPECTED, "retired batch cannot be discarded");
        frameGenerationOutputRelease(batch.token); batch.token = nullptr;
        ticket = {}; captured.reset();
        check(!output->drain(0), "release does not permit reuse while consumer GPU is blocked");
        hr(gate.fence->Signal(1), "release private consumer gate on bounded path");
        check(wait(retired.Get(), sequence), "bounded consumer completion");
        std::printf("route=%u consumerFenceTarget=%llu consumerFenceCompleted=%llu\n", route,
            static_cast<unsigned long long>(sequence), static_cast<unsigned long long>(retired->GetCompletedValue()));
        const auto readbackStarted = GetTickCount64(); unsigned readbackRetries = 0;
        for (unsigned p = 0; p < imageCount; ++p) for (unsigned e = 0; e < 2; ++e) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            HRESULT mappedResult = DXGI_ERROR_WAS_STILL_DRAWING;
            do {
                mappedResult = runtime.consumerContext->Map(staging[p][e].Get(), 0, D3D11_MAP_READ,
                    D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
                if (mappedResult != DXGI_ERROR_WAS_STILL_DRAWING) break;
                ++readbackRetries;
                if (GetTickCount64() - readbackStarted >= 3000) break;
                Sleep(1);
            } while (true);
            hr(mappedResult, "bounded fenced nonblocking pixel readback");
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
                const auto expectedWorld = p == 0 || p >= phases ? nativeWorld(route, e, x, y) : world(p, e, x, y);
                const bool supersampled = supersampledHud(route, e), empty = emptyHud(route, e);
                const auto expectedLayer = filterHud(x, y, supersampled, [&](unsigned sx, unsigned sy) {
                    return empty ? emptyLayer : hudLayer(route, e, sx, sy, supersampled);
                });
                const auto attenuation = filterAttenuation(x, y, supersampled,
                    [&](unsigned sx, unsigned sy) { return empty ? emptyLayer : hudLayer(route,e,sx,sy,supersampled); },
                    [&](unsigned sx, unsigned) { return ui[e].useMult && !empty ? multiplyAt(e,sx,supersampled) : emptyMultiply; });
                const bool covered = expectedLayer != FilteredPixel{0, 0, 0, 255} ||
                    attenuation != FilteredPixel{255, 255, 255, 255};
                if (p == uiImage && supersampled && x == hudEdge) {
                    if (!alphaRoute(route))
                        check(expectedLayer[3] > layer(e, supersampledHudEdge, 0, true)[3] && expectedLayer[3] < 255.f,
                            "native coverage edge crosses only one third of a scene texel");
                    else check(expectedLayer[0] > 0 &&
                        expectedLayer[0] < hudLayer(route, e, supersampledHudEdge, y * 3 / 2, true)[0],
                        "true alpha HUD keeps the existing fractional area footprint at a supersampled edge");
                }
                const auto* actual = static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch + x * 4;
                if(translated&&((p>0&&p<phases)||p==nativeWorldImage))
                    for(unsigned c=0;c<4;++c)check(actual[c]==expectedWorld[c],
                        "translated world and all generated phases preserve exact pixels even under protected native HUD regions");
                for (unsigned c = 0; c < 3; ++c) {
                    float result = expectedLayer[c] + expectedWorld[c] * attenuation[c] / 255.f;
                    if((p>0&&p<phases)||p==nativeWorldImage)result=expectedWorld[c];
                    if (p == uiImage) result = alphaRoute(route) ? expectedLayer[c] : covered ? result : 0;
                    check(std::abs(int(actual[c]) - int(std::lround(result))) <= 1,
                        p==nativeWorldImage?"raw native world supports matching HUD composition":p==uiImage?
                            (alphaRoute(route)?"alpha UI exports only area-filtered native layer RGB, with no world contribution":
                                "native-pose UI coverage retains exact production color"):
                        p ? "generated world contains no native HUD"
                          : "native endpoint preserves original UI blend");
                }
                const float expectedAlpha = p == uiImage ?
                    (alphaRoute(route) ? 255.f - expectedLayer[3] : covered ? 255.f : 0.f) : float(expectedWorld[3]);
                check(std::abs(int(actual[3]) - int(std::lround(expectedAlpha))) <= (alphaRoute(route) && p == uiImage ? 1 : 0),
                    "alpha UI opacity is one minus area-filtered transmittance; legacy coverage and world alpha remain unchanged");
                if (alphaRoute(route) && p == uiImage) {
                    if (empty) check(actual[0] == 0 && actual[1] == 0 && actual[2] == 0 && actual[3] == 0,
                        "empty true alpha HUD exports exactly RGBA zero in both eyes");
                    if (expectedLayer[3] == 255 && expectedLayer[0] != 0)
                        check(actual[0] != 0 && actual[3] == 0, "additive native HUD retains RGB even with zero opacity");
                    if (expectedLayer[3] == 0)
                        check(actual[3] == 255, "opaque native HUD exports fully opaque alpha");
                    if (expectedLayer[3] > 0 && expectedLayer[3] < 255)
                        check(actual[3] > 0 && actual[3] < 255, "translucent native HUD retains fractional opacity");
                    if (route < 24) {
                        const unsigned pair = (route - firstAlphaRoute) / 2;
                        Pixel actualPixel{}; std::memcpy(actualPixel.data(), actual, sizeof(Pixel));
                        auto& baseline = alphaBaseline[pair][e];
                        if (!alphaWorldVariant(route)) baseline.push_back(actualPixel);
                        else {
                            check(nativeWorld(route, e, x, y) != nativeWorld(route - 1, e, x, y),
                                "world-invariance probe changes the actual native world, including alpha");
                            check(baseline.size() == width * height && baseline[y * width + x] == actualPixel,
                                "2x/5x/6x left/right UI RGB and alpha are byte-identical when only native world changes");
                        }
                    }
                }
            }
            runtime.consumerContext->Unmap(staging[p][e].Get(), 0);
        }
        check(output->collect() && output->drain(0), "final fence + consumer completion + released leases permit safe drain");
        std::printf("route=%u multiplier=%u phaseMask=%u stereoPhases=%u mapBusyRetries=%u HUD=production-shader uiFlags=%u worldVariant=%u syntheticNGXAdmission=1 PASS\n",
            route, multiplier, batch.phaseMask, phases, readbackRetries, batch.uiFlags, alphaWorldVariant(route) ? 1u : 0u);
    }
    checkNativeHudPhases(runtime, interop, *output, generated, queue.Get(), syntheticReady.Get(),
        consumer1.Get(), consumer5.Get(), context4.Get(), retired.Get(), retiredHandle.value, *keepAlive);
    check(output->drain(2000), "final bounded drain"); delete output; delete keepAlive;
}
} // namespace
namespace edvr {
FrameGenerationNgxCompletion FrameGenerationNgxTicket::poll() const noexcept { return admission; }
}
int main(int argc, char** argv) {
    const bool nativeHudOnly = argc == 2 && !std::strcmp(argv[1], "--gpu-native-hud");
    if (!nativeHudOnly && (argc != 2 || std::strcmp(argv[1], "--gpu"))) {
        std::puts("DRY: use --gpu explicitly for real NVIDIA output/HUD/shared-consumer correctness; synthetic NGX admission only.");
        return argc == 1 || (argc == 2 && !std::strcmp(argv[1], "--self-test")) ? 0 : 2;
    }
    try { run(nativeHudOnly); std::printf("FG output GPU correctness PASS checks=%u NGXEvaluations=0 XR=0\n", checks); return 0; }
    catch (const std::exception& error) { std::printf("FG output GPU correctness FAIL checks=%u reason=%s\n", checks, error.what()); return 1; }
}
