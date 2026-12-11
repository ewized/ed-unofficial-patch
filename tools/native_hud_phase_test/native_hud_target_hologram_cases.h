#pragma once

#include "target_hologram_icb_cases.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>

namespace native_hud_target_hologram {
namespace hud = edvr::native_hud_phase;
namespace holo = edvr::ui_holo_remap;

using Rgba = std::array<float, 4>;
static_assert(sizeof(Rgba) == 16, "R32G32B32A32_FLOAT texel and DXBC float4 constant row");
using Image = std::vector<Rgba>;
using Shift = std::array<int, 2>;
constexpr unsigned kSize = 64, kDense = 3;
constexpr int kFirst = 12, kEnd = 52, kProbeX = 20, kProbeY = 36;
constexpr float kBlank = -8.0f;
constexpr float kAlphaTolerance = .002f, kRgbTolerance = .012f;
constexpr float kHeightX = .10f, kHeightY = .07f, kAlphaScale = .10f, kOpacity = .75f;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void requireD3D(HRESULT result, const char* reason) {
    if (FAILED(result)) {
        std::printf("target hologram HRESULT 0x%08lX\n", static_cast<unsigned long>(result));
        throw std::runtime_error(reason);
    }
}

std::vector<BYTE> load(const char* path, uint64_t hash) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error(std::string("target hologram fixture unavailable: ") + path);
    std::vector<BYTE> code{std::istreambuf_iterator<char>(file), {}};
    require(!file.bad() && !code.empty() && holo::hash(code.data(), code.size()) == hash,
            "target hologram fixture DXBC identity");
    return code;
}

template<class T>
ComPtr<ID3D11Buffer> buffer(Rig& r, UINT binding, const T& initial) {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(sizeof(initial));
    desc.BindFlags = binding;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    const D3D11_SUBRESOURCE_DATA data{&initial, 0, 0};
    ComPtr<ID3D11Buffer> result;
    requireD3D(r.dev->CreateBuffer(&desc, &data, &result), "target hologram fixture buffer");
    return result;
}

D3D11_TEXTURE2D_DESC textureDesc(UINT size, DXGI_FORMAT format) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = size;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = format;
    return desc;
}

template<class T>
ComPtr<ID3D11ShaderResourceView> texture(Rig& r, UINT size, DXGI_FORMAT format, const T* values) {
    auto desc = textureDesc(size, format);
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    const D3D11_SUBRESOURCE_DATA data{values, static_cast<UINT>(size * sizeof(T)), 0};
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    requireD3D(r.dev->CreateTexture2D(&desc, &data, &tex), "target hologram fixture material texture");
    requireD3D(r.dev->CreateShaderResourceView(tex.Get(), nullptr, &srv), "target hologram fixture SRV");
    return srv;
}

struct Target {
    UINT width;
    ComPtr<ID3D11Texture2D> color, stage;
    ComPtr<ID3D11RenderTargetView> view;

    Target(Rig& r, UINT size) : width(size) {
        auto desc = textureDesc(size, DXGI_FORMAT_R32G32B32A32_FLOAT);
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        requireD3D(r.dev->CreateTexture2D(&desc, nullptr, &color), "target hologram float target");
        requireD3D(r.dev->CreateRenderTargetView(color.Get(), nullptr, &view), "target hologram float RTV");
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        requireD3D(r.dev->CreateTexture2D(&desc, nullptr, &stage), "target hologram staging texture");
    }

    Image draw(Rig& r) const {
        auto* c = r.ctx.Get();
        auto* rtv = view.Get();
        const Rgba clear{kBlank, kBlank, kBlank, kBlank};
        const D3D11_VIEWPORT viewport{0, 0, float(width), float(width), 0, 1};
        const D3D11_RECT scissor{0, 0, LONG(width), LONG(width)};
        c->RSSetViewports(1, &viewport);
        c->RSSetScissorRects(1, &scissor);
        c->ClearRenderTargetView(rtv, clear.data());
        c->OMSetRenderTargets(1, &rtv, nullptr);
        c->DrawIndexed(6, 0, 0);
        c->OMSetRenderTargets(0, nullptr, nullptr);

        Image image(size_t(width) * width);
        c->CopyResource(stage.Get(), color.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        requireD3D(c->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &mapped), "target hologram readback");
        for (UINT y = 0; y < width; ++y)
            std::memcpy(image.data() + size_t(y) * width,
                        static_cast<const BYTE*>(mapped.pData) + size_t(y) * mapped.RowPitch,
                        width * sizeof(Rgba));
        c->Unmap(stage.Get(), 0);
        return image;
    }
};

bool occluded(int x, int y) {
    // All fixture camera shifts preserve x+2*y, so the original t1 can
    // be bound unmodified for both native destination and phase replay.
    const int band = x + 2 * y;
    return (band >= 80 && band < 89) || (band >= 140 && band < 146);
}

ComPtr<ID3D11ShaderResourceView> linearDepth(Rig& r) {
    std::vector<float> data(kSize * kSize);
    for (int y = 0; y < int(kSize); ++y)
        for (int x = 0; x < int(kSize); ++x)
            data[size_t(y) * kSize + x] = occluded(x, y) ? .75f : 3.0f;
    return texture(r, kSize, DXGI_FORMAT_R32_FLOAT, data.data());
}

struct Phase {
    unsigned multiplier, frame;
    Shift delta;
    hud::MatrixConstants transform{};
};

Phase makePhase(unsigned multiplier, unsigned frame) {
    // A=(-.75,-.375,0), B=(0,0,0) with the same symmetric lens. A quad at
    // positive lighting Z=2 moves by (+12,-6) game pixels from B to A.
    // Each scheduled destination lands on integer game-pixel translations.
    const int remaining = int(multiplier - frame);
    Phase phase{multiplier, frame, {12 * remaining / int(multiplier), -6 * remaining / int(multiplier)}};
    hud::Endpoints endpoints;
    endpoints.generation = endpoints.referenceGeneration = endpoints.previousSequence = 1;
    endpoints.currentSequence = 2;
    endpoints.verifiedPhysicalViews = true;
    auto& a = endpoints.previous[0];
    auto& b = endpoints.current[0];
    b.orientation[3] = 1;
    constexpr float kFov45 = .7853981633974483f;
    b.fov[0] = b.fov[3] = -kFov45;
    b.fov[1] = b.fov[2] = kFov45;
    a = b;
    a.position[0] = -.75f;
    a.position[1] = -.375f;
    hud::DrawGeometry draw;
    draw.eye = 0;
    draw.generation = draw.referenceGeneration = 1;
    draw.sequence = 2;
    draw.gameEye.orientation.w = 1;
    draw.tangents = {-1, 1, -1, 1};
    draw.verifiedGeometry = draw.clipWIsMetres = draw.verifiedProjection = true;
    draw.attachment = hud::Attachment::ReferenceSpace;
    draw.depth = hud::Depth::PreserveNdc;
    hud::Mapping map;
    require(hud::prepare(draw, endpoints, multiplier, frame, map) == hud::Refusal::None &&
            hud::affineRasterMatrix(map, phase.transform.row), "target hologram production phase matrix");
    return phase;
}

struct Material {
    enum Control { Main, ReverseNormalBasis, OtherPaletteRow, Count };
    std::array<ComPtr<ID3D11ShaderResourceView>, 2> paletteIndex;
    ComPtr<ID3D11ShaderResourceView> lighting, height, palette;

    explicit Material(Rig& r) {
        Image normals(kSize * kSize), terrain(kSize * kSize);
        for (unsigned y = 0; y < kSize; ++y) {
            for (unsigned x = 0; x < kSize; ++x) {
                const float normalLight = .25f + .5f * (float(x) + .5f) / kSize;
                const float relief = 1.0f + kHeightX * float(x) + kHeightY * float(y);
                normals[y * kSize + x].fill(normalLight);
                terrain[y * kSize + x].fill(relief);
            }
        }
        constexpr DXGI_FORMAT rgba = DXGI_FORMAT_R32G32B32A32_FLOAT;
        lighting = texture(r, kSize, rgba, normals.data());
        height = texture(r, kSize, rgba, terrain.data());
        const Rgba tint{.8f, .3f, .15f, .4f};
        palette = texture(r, 1, rgba, &tint);
        // Indices 5 and 4 both select b2[8] but dp4 reads ICB rows 1 and 0.
        const Rgba index5{5.0f / 255.0f, 0, 0, 0}, index4{4.0f / 255.0f, 0, 0, 0};
        paletteIndex[0] = texture(r, 1, rgba, &index5);
        paletteIndex[1] = texture(r, 1, rgba, &index4);
    }

    void bind(Rig& r, Control control, ID3D11ShaderResourceView* depth) const {
        // Exact PS bindings from the two disassemblies. t0 exposure and t6
        // overlays stay disabled. Zero b2[19].zw keeps E6E2's glitch offsets
        // neutral for these UVs. t3 samples the material's projected lighting
        // basis and t4 supplies center height plus the eight Sobel neighbors.
        std::array<Rgba, 23> b2{};
        b2[1] = {0, 0, .25f, .25f};
        b2[8] = {.05f, 1.5f, 0, 0};
        b2[13] = {.125f, 1, 0, 0};
        b2[14] = {.24f, .12f, .08f, 0};
        b2[15] = {.32f, .28f, .12f, 1};
        b2[16] = {.5f, 0, 1, 0};
        b2[17][0] = control == ReverseNormalBasis ? -1.0f : 1.0f;
        b2[18] = {.0625f, .0625f, .5f, .5f};
        b2[19] = {1, .125f, 0, 0};
        b2[20][3] = 1;
        b2[21] = {1e6f, 1, kAlphaScale, kOpacity};
        b2[22][0] = 1;
        auto constants = buffer(r, D3D11_BIND_CONSTANT_BUFFER, b2);
        auto* b = constants.Get();
        r.ctx->PSSetConstantBuffers(2, 1, &b);
        ID3D11ShaderResourceView* resources[]{nullptr, depth, palette.Get(), lighting.Get(),
                                            height.Get(), paletteIndex[control == OtherPaletteRow].Get(), nullptr};
        r.ctx->PSSetShaderResources(0, 7, resources);
    }
};

struct Program {
    hud::Pair pair;
    ComPtr<ID3D11VertexShader> generatedVs;
    ComPtr<ID3D11PixelShader> stockPs, generatedPs;

    Program(Rig& r, const std::vector<BYTE>& vs, const std::vector<BYTE>& ps, uint64_t psHash) {
        requireD3D(r.dev->CreatePixelShader(ps.data(), ps.size(), nullptr, &stockPs), "target hologram stock PS");
        hud::DrawContract contract;
        contract.knownTargetHologramIcb = true;
        contract.verifiedVsHash = holo::kVs;
        contract.verifiedPsHash = psHash;
        contract.directVsPsSingleSampleTriangles = contract.sourceDepthUnbiasedInsideClip = true;
        contract.clipWConventionConfirmed = contract.rawGameShadersAndOriginalViewport = true;
        contract.affineRasterNoDepth = contract.discardInvalidSourceClip = contract.manualDepth = true;
        contract.originalDepthStencilTestsDisabled = contract.originalStencilDisabled = true;
        contract.readOnlySingleSampleDepthNoBias = true;
        contract.depthSrvFormat = DXGI_FORMAT_R32_FLOAT;
        std::string why;
        if (!hud::patchPair(vs.data(), vs.size(), ps.data(), ps.size(), contract, pair, why))
            throw std::runtime_error("target hologram production patchPair: " + why);
        require(pair.psCbRows == 3 && pair.psDepthSrv >= 7 && pair.psDepthSrv < 128 && pair.vsCb >= 2 &&
                pair.vsCb < 14 && pair.psCb < 14 && pair.psCb != 1 && pair.psCb != 2,
                "target hologram private slots preserve original material bindings");
        requireD3D(r.dev->CreateVertexShader(pair.vs.data(), pair.vs.size(), nullptr, &generatedVs),
                   "target hologram production phase VS");
        requireD3D(r.dev->CreatePixelShader(pair.ps.data(), pair.ps.size(), nullptr, &generatedPs),
                   "target hologram production phase PS");
    }
};

struct Fixture {
    Rig& r;
    Target base, dense;
    Material material;
    ComPtr<ID3D11VertexShader> stockVs;
    ComPtr<ID3D11ShaderResourceView> depthB;
    ComPtr<ID3D11Buffer> vsDraw;

    Fixture(Rig& rig, const std::vector<BYTE>& vs) : r(rig), base(r, kSize), dense(r, kSize * kDense),
                                                  material(r), depthB(linearDepth(r)) {
        auto* c = r.ctx.Get();
        requireD3D(r.dev->CreateVertexShader(vs.data(), vs.size(), nullptr, &stockVs), "target hologram stock VS");
        const D3D11_INPUT_ELEMENT_DESC input[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        ComPtr<ID3D11InputLayout> layout;
        requireD3D(r.dev->CreateInputLayout(input, 2, vs.data(), vs.size(), &layout), "target hologram stock input layout");
        const float vertices[][5] = {
            {-.625f, .625f, 0, .1875f, .1875f}, {.625f, .625f, 0, .8125f, .1875f},
            {-.625f, -.625f, 0, .1875f, .8125f}, {.625f, -.625f, 0, .8125f, .8125f},
        };
        const uint16_t indices[]{0, 1, 2, 2, 1, 3};
        const auto vertex = buffer(r, D3D11_BIND_VERTEX_BUFFER, vertices);
        const auto index = buffer(r, D3D11_BIND_INDEX_BUFFER, indices);
        auto* vb = vertex.Get();
        const UINT stride = sizeof(vertices[0]), offset = 0;
        c->IASetInputLayout(layout.Get());
        c->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        c->IASetIndexBuffer(index.Get(), DXGI_FORMAT_R16_UINT, 0);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->RSSetState(r.raster.Get());
        c->OMSetDepthStencilState(r.dsOff.Get(), 0);
        c->OMSetBlendState(nullptr, nullptr, ~0u);
        ID3D11SamplerState* samplers[]{r.mipSampler.Get(), r.mipSampler.Get(), r.gameSampler.Get()};
        c->PSSetSamplers(0, 3, samplers);

        // The raw VS has no structured buffer. b0[9..11] constructs the
        // lighting position. b1[269..272] projects it and leaves it intact for
        // the material. Keep geometry, UVs and lighting space fixed while
        // changing the native reference camera in the original projection.
        std::array<Rgba, 12> b0{};
        b0[9][0] = b0[10][1] = 2;
        b0[11][3] = 2;
        vsDraw = buffer(r, D3D11_BIND_CONSTANT_BUFFER, b0);
    }

    Image draw(const Program& program, Material::Control control, float sceneZ, Shift shift,
               const Phase* phase = nullptr, unsigned density = 1,
               bool omitRadiusCorrection = false) const {
        auto* c = r.ctx.Get();
        std::array<Rgba, 273> vsScene{};
        vsScene[269][0] = vsScene[270][1] = 1;
        vsScene[271] = {0, 0, .5f, 1};
        vsScene[272] = {float(shift[0]) / 16, float(-shift[1]) / 16, 0, 0};
        const auto vcb = buffer(r, D3D11_BIND_CONSTANT_BUFFER, vsScene);
        ID3D11Buffer* vertexBindings[]{vsDraw.Get(), vcb.Get()};
        c->VSSetConstantBuffers(0, 2, vertexBindings);

        std::array<Rgba, 279> psScene{};
        psScene[61][1] = psScene[84][2] = psScene[90][1] = psScene[278][2] = 1;
        psScene[85][0] = psScene[86][1] = psScene[87][2] = 1;
        psScene[120][2] = sceneZ;
        const auto pcb = buffer(r, D3D11_BIND_CONSTANT_BUFFER, psScene);
        auto* scene = pcb.Get();
        c->PSSetConstantBuffers(1, 1, &scene);
        material.bind(r, control, depthB.Get());

        c->VSSetShader(phase ? program.generatedVs.Get() : stockVs.Get(), nullptr, 0);
        c->PSSetShader(phase ? program.generatedPs.Get() : program.stockPs.Get(), nullptr, 0);
        if (phase) {
            hud::ViewportConstants viewport;
            require(hud::viewportConstants(0, 0, kSize, kSize, 0, 1, viewport) &&
                    hud::manualDepthConstants(D3D11_COMPARISON_ALWAYS, false, kSize, kSize, viewport),
                    "target hologram original-B viewport and depth bounds");
            require(hud::hologramReliefConstants(float(density), float(density), viewport) &&
                    viewport.scale[3] == float(density), "target hologram production radius packing");
            if (omitRadiusCorrection) viewport.scale[3] = 1;
            const auto matrix = buffer(r, D3D11_BIND_CONSTANT_BUFFER, phase->transform);
            const auto viewportCb = buffer(r, D3D11_BIND_CONSTANT_BUFFER, viewport);
            auto* transform = matrix.Get();
            auto* raster = viewportCb.Get();
            c->VSSetConstantBuffers(program.pair.vsCb, 1, &transform);
            c->PSSetConstantBuffers(program.pair.psCb, 1, &raster);
        }
        return (density == 1 ? base : dense).draw(r);
    }
};

float alphaFor(float sceneZ, float radiusFactor) {
    // The opposite Sobel lobes each sum to 1/2. An affine height ramp with
    // one texel per game pixel gives exactly radius*(heightX,heightY).
    return 32.0f * std::hypot(kHeightX, kHeightY) * std::max(sceneZ, 1.0f) *
           radiusFactor * kAlphaScale * kOpacity;
}

float error(float actual, float expected) {
    return std::isfinite(actual) && std::isfinite(expected) ? std::fabs(actual - expected) : std::numeric_limits<float>::infinity();
}

struct Comparison {
    float rgb = 0, alpha = 0, analyticAlpha = 0;
    size_t covered = 0;
    bool coverage = true;
};

Comparison compare(const Image& actual, unsigned density, Shift shift, const Image& reference,
                   Shift referenceShift, float alpha, bool rgbExpected) {
    Comparison result;
    const unsigned width = kSize * density;
    for (unsigned y = 0; y < width; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const int sx = int(x / density) - shift[0], sy = int(y / density) - shift[1];
            const auto& rgba = actual[size_t(y) * width + x];
            const bool visible = sx >= kFirst && sx < kEnd && sy >= kFirst && sy < kEnd && !occluded(sx, sy);
            if (!visible) {
                result.coverage &= rgba == Rgba{kBlank, kBlank, kBlank, kBlank};
                continue;
            }
            ++result.covered;
            result.coverage &= std::all_of(rgba.begin(), rgba.end(), [](float c) { return std::isfinite(c); }) &&
                rgba[3] > 0 && rgba[3] < 1;
            result.analyticAlpha = std::max(result.analyticAlpha, error(rgba[3], alpha));
            // At 3x, the center of each 3x3 block is at the same screen
            // position as the original pixel center. Check every dense pixel's
            // coverage and relief, and compare RGBA at all common centers.
            if (x % density != density / 2 || y % density != density / 2) continue;
            const auto& expected = reference[size_t(sy + referenceShift[1]) * kSize + sx + referenceShift[0]];
            if (rgbExpected) {
                for (unsigned c = 0; c < 3; ++c)
                    result.rgb = std::max(result.rgb, error(rgba[c], expected[c]));
                result.alpha = std::max(result.alpha, error(rgba[3], expected[3]));
            } else {
                result.alpha = std::max(result.alpha, error(rgba[3], expected[3] / density));
            }
        }
    }
    // The two depth bands occlude 180 and 36 game pixels of the 40x40 quad.
    result.coverage &= result.covered == (1600 - 180 - 36) * density * density;
    return result;
}

void checkComparison(const Comparison& result, const char* what) {
    if (!result.coverage || result.rgb > kRgbTolerance || result.alpha > kAlphaTolerance ||
        result.analyticAlpha > kAlphaTolerance) {
        std::printf("target hologram %s coverage=%u rgb_error=%.6g alpha_error=%.6g oracle_error=%.6g\n",
                    what, unsigned(result.coverage), result.rgb, result.alpha, result.analyticAlpha);
        phaseCheck(false, what);
    } else {
        phaseCheck(true, what);
    }
}

void checkMaterial(const std::array<Image, Material::Count>& images, unsigned density, Shift shift) {
    const auto pixel = [&](Material::Control control, int x) -> const Rgba& {
        const auto center = [density](int coord) { return unsigned(coord) * density + density / 2; };
        return images[control][size_t(center(kProbeY + shift[1])) * kSize * density + center(x + shift[0])];
    };
    const auto& left = pixel(Material::Main, kProbeX);
    const auto& right = pixel(Material::Main, 43);
    const auto& leftFlip = pixel(Material::ReverseNormalBasis, kProbeX);
    const auto& rightFlip = pixel(Material::ReverseNormalBasis, 43);
    const auto& otherRow = pixel(Material::OtherPaletteRow, kProbeX);
    phaseCheck(leftFlip[0] - left[0] > .01f && right[0] - rightFlip[0] > .01f &&
               error(leftFlip[3], left[3]) <= kAlphaTolerance && error(rightFlip[3], right[3]) <= kAlphaTolerance,
               "target hologram reversing the material normal basis reverses directional RGB response at fixed alpha");
    phaseCheck(left[0] - otherRow[0] > .006f && error(left[3], otherRow[3]) <= kAlphaTolerance,
               "target hologram relative ICB row changes RGB at fixed alpha");
}

void run(Rig& r, const char* vsPath) {
    hud::ViewportConstants packed;
    require(hud::hologramReliefConstants(2, 8, packed) && packed.scale[3] == 4,
            "target hologram unequal-axis radius packing uses the geometric mean");
    const auto vs = load(vsPath, holo::kVs);
    Fixture fixture(r, vs);
    require(holo::depthSource(fixture.depthB.Get(), kSize, kSize) &&
            !holo::depthSource(fixture.depthB.Get(), kSize * kDense, kSize * kDense),
            "target hologram t1 must match the source target, not the phase layer");
    float worstRgb = 0, worstAlpha = 0;
    size_t commonCenters = 0;
    const Phase phases[]{makePhase(2, 1), makePhase(3, 1), makePhase(3, 2)};
    struct PixelFixture { const char* path; uint64_t hash; };
    constexpr PixelFixture programs[] = {
        {"tools/ui_holo_test/fixtures/ps_F98A4172A82672DD.dxbc", 0xF98A4172A82672DDull},
        {"tools/ui_holo_test/fixtures/ps_E6E29EE4A860F7BE.dxbc", 0xE6E29EE4A860F7BEull},
    };
    const std::vector<BYTE> shaders[]{load(programs[0].path, programs[0].hash),
                                      load(programs[1].path, programs[1].hash)};
    const unsigned parserChecks = target_hologram_icb_cases::runCpu(vs, shaders[0], shaders[1]);
    std::printf("target hologram DXBC parser: %u checks passed\n", parserChecks);
    for (size_t programIndex = 0; programIndex < std::size(programs); ++programIndex) {
        const auto& pixel = programs[programIndex];
        const Program program(r, vs, shaders[programIndex], pixel.hash);
        auto* manualDepth = fixture.depthB.Get(); // in-bounds t1; hardware depth test is disabled
        r.ctx->PSSetShaderResources(program.pair.psDepthSrv, 1, &manualDepth);
        for (float sceneZ : {.5f, 1.25f}) {
            const float nativeAlpha = alphaFor(sceneZ, 1);
            std::array<Image, Material::Count> source;
            for (unsigned i = 0; i < Material::Count; ++i)
                source[i] = fixture.draw(program, Material::Control(i), sceneZ, {});
            checkMaterial(source, 1, {});
            for (const auto& phase : phases) {
                std::array<Image, Material::Count> reference, gameDensity, dense;
                std::printf("target hologram PS=%016llX %ux phase=%u z=%.2f\n",
                            static_cast<unsigned long long>(pixel.hash), phase.multiplier, phase.frame, sceneZ);
                for (unsigned i = 0; i < Material::Count; ++i) {
                    const auto control = Material::Control(i);
                    reference[i] = fixture.draw(program, control, sceneZ, phase.delta);
                    gameDensity[i] = fixture.draw(program, control, sceneZ, {}, &phase);
                    dense[i] = fixture.draw(program, control, sceneZ, {}, &phase, kDense);
                    checkComparison(compare(reference[i], 1, phase.delta, source[i], {}, nativeAlpha, true),
                                    "target hologram native destination preserves source-B RGBA after translation");
                    checkComparison(compare(gameDensity[i], 1, phase.delta, reference[i], phase.delta, nativeAlpha, true),
                                    "target hologram 1x generated phase matches same-pose native RGBA");
                    const auto comparison = compare(dense[i], kDense, phase.delta,
                                                    reference[i], phase.delta, nativeAlpha, true);
                    checkComparison(comparison, "target hologram 3x generated phase matches native RGBA and Sobel alpha");
                    worstRgb = std::max(worstRgb, comparison.rgb);
                    worstAlpha = std::max(worstAlpha, comparison.alpha);
                    commonCenters += comparison.covered / (kDense * kDense);
                }
                checkMaterial(reference, 1, phase.delta);
                checkMaterial(gameDensity, 1, phase.delta);
                checkMaterial(dense, kDense, phase.delta);

                const auto uncorrected = fixture.draw(program, Material::Main, sceneZ, {},
                                                      &phase, kDense, true);
                const auto bad = compare(uncorrected, kDense, phase.delta, reference[Material::Main], phase.delta,
                                         nativeAlpha / kDense, false);
                checkComparison(bad, "target hologram omitting radius correction reduces alpha by the raster density");
                const size_t probe = (size_t(kProbeY + phase.delta[1]) * kDense + 1) * kSize * kDense +
                                     (size_t(kProbeX + phase.delta[0]) * kDense + 1);
                phaseCheck(dense[Material::Main][probe][3] - uncorrected[probe][3] > .15f &&
                           error(dense[Material::Main][probe][0], uncorrected[probe][0]) > .04f,
                           "target hologram radius negative control changes both RGB and alpha");
                std::printf("target hologram alpha oracle %.5f native %.5f phase density=3 %.5f without radius %.5f\n",
                            nativeAlpha, reference[Material::Main][size_t(kProbeY + phase.delta[1]) * kSize + kProbeX + phase.delta[0]][3],
                            dense[Material::Main][probe][3], uncorrected[probe][3]);
            }
        }
        ID3D11ShaderResourceView* clear = nullptr;
        r.ctx->PSSetShaderResources(program.pair.psDepthSrv, 1, &clear);
    }
    std::printf("target hologram dense comparison: %zu common pixel centers, max RGB error %.6g, max alpha error %.6g\n",
                commonCenters, worstRgb, worstAlpha);
}
} // namespace native_hud_target_hologram
