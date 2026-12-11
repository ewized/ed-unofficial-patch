#pragma once
#include "holo_families.h"

// Restricted VS/PS SM5 pair for re-rasterizing the
// original HUD material in a phase projection. No runtime hook or Off route.
// Container/checksum/signature ownership stays in dxbc_container.h; operand
// boundaries and indices stay in dxbc_skin_clone.h. Unknown forms decline.
#include "dxbc_container.h"
#include "dxbc_skin_clone.h"
#include "ui_holo_remap.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iterator>

namespace edvr {
namespace native_hud_phase {

constexpr char kClipSemantic[] = "EDVRHUDSOURCECLIP";

// Bind four row vectors at the returned VS slot. Output clip[i] = dot(row[i],
// RAW original clip). Caller supplies B-jitter removal plus the unjittered
// phase transform and sets phase g_draw.jx/jy=0; caller owns physical poses.
// affineRasterNoDepth exports RAW clip first, substitutes z=1, then uses
// rows 0/1/3 on (clipX,clipY,1,clipW). Raster Z is .5*targetW; row 2 is ignored.
// The old RAW-clip matrix mode remains available when this flag is false.
struct MatrixConstants { float row[4][4]; };
// Bind at the returned PS slot. For original draw viewport (X,Y,W,H,min,max):
// scale = (W/2,-H/2,max-min,0), bias = (X+W/2,Y+H/2,min,0).
// The position map uses the original viewport. For the exact target-hologram
// material, scale.w holds the phase layer's raster density relative to it.
// Input PS must be the RAW original from flatProbeShaderLookup/CrossProfile,
// temporarily overriding ui_holo_remap after beginInner. No second UI remap.
struct ViewportConstants {
    float scale[4]; float bias[4];
    // Row 2: float(D3D11_COMPARISON_FUNC), enable 0/1, depth SRV width, height.
    // Used only by manualDepth variants. Raw-matrix/no-depth variants need 2 rows.
    float depthTest[4]{};
    // Row 3: exact uint comparison, reference, read mask, enable. Dimensions
    // come from depthTest.zw even when the manual depth comparison is disabled.
    uint32_t stencilTest[4]{};
};
static_assert(sizeof(MatrixConstants) == 64 && sizeof(ViewportConstants) == 64, "float4 CB layout");

// Facts bytecode cannot establish. The first four fields are required. The source depth contract
// excludes depth bias/clamp and requires a source fragment inside clip planes;
// pipeline must be direct VS->PS, single-sample triangles, center interpolation.
// Preserved instructions do not imply unchanged screen-space derivatives.
struct DrawContract {
    bool directVsPsSingleSampleTriangles = false;
    bool sourceDepthUnbiasedInsideClip = false;
    bool clipWConventionConfirmed = false;
    bool rawGameShadersAndOriginalViewport = false;
    bool originalDepthStencilTestsDisabled = false;
    bool affineRasterNoDepth = false; // explicitly attests phase hardware depth AND stencil disabled
    bool discardInvalidSourceClip = false; // positive finite W and 0 <= RAW Z <= W
    bool manualDepth = false;
    bool originalStencilDisabled = false;
    bool readOnlySingleSampleDepthNoBias = false;
    // D24 is unsupported: hardware quantizes incoming depth before comparison.
    uint32_t depthSrvFormat = 0; // R32_FLOAT (41) or R32_FLOAT_X8X24 (21)
    // Explicit attestation: source front AND back use EQUAL, every stencil
    // operation is KEEP, and StencilWriteMask is zero. Other states refuse in
    // the caller before setting this flag. No source stencil is ever written.
    bool manualStencil = false;
    uint32_t stencilSrvFormat = 0; // X32_G8X24_UINT (22)
    // Explicit opt-in for exact VS94: retain the denominator computed by its
    // bound cb0[7]. No units/metric validity are inferred from the shader name.
    bool knownVs94SavedDenominator = false;
    // Runtime must verify v1/POSITION0.xyz is PER_INSTANCE_DATA in the captured
    // input layout, with cb0[7] fixed for the draw. Unequal per-vertex W is NOT
    // supported: metricization otherwise changes original material interpolation.
    bool vs94DenominatorConstantPerPrimitive = false;
    uint64_t verifiedVsHash = 0; // existing shader-cache/fnv1a64 owner; required for pinned recipes
    uint64_t verifiedPsHash = 0; // original PS hash from the same owner
    // Opt in only for the exact target-hologram phase recipe.
    bool knownTargetHologramIcb = false;
};
struct Pair {
    std::vector<BYTE> vs, ps;
    uint32_t vsCb = ~0u, psCb = ~0u, varying = ~0u;
    uint32_t psDepthSrv = ~0u, psCbRows = 0;
    uint32_t psStencilSrv = ~0u;
    uint64_t metricRecipeHash = 0; // original vertex shader hash when the pinned recipe is applied
};

namespace detail {
namespace dc = dxbc_container;
namespace op = dxbc_skin_detail;
constexpr uint32_t kIsgn = 0x4e475349u, kOsgn = 0x4e47534fu;
constexpr uint32_t kShex = 0x58454853u, kShdr = 0x52444853u;
constexpr uint32_t kVs = 0x10050u, kPs = 0x50u;

inline void need(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
inline bool programTag(uint32_t tag) { return tag == kShex || tag == kShdr; }
inline std::vector<uint32_t> words(const std::vector<BYTE>& b) {
    need(b.size() % 4 == 0, "unaligned program");
    std::vector<uint32_t> t(b.size() / 4);
    std::memcpy(t.data(), b.data(), b.size());
    return t;
}
inline std::vector<BYTE> bytes(std::vector<uint32_t> t) {
    t.at(1) = static_cast<uint32_t>(t.size());
    std::vector<BYTE> b(t.size() * 4);
    std::memcpy(b.data(), t.data(), b.size());
    return b;
}

// Add opcode roles, never another operand decoder. Multi-destination, calls,
// Switch, relative indices, indexable temps and unknown opcodes decline.
// Balanced PS LOOP/BREAKC/ENDLOOP material control flow is preserved unchanged.
struct Roles {
    uint32_t opcode; bool dst; unsigned operands;
    unsigned destinations = dst ? 1u : 0u;
};
inline Roles shape(uint32_t code) {
    if (const auto* s = op::shapeOf(code)) return {s->opcode, s->dst, s->operands};
    switch (code) {
    case 11: case 12: case 26: case 27: case 28: case 40: case 47:
    case 59: case 64: case 65: case 66: case 67: case 68: case 75:
    case 122: case 123: case 124: case 125: case 130: case 131:
    case 134: case 135: case 136: case 137: case 141:
        return {code, true, 2};
    case 14: case 15: case 24: case 29: case 33: case 34: case 36: case 37:
    case 42: case 45: case 49: case 51: case 52: case 57: case 60:
    case 61: case 80: case 83: case 84: case 87: case 165:
        return {code, true, 3};
    case 46: case 69: case 82: case 109: case 139: return {code, true, 4};
    case 70: case 71: case 72: case 74: return {code, true, 5};
    case 73: return {code, true, 6};
    case 77: return {code, true, 3, 2}; // SINCOS: two destinations (possibly NULL), one source
    case 2: return {code, false, 0}; // unconditional PS break
    case 13: return {code, false, 1}; // discard
    case 58: case 62: return {code, false, 0}; // nop / ret
    default: throw std::runtime_error("unsupported opcode " + std::to_string(code));
    }
}

struct Shader {
    bool vertex = false;
    std::vector<dc::Chunk> chunks;
    std::vector<dc::SignatureElement> in, out;
    std::vector<uint32_t> t;
    std::vector<op::Instr> body;
    std::array<uint32_t, 32> inputMask{}, outputMask{};
    std::array<bool, 14> cb{};
    std::array<bool, 128> srv{};
    bool writesDepth = false;
    uint32_t position = ~0u, temps = 0;
    size_t tempsAt = 0, firstExec = 0, lastInputEnd = 0, lastOutputEnd = 0;
    size_t cbInsert = 0;
};

struct TargetHologramIcbRecipe {
    // DWORD offsets from the SM5 program header.
    size_t indexMaskAt, lookupAt;
    uint32_t indexTemp, valueTemp;
};

// Both original materials mask TEMP.z to the ICB's four rows, then consume
// that index as the final source of DP4. The tuned recipes pin both sites.
constexpr TargetHologramIcbRecipe kTargetHologramIcbF98A{935, 1043, 4, 2};
constexpr TargetHologramIcbRecipe kTargetHologramIcbE6E2{1185, 1293, 2, 4};

// Recognize the exact DP4 and prove the nested TEMP index remains in range.
// Every intervening instruction must be a straight-line full write to another
// TEMP. The other instructions and their operand boundaries come from the
// shared decoders. This match supplies the three known operand spans of DP4.
inline op::Instr targetHologramIcbLookup(const Shader& s, size_t at, uint32_t len,
                                         const TargetHologramIcbRecipe& recipe) {
    const uint32_t lookup[] = {
        0x08000011u, 0x00100022u, 0, 0x00100e46u, recipe.valueTemp,
        0x00909e46u, 0x0010002au, recipe.indexTemp, // icb[TEMP.z].xyzw, relative only
    };
    need(len == std::size(lookup) && std::equal(std::begin(lookup), std::end(lookup), s.t.begin() + at) &&
         recipe.indexTemp < s.temps, "target hologram relative ICB operand shape or range");
    const uint32_t indexMask[] = {
        0x0a000001u, 0x001000c2u, recipe.indexTemp, 0x00100556u, 0, 0x00004002u, 0, 0, 3, 1,
    };
    auto mask = std::find_if(s.body.begin(), s.body.end(), [&](const op::Instr& in) {
        return in.at == recipe.indexMaskAt;
    });
    need(mask != s.body.end() && mask->length == std::size(indexMask) &&
         std::equal(std::begin(indexMask), std::end(indexMask), s.t.begin() + mask->at),
         "target hologram ICB index mask");
    for (auto between = std::next(mask); between != s.body.end(); ++between) {
        need(between->opcode == op::kMul || between->opcode == op::kMad,
             "target hologram ICB index flow");
        const size_t dst = between->operand.front();
        need(s.t[dst] == 0x001000f2u && s.t[op::indexWordAt(s.t, dst)] != recipe.indexTemp,
             "target hologram ICB index overwritten");
    }
    return {at, len, op::kDp4, {at + 1, at + 3, at + 5}, {2, 2, 3}};
}

// Signature occupancy is checked against declarations below; no packed
// neighbor may share the position register that gets replaced as a whole.
inline void signatureMasks(const std::vector<dc::SignatureElement>& sig,
                           std::array<uint32_t, 32>& masks, bool rasterPorts) {
    for (size_t i = 0; i < sig.size(); ++i) {
        const auto& e = sig[i];
        for (size_t j = 0; j < i; ++j)
            need(!(dc::equalName(e.name, sig[j].name.c_str()) && e.semanticIndex == sig[j].semanticIndex),
                 "duplicate signature semantic");
        if (!rasterPorts && (e.registerIndex == ~0u || dc::startsWithName(e.name, "SV_DEPTH") ||
                             dc::equalName(e.name, "SV_COVERAGE"))) continue; // special PS export
        need(e.registerIndex < 32 && (e.masks & 15u) != 0 && (e.masks & ~0x0f0fu) == 0,
             "signature register or mask");
        need(!(masks[e.registerIndex] & e.masks & 15u), "overlapping signature ports");
        masks[e.registerIndex] |= e.masks & 15u;
    }
}

// Read a declaration's sole operand with the shared operand parser; trailing
// words are declaration metadata, never scanned as potential operands.
inline size_t declOperand(const Shader& s, size_t at, uint32_t len, uint32_t tail) {
    need(!(s.t[at] >> 31) && len > 1 + tail, "extended declaration");
    const size_t n = op::operandLength(s.t, at + 1, at + len);
    need(n + 1 + tail == len && !(s.t[at + 1] >> 31), "declaration operand shape");
    return at + 1;
}

inline Shader inspect(const void* data, size_t size, bool vertex, bool pinnedSincos = false,
                      const TargetHologramIcbRecipe* targetHologram = nullptr) {
    need(!targetHologram || !vertex, "target hologram ICB requires a pixel shader");
    Shader s;
    s.vertex = vertex;
    const auto chunks = dc::parseContainer(data, size, vertex ? kVs : kPs);
    bool inSeen = false, outSeen = false;
    for (const auto& c : chunks) {
        if (c.tag == kIsgn) {
            need(!inSeen, "duplicate ISGN"); inSeen = true; s.in = dc::parseSignature(c.bytes);
        } else if (c.tag == kOsgn) {
            need(!outSeen, "duplicate OSGN"); outSeen = true; s.out = dc::parseSignature(c.bytes);
        } else if (programTag(c.tag)) {
            s.t = words(c.bytes);
        } else {
            // These describe original program metadata and must not lie about
            // added ports/CBs/temps. Runtime reflection of new CBs is not provided.
            need(c.tag == 0x46454452u || c.tag == 0x54415453u || // RDEF / STAT
                 c.tag == 0x47424453u || c.tag == 0x42445053u,   // SDBG / SPDB
                 "unsupported container chunk");
            continue;
        }
        s.chunks.push_back(c);
    }
    need(inSeen && outSeen, "missing ISGN or OSGN");
    signatureMasks(s.in, s.inputMask, true);
    signatureMasks(s.out, s.outputMask, vertex);
    const auto& ports = vertex ? s.out : s.in;
    for (const auto& e : ports) {
        need(!dc::equalName(e.name, kClipSemantic), "clip semantic already occupied");
        if (e.systemValue == 1 || dc::equalName(e.name, "SV_POSITION")) {
            need(s.position == ~0u && e.systemValue == 1 && e.componentType == 3 && e.semanticIndex == 0,
                 "ambiguous or non-float position");
            s.position = e.registerIndex;
            if (vertex) need((e.masks & 15u) == 15u, "VS position must be float4");
        }
    }
    need(!vertex || s.position < 32, "missing VS position semantic");
    for (const auto& e : ports)
        if (e.registerIndex == s.position)
            need(e.systemValue == 1, "packed position register");
    if (vertex) {
        for (const auto& e : s.out)
            need(e.systemValue == 0 || e.systemValue == 1, "unsupported VS raster system output");
    } else {
        for (const auto& e : s.in)
            need(e.systemValue == 0 || e.systemValue == 1, "unsupported PS system input");
    }
    std::array<uint32_t, 32> declaredIn{}, declaredOut{};
    std::array<bool, 14> declaredCb{};
    uint32_t positionDeclarations = 0;
    bool icbDeclared = false, icbRead = false;
    for (size_t at = 2; at < s.t.size();) {
        const uint32_t code = op::opcodeOf(s.t[at]);
        const uint32_t len = dc::instructionLength(s.t, at);
        if (op::isDeclaration(code)) {
            need(!s.firstExec, "declaration after executable code");
            if (code == op::kCustomData && targetHologram) {
                // The shared instruction reader checks class, length encoding
                // and bounds. Both originals declare this exact 4x4 ICB
                // immediately after their global flags, before resources.
                need(at == 3 && s.t[2] == 0x0100086au && !icbDeclared && len == 18,
                     "target hologram ICB declaration ordering or size");
                constexpr uint32_t identity[] = {
                    0x3f800000u,0,0,0, 0,0x3f800000u,0,0, 0,0,0x3f800000u,0, 0,0,0,0x3f800000u,
                };
                need(std::equal(std::begin(identity), std::end(identity), s.t.begin() + at + 2),
                     "target hologram ICB declaration payload");
                icbDeclared = true;
                s.cbInsert = at + len;
            } else if (code == 104) {
                need(len == 2 && !s.tempsAt && !(s.t[at] >> 31), "invalid dcl_temps");
                s.tempsAt = at; s.temps = s.t[at + 1];
                need(s.temps < 4096, "no free temporary");
            } else if (code == 106) {
                need(len == 1 && !(s.t[at] >> 31), "invalid global flags");
                // Refactoring allowed only; no early-depth, double or raw flags.
                need((s.t[at] & 0x00fff800u & ~(1u << 11)) == 0, "unsupported global flags");
            } else if (code == 88 || code == 89 || code == 90 || code == 161 || code == 162) {
                need(!s.lastInputEnd && !s.lastOutputEnd && !s.tempsAt, "resource declaration ordering");
                const size_t p = declOperand(s, at, len, code == 88 || code == 162 ? 1 : 0);
                const uint32_t type = op::typeOf(s.t[p]), dim = (s.t[p] >> 20) & 3u;
                need(type == (code == 89 ? 8u : code == 90 ? 6u : 7u), "resource declaration type");
                need(dim == (code == 89 ? 2u : 1u), "resource declaration index shape");
                const size_t ix = op::indexWordAt(s.t, p);
                if (code == 89) {
                    need(s.t[ix] < 14 && s.t[ix + 1] > 0 && s.t[ix + 1] <= 4096, "CB declaration range");
                    need(!declaredCb[s.t[ix]], "duplicate CB declaration");
                    declaredCb[s.t[ix]] = s.cb[s.t[ix]] = true;
                }
                if (type == 7) {
                    need(s.t[ix] < 128 && !s.srv[s.t[ix]], "resource declaration occupied or out of range");
                    s.srv[s.t[ix]] = true;
                }
                s.cbInsert = at + len;
            } else if (code >= 95 && code <= 103) {
                const bool input = code <= 100;
                need((input && (vertex ? code <= 97 : code >= 98)) || (!input && code >= 101),
                     "stage input declaration mismatch");
                const uint32_t tail = code == 95 || code == 98 || code == 101 ? 0 : 1;
                const size_t p = declOperand(s, at, len, tail);
                const uint32_t type = op::typeOf(s.t[p]);
                // Depth/coverage declarations have zero-dimensional special operands.
                if (!input && !vertex && (type == 12 || type == 15 || type == 38 || type == 39)) {
                    need(((s.t[p] >> 20) & 3u) == 0 && code == 101, "special PS output declaration");
                    if (type != 15) s.writesDepth = true;
                    s.lastOutputEnd = at + len;
                    at += len; continue;
                }
                need(type == (input ? 1u : 2u) && ((s.t[p] >> 20) & 3u) == 1 &&
                     (s.t[p] & 3u) == 2 && ((s.t[p] >> 2) & 3u) == 0, "port declaration shape");
                const uint32_t reg = s.t[op::indexWordAt(s.t, p)], mask = (s.t[p] >> 4) & 15u;
                auto& declared = input ? declaredIn : declaredOut;
                need(reg < 32 && mask && !(declared[reg] & mask), "occupied or invalid declaration port");
                declared[reg] |= mask;
                if ((vertex ? !input : input) && reg == s.position) {
                    need(code == (vertex ? 103u : 100u) && s.t[at + len - 1] == 1,
                         "position declaration system value");
                    if (!vertex) need(((s.t[at] >> 11) & 15u) == 4, "position must use center noperspective interpolation");
                    ++positionDeclarations;
                }
                if (!vertex && input && reg != s.position)
                    need(code == 98 && ((s.t[at] >> 11) & 15u) == 2,
                         "user varying must use center perspective interpolation");
                if (input) s.lastInputEnd = at + len;
                else s.lastOutputEnd = at + len;
            } else {
                throw std::runtime_error("unsupported declaration " + std::to_string(code));
            }
        } else {
            if (!s.firstExec) s.firstExec = at;
            const bool icbLookup = targetHologram && at == targetHologram->lookupAt;
            if (icbLookup) need(icbDeclared, "target hologram ICB used before declaration");
            const auto in = icbLookup ? targetHologramIcbLookup(s, at, len, *targetHologram) :
                                       op::parseInstr(s.t, at, {true, s.temps});
            need(code != 77 || (vertex && pinnedSincos), "unsupported opcode 77 outside pinned HUD recipe");
            const auto roles = shape(code);
            need(in.operand.size() == roles.operands, "opcode operand count");
            for (size_t k = 0; k < in.operand.size(); ++k) {
                const size_t p = in.operand[k];
                const uint32_t token = s.t[p], type = op::typeOf(token), dim = (token >> 20) & 3u;
                const bool dst = k < roles.destinations;
                if (dst && type == 13) { // NULL destination, never an index/source
                    need(code == 77 && dim == 0 && token == (13u << 12), "unsupported NULL destination");
                    continue;
                }
                // Operand extensions are handled by owner, but min precision and
                // unrecognized extension forms cannot be moved to a full float temp.
                if (token >> 31) {
                    const uint32_t ext = s.t[p + 1];
                    need(!(ext >> 31) && (ext & 63u) == 1 && (ext & ~0x00003fc1u) == 0 &&
                         ((ext >> 6) & 255u) <= 3, "unsupported operand extension");
                    need(!dst, "extended destination");
                }
                if (type == 0 || type == 1 || type == 2 || type == 6 || type == 7 || type == 8) {
                    need(dim == (type == 8 ? 2u : 1u), "operand index dimensions");
                    const uint32_t reg = s.t[op::indexWordAt(s.t, p)];
                    if (type == 0) need(reg < s.temps, "temporary outside declaration");
                    if (type == 1 || type == 2) {
                        need(reg < 32, "port operand range");
                        const auto& declared = type == 1 ? declaredIn : declaredOut;
                        need(declared[reg] != 0, "undeclared port operand");
                        if (dst) {
                            need(type == 2 || type == 0, "input destination");
                            need((token & 3u) == 2 && ((token >> 2) & 3u) == 0 &&
                                 ((token >> 4) & 15u) != 0 && (((token >> 4) & 15u) & ~declared[reg]) == 0,
                                 "destination mask outside declaration");
                        } else need(type != 2, "output read");
                    }
                    if (type == 7) need(reg < 128 && s.srv[reg], "undeclared SRV reference");
                    if (type == 8) {
                        need(reg < 14 && declaredCb[reg], "undeclared CB reference");
                        s.cb[reg] = true;
                    }
                } else if (icbLookup && k == 2) {
                    // Exact, non-destination ICB source validated by the lookup.
                    icbRead = true;
                } else if (type == 4) {
                    need(!dst && dim == 0, "immediate destination or index");
                } else {
                    need(!vertex && dst && dim == 0 && (type == 12 || type == 15 || type == 38 || type == 39),
                         "unsupported operand type");
                }
                if (dst) need(type == 0 || type == 2 || type == 12 || type == 15 || type == 38 || type == 39,
                              "unsupported destination");
                if (!vertex && type == 1 && s.t[op::indexWordAt(s.t, p)] == s.position) {
                    uint32_t read = 0;
                    need((token & 3u) == 2, "position source must be vector");
                    const uint32_t mode = (token >> 2) & 3u;
                    if (mode == 1) for (uint32_t c = 0; c < 4; ++c) read |= 1u << ((token >> (4 + c * 2)) & 3u);
                    else if (mode == 2) read = 1u << ((token >> 4) & 3u);
                    else throw std::runtime_error("unsupported position source selection");
                    need(!(read & ~declaredIn[s.position]), "position read outside declaration");
                }
            }
            s.body.push_back(in);
        }
        at += len;
    }
    need(!targetHologram || (icbDeclared && icbRead), "missing target hologram ICB declaration or lookup");
    need(s.firstExec && s.lastOutputEnd && positionDeclarations == (s.position < 32 ? 1u : 0u),
         "missing code, output or position declaration");
    // Signatures reserve full ports even when D3DCompile declares only live
    // components (e.g. SV_Position float4 signature but only v0.z is read).
    for (uint32_t i = 0; i < 32; ++i)
        need(!(declaredIn[i] & ~s.inputMask[i]) && !(declaredOut[i] & ~s.outputMask[i]),
             "signature/declaration occupancy mismatch");
    for (const auto& e : s.in)
        need(!((e.masks >> 8) & 15u & ~declaredIn[e.registerIndex]), "live input signature lacks declaration");
    if (!s.cbInsert) s.cbInsert = 2;
    // Put new CB after global flags, before the first port/temporary declaration.
    if (op::opcodeOf(s.t[2]) == 106 && s.cbInsert == 2) s.cbInsert = 3;
    return s;
}

// Prove complete original clip at each reachable VS return, including partial
// writes and if/else joins. No synthetic initialization hides undefined lanes.
inline void returns(const Shader& s) {
    if (!s.vertex) {
        // PS material loops are copied byte-for-byte. Validate nesting, without
        // treating break/return paths as a VS position-definition proof.
        struct Control { uint32_t kind; bool hasElse; };
        std::vector<Control> nesting;
        unsigned rets = 0;
        for (const auto& in : s.body) {
            if (in.opcode == 31 || in.opcode == 48) nesting.push_back({in.opcode, false});
            else if (in.opcode == 18) {
                need(!nesting.empty() && nesting.back().kind == 31 && !nesting.back().hasElse,
                     "unmatched PS else");
                nesting.back().hasElse = true;
            } else if (in.opcode == 21 || in.opcode == 22) {
                need(!nesting.empty() && nesting.back().kind == (in.opcode == 21 ? 31u : 48u),
                     "unmatched PS endif/endloop");
                nesting.pop_back();
            } else if (in.opcode == 2 || in.opcode == 3) {
                bool loop = false;
                for (const auto& control : nesting) loop = loop || control.kind == 48;
                need(loop, in.opcode == 2 ? "PS break outside loop" : "PS breakc outside loop");
            } else if (in.opcode == 62) ++rets;
        }
        need(nesting.empty() && rets && s.body.back().opcode == 62, "unbalanced PS loop/branch or missing return");
        return;
    }
    struct Branch {
        uint32_t before, thenMask;
        bool beforeLive, thenLive, hasElse;
        uint32_t kind;
    };
    std::vector<Branch> stack;
    uint32_t mask = 0, count = 0;
    bool live = true;
    for (const auto& in : s.body) {
        const uint32_t code = in.opcode;
        if (code == 31 || code == 48) stack.push_back({mask, 0, live, false, false, code});
        else if (code == 18) {
            need(!stack.empty() && stack.back().kind == 31 && !stack.back().hasElse, "unmatched VS else");
            auto& branch = stack.back(); branch.thenMask = mask; branch.thenLive = live; branch.hasElse = true;
            mask = branch.before; live = branch.beforeLive;
        } else if (code == 21) {
            need(!stack.empty() && stack.back().kind == 31, "unmatched VS endif");
            const auto branch = stack.back(); stack.pop_back();
            const uint32_t other = branch.hasElse ? branch.thenMask : branch.before;
            const bool otherLive = branch.hasElse ? branch.thenLive : branch.beforeLive;
            mask = live ? (otherLive ? mask & other : mask) : other;
            live = live || otherLive;
        } else if (code == 22) {
            need(!stack.empty() && stack.back().kind == 48, "unmatched VS endloop");
            // A break can bypass every body write. Only definitions already
            // proved on loop entry survive, regardless of syntactic body writes.
            const auto loop = stack.back(); stack.pop_back();
            mask = loop.before; live = loop.beforeLive;
        } else if (code == 2 || code == 3 || code == 62) {
            bool inLoop = false;
            for (const auto& control : stack) inLoop = inLoop || control.kind == 48;
            if (code == 62) {
                need(!inLoop, "return inside VS loop is unsupported");
                need(!live || mask == 15, "incomplete position at VS return");
                live = false; ++count;
            } else need(inLoop, "VS break outside loop");
        } else if (live) {
            const auto roles = shape(code);
            for (unsigned k = 0; k < roles.destinations; ++k) {
                const size_t operand = in.operand[k];
                if (op::typeOf(s.t[operand]) == 2 && s.t[op::indexWordAt(s.t, operand)] == s.position)
                    mask |= (s.t[operand] >> 4) & 15u;
            }
        }
    }
    need(stack.empty() && count && !live && s.body.back().opcode == 62,
         "unbalanced VS loop/branch or missing trailing return");
}

// Identity metadata only: no game bytecode or decompiled program is embedded.
// Caller supplies its existing shader-cache/fnv1a64 result. Full retail checksum
// validation stays in parseContainer; no second hash implementation lives here.
inline bool exactVs94(const void* data, size_t size, uint64_t verifiedHash) {
    if (!data || size != 8424 || verifiedHash != kHoloContactE) return false;
    const BYTE retail[16] = {0x85,0x43,0x5f,0xdb,0x7f,0x33,0xc0,0x68,0x2c,0xba,0x15,0x21,0xa6,0x41,0x01,0x52};
    return std::memcmp(static_cast<const BYTE*>(data) + 4, retail, sizeof(retail)) == 0;
}
inline bool exactIconCore(const void* data,size_t size,uint64_t verifiedHash) {
    if(!data || size!=1760 || verifiedHash!=kHoloIconCore)return false;
    const BYTE retail[16]={0x6b,0x9b,0xa1,0x1f,0x63,0x6d,0x51,0xe9,0xb4,0x66,0xbd,0xce,0x0f,0x3a,0x69,0xab};
    return std::memcmp(static_cast<const BYTE*>(data)+4,retail,sizeof(retail))==0;
}
inline bool exactRadarRange(const void* data,size_t size,uint64_t verifiedHash) {
    if(!data || size!=1240 || verifiedHash!=kHoloContactD)return false;
    const BYTE retail[16]={0x70,0x50,0x4b,0x05,0xc5,0x34,0x8a,0xa7,0x48,0x7f,0x79,0xba,0xea,0xc6,0x21,0xd6};
    return std::memcmp(static_cast<const BYTE*>(data)+4,retail,sizeof(retail))==0;
}

// Verify the original bytes against the target material owner's pair and hash.
// inspect() additionally validates each container's retail checksum.
inline const TargetHologramIcbRecipe* exactTargetHologramIcbRecipe(
        const void* vs, size_t vsSize, const void* ps, size_t psSize, const DrawContract& contract) {
    if (!vs || vsSize != 776 || !ps || !ui_holo_remap::pair(contract.verifiedVsHash, contract.verifiedPsHash))
        return nullptr;
    const auto& program = ui_holo_remap::kPrograms[ui_holo_remap::index(contract.verifiedPsHash)];
    if (psSize != program.bytes || ui_holo_remap::hash(vs, vsSize) != contract.verifiedVsHash ||
        ui_holo_remap::hash(ps, psSize) != contract.verifiedPsHash)
        return nullptr;
    switch (program.ps) {
    case 0xF98A4172A82672DDull: return &kTargetHologramIcbF98A;
    case 0xE6E29EE4A860F7BEull: return &kTargetHologramIcbE6E2;
    }
    return nullptr;
}

// Check parsed roles/operands at the independently identified zero-based
// executable instruction ordinals. This is a pinned recipe, not dataflow search.
inline size_t vs94CaptureEnd(const Shader& s) {
    need(s.vertex && s.position == 3 && s.temps == 10 && s.body.size() == 236 && s.t.size() == 1994,
         "VS94 recipe program shape mismatch");
    const auto reg = [&](size_t ordinal, size_t operand, uint32_t type, uint32_t index,
                         uint32_t selection, uint32_t components) {
        const auto& in = s.body.at(ordinal);
        if (operand >= in.operand.size()) return false;
        const size_t at = in.operand[operand];const uint32_t token = s.t[at];
        return !(token >> 31) && op::typeOf(token) == type && ((token >> 20) & 3u) == 1 &&
               s.t[op::indexWordAt(s.t, at)] == index && ((token >> 2) & 3u) == selection &&
               ((token >> 4) & (selection == 1 ? 255u : 15u)) == components;
    };
    const auto scalar = [&](size_t ordinal, size_t operand, uint32_t bits) {
        const auto& in = s.body.at(ordinal);if (operand >= in.operand.size()) return false;
        const size_t at = in.operand[operand];
        return s.t[at] == 0x00004001u && in.operandLen[operand] == 2 && s.t[at + 1] == bits;
    };
    need(s.body[3].opcode == 54 && reg(3,0,0,0,0,7) && reg(3,1,1,1,1,0x24) &&
         s.body[4].opcode == 54 && reg(4,0,0,0,0,8) && scalar(4,1,0x3f800000u),
         "VS94 source position construction mismatch");
    const auto& projection = s.body[7];
    need(projection.opcode == 17 && projection.operand.size() == 3 && reg(7,0,0,0,0,1) &&
         reg(7,2,0,0,1,0xe4), "VS94 denominator instruction mismatch");
    const size_t cb = projection.operand[1], cbIndex = op::indexWordAt(s.t, cb);
    need(!(s.t[cb] >> 31) && op::typeOf(s.t[cb]) == 8 && ((s.t[cb] >> 20) & 3u) == 2 &&
         s.t[cbIndex] == 0 && s.t[cbIndex + 1] == 7 && ((s.t[cb] >> 4) & 255u) == 0xe4,
         "VS94 projection denominator CB mismatch");
    need(s.body[23].opcode == 14 && reg(23,0,0,1,0,3) && reg(23,1,0,1,1,4) && reg(23,2,0,0,1,0) &&
         s.body[81].opcode == 49 && reg(81,0,0,0,0,1) && scalar(81,1,0) && reg(81,2,0,0,2,0),
         "VS94 denominator use/overwrite mismatch");
    const auto& zw = s.body[229];
    need(zw.opcode == 54 && reg(229,0,0,4,0,12) && zw.operand.size() == 2,
         "VS94 forced output ZW mismatch");
    const size_t literal = zw.operand[1];
    need(s.t[literal] == 0x00004002u && zw.operandLen[1] == 5 &&
         s.t[literal+1] == 0 && s.t[literal+2] == 0 && s.t[literal+3] == 0 && s.t[literal+4] == 0x3f800000u,
         "VS94 forced output constants mismatch");
    need(s.body[230].opcode == 1 && reg(230,0,2,3,0,15) && reg(230,1,0,0,1,0x55) && reg(230,2,0,4,1,0xe4) &&
         s.body.back().opcode == 62, "VS94 visibility-masked export mismatch");
    return projection.at + projection.length;
}

inline uint32_t freeCb(const Shader& s) {
    for (uint32_t i = 0; i < 14; ++i) if (!s.cb[i]) return i;
    throw std::runtime_error("no free constant-buffer slot");
}
inline uint32_t freeSrv(const Shader& s, uint32_t reserved = ~0u) {
    for (uint32_t i = 0; i < 128; ++i) if (!s.srv[i] && i != reserved) return i;
    throw std::runtime_error("no free PS depth SRV slot");
}
inline void append(std::vector<uint32_t>& t, std::initializer_list<uint32_t> values) {
    t.insert(t.end(), values.begin(), values.end());
}
// Operands below are constructed from documented token fields; only parsed
// original operand token/type/index words are ever modified.
inline uint32_t dst(uint32_t type, uint32_t mask) { return 2u | (mask << 4) | (type << 12) | (1u << 20); }
inline uint32_t src(uint32_t type, uint32_t swizzle = 0xe4u) { return 6u | (swizzle << 4) | (type << 12) | (1u << 20); }
inline uint32_t cbSrc(uint32_t swizzle = 0xe4u) { return 6u | (swizzle << 4) | (8u << 12) | (2u << 20); }

// Construction helpers measure emitted instructions; original words are never
// scanned outside the shared operand parser. Scalar immediates preserve bits.
inline void instruction(std::vector<uint32_t>& t, uint32_t code, std::initializer_list<uint32_t> operands) {
    t.push_back(code | (static_cast<uint32_t>(operands.size() + 1) << 24));
    t.insert(t.end(), operands);
}
inline uint32_t floatBits(float value) { uint32_t bits; std::memcpy(&bits, &value, 4); return bits; }

// Discard invalid RAW clip before division; manual depth always enables this.
inline void sourceClipGuard(std::vector<uint32_t>& t, uint32_t varying, uint32_t scratch) {
    instruction(t, 49, {dst(0, 1), scratch, 0x00004001u, 0, src(1, 0xff), varying});
    instruction(t, 29, {dst(0, 2), scratch, 0x00004001u, 0x7f7fffffu, src(1, 0xff), varying});
    instruction(t, 1, {dst(0, 1), scratch, src(0, 0), scratch, src(0, 0x55), scratch});
    instruction(t, 13, {src(0, 0), scratch}); // discard_z
    instruction(t, 29, {dst(0, 1), scratch, src(1, 0xaa), varying, 0x00004001u, 0});
    instruction(t, 29, {dst(0, 2), scratch, src(1, 0xff), varying, src(1, 0xaa), varying});
    instruction(t, 1, {dst(0, 1), scratch, src(0, 0), scratch, src(0, 0x55), scratch});
    instruction(t, 13, {src(0, 0), scratch});
}

// Bound and truncate the reconstructed original-B pixel. Each enabled test
// calls this independently, including stencil when the depth test is disabled.
inline void sourcePixelCoordinates(std::vector<uint32_t>& t, uint32_t position, uint32_t cb) {
    const uint32_t coord = position + 1, test = position + 2;
    instruction(t, 29, {dst(0, 3), test, src(0), position, 0x00004001u, 0});
    instruction(t, 1, {dst(0, 1), test, src(0, 0), test, src(0, 0x55), test});
    instruction(t, 13, {src(0, 0), test});
    instruction(t, 49, {dst(0, 3), test, src(0), position, cbSrc(0xee), cb, 2});
    instruction(t, 1, {dst(0, 1), test, src(0, 0), test, src(0, 0x55), test});
    instruction(t, 13, {src(0, 0), test});
    instruction(t, 27, {dst(0, 3), coord, src(0), position}); // ftoi, nonnegative bounded XY
    instruction(t, 54, {dst(0, 12), coord, 0x00004001u, 0}); // mip = 0
}

// At EACH original PS return, test source raster Z at its original B pixel.
// There are no UAV/stencil/depth writes. Exact D3D comparison, no epsilon.
inline void depthEpilogue(std::vector<uint32_t>& t, uint32_t position, uint32_t cb, uint32_t srv) {
    const uint32_t coord = position + 1, test = position + 2;
    instruction(t, 31 | (1u << 18), {cbSrc(0x55), cb, 2}); // if_nz enable
    sourcePixelCoordinates(t, position, cb);
    instruction(t, 45, {dst(0, 4), coord, src(0), coord, src(7, 0), srv});
    instruction(t, 24, {dst(0, 8), test, cbSrc(0), cb, 2, 0x00004001u, floatBits(8)});
    for (uint32_t function = 2; function <= 7; ++function) {
        instruction(t, 24, {dst(0, 1), test, cbSrc(0), cb, 2, 0x00004001u, floatBits(static_cast<float>(function))});
        const bool reverse = function == 4 || function == 5;
        const uint32_t compare = function == 3 ? 24u : function == 6 ? 57u :
                                 function == 4 || function == 7 ? 29u : 49u;
        instruction(t, compare, {dst(0, 2), test, src(0, 0xaa), reverse ? coord : position,
                                src(0, 0xaa), reverse ? position : coord});
        instruction(t, 55, {dst(0, 8), test, src(0, 0), test, src(0, 0x55), test, src(0, 0xff), test});
    }
    instruction(t, 13, {src(0, 0xff), test});
    instruction(t, 21, {});
}

// Read-only EQUAL/KEEP stencil uses the integer G component of the exact
// source-B texel. The reference and sample are BOTH masked, as in D3D11.
inline void stencilEpilogue(std::vector<uint32_t>& t, uint32_t position, uint32_t cb, uint32_t srv) {
    const uint32_t coord = position + 1, test = position + 2;
    instruction(t, 31 | (1u << 18), {cbSrc(0xff), cb, 3}); // if_nz enable
    instruction(t, 32, {dst(0, 1), test, cbSrc(0), cb, 3, 0x00004001u, 3}); // ieq EQUAL
    instruction(t, 13, {src(0, 0), test});
    sourcePixelCoordinates(t, position, cb);
    instruction(t, 45, {dst(0, 4), coord, src(0), coord, src(7, 0x55), srv}); // uint2.Load.y
    instruction(t, 1, {dst(0, 1), test, src(0, 0xaa), coord, cbSrc(0xaa), cb, 3});
    instruction(t, 1, {dst(0, 2), test, cbSrc(0x55), cb, 3, cbSrc(0xaa), cb, 3});
    instruction(t, 32, {dst(0, 1), test, src(0, 0), test, src(0, 0x55), test});
    instruction(t, 13, {src(0, 0), test});
    instruction(t, 21, {});
}

inline std::vector<BYTE> patchProgram(const Shader& s, uint32_t cb, uint32_t varying,
                                     const DrawContract& contract, uint32_t depthSrv, uint32_t stencilSrv = ~0u) {
    std::vector<uint32_t> result{s.t[0], 0};
    const uint32_t extraTemps = s.vertex ? (contract.knownVs94SavedDenominator ? 3u : contract.affineRasterNoDepth ? 2u : 1u) :
                               (contract.manualDepth ? 3u : contract.discardInvalidSourceClip ? 2u : 1u);
    need(s.temps + extraTemps <= 4096, "insufficient temporaries for phase mode");
    const size_t captureEnd = s.vertex && contract.knownVs94SavedDenominator ? vs94CaptureEnd(s) : 0;
    const uint32_t savedW = s.temps + 2;
    const uint32_t cbRows = s.vertex ? 4u : contract.manualStencil ? 4u : contract.manualDepth ? 3u : 2u;
    const auto declarations = [&]() {
        append(result, {0x04000059u, 0x00208000u, cb, cbRows});
        if (!s.vertex && contract.manualDepth)
            append(result, {0x04001858u, 0x00107000u, depthSrv, 0x5555u}); // Texture2D<float>
        if (!s.vertex && contract.manualStencil)
            append(result, {0x04001858u, 0x00107000u, stencilSrv, 0x4444u}); // Texture2D<uint2>, G is stencil
    };
    if (s.cbInsert == 2) declarations();
    bool clipInputInserted = false;
    for (size_t at = 2; at < s.firstExec;) {
        const uint32_t len = dc::instructionLength(s.t, at);
        const uint32_t opcode = op::opcodeOf(s.t[at]);
        // An inputless PS has no last-input anchor. Declare the new varying
        // before its first output, after resources/private CB declarations.
        if (!s.vertex && !s.lastInputEnd && !clipInputInserted && opcode >= 101 && opcode <= 103) {
            append(result, {0x03001062u, dst(1, 15), varying});
            clipInputInserted = true;
        }
        result.insert(result.end(), s.t.begin() + at, s.t.begin() + at + len);
        if (at == s.tempsAt) result.back() = s.temps + extraTemps;
        if (at + len == s.cbInsert) declarations();
        if (at + len == (s.vertex ? s.lastOutputEnd : s.lastInputEnd)) {
            if (s.vertex) append(result, {0x03000065u, dst(2, 15), varying});
            else {
                append(result, {0x03001062u, dst(1, 15), varying}); // linear, center
                clipInputInserted = true;
            }
        }
        at += len;
    }
    need(s.vertex || clipInputInserted, "missing source-clip input declaration");
    if (!s.tempsAt) append(result, {0x02000068u, extraTemps});
    if (!s.vertex) {
        if (contract.manualDepth || contract.discardInvalidSourceClip)
            sourceClipGuard(result, varying, s.temps + 1);
        // C is perspective-correct interpolation of original clip under phase
        // rasterization. C.xyz/C.w names the corresponding original NDC point.
        // Direct DIV avoids the extra RCP*Z rounding that changes exact depth
        // comparisons at ratios such as Z/W=.5 on the WARP proof fixture.
        instruction(result, 14, {dst(0, 7), s.temps, src(1), varying, src(1, 0xff), varying});
        append(result, {0x0b000032u, dst(0, 7), s.temps, src(0), s.temps,
                        cbSrc(), cb, 0, cbSrc(), cb, 1});
        if (contract.knownVs94SavedDenominator)
            instruction(result, 54, {dst(0,8),s.temps,0x00004001u,floatBits(1)});
        else
            append(result, {0x05000036u, dst(0, 8), s.temps, src(1, 0xff), varying});
    }
    // On the two verified hologram shaders the Sobel radius is in raster
    // pixels. Scale the game's own clamped radius as the layer density changes.
    const bool hologramRelief = !s.vertex && contract.knownTargetHologramIcb;
    unsigned reliefEdits = 0;
    for (const auto& in : s.body) {
        if (s.vertex && in.opcode == 62) {
            append(result, {0x05000036u, dst(2, 15), varying, src(0), s.temps});
            if (contract.knownVs94SavedDenominator) {
                // Keep invisibility encoded by RAW W=0. Invalid saved denominators
                // also emit all-zero position; they never create visible geometry.
                instruction(result, 49, {dst(0,1),s.temps+1,0x00004001u,0,src(0,0),savedW});
                instruction(result, 29, {dst(0,2),s.temps+1,0x00004001u,0x7f7fffffu,src(0,0),savedW});
                instruction(result, 1, {dst(0,1),s.temps+1,src(0,0),s.temps+1,src(0,0x55),s.temps+1});
                instruction(result, 49, {dst(0,2),s.temps+1,0x00004001u,0,src(0,0xff),s.temps});
                instruction(result, 1, {dst(0,1),s.temps+1,src(0,0),s.temps+1,src(0,0x55),s.temps+1});
                instruction(result, 31 | (1u<<18), {src(0,0),s.temps+1});
                instruction(result, 56, {dst(0,3),s.temps,src(0),s.temps,src(0,0),savedW});
                instruction(result, 54, {dst(0,8),s.temps,src(0,0),savedW});
            }
            if (contract.affineRasterNoDepth) {
                instruction(result, 54, {dst(0, 4), s.temps, 0x00004001u, floatBits(1)});
                instruction(result, 17, {dst(0, 8), s.temps + 1, src(0), s.temps, cbSrc(), cb, 3});
                for (uint32_t c = 0; c < 2; ++c)
                    instruction(result, 17, {dst(2, 1u << c), s.position, src(0), s.temps, cbSrc(), cb, c});
                instruction(result, 54, {dst(2, 8), s.position, src(0, 0xff), s.temps + 1});
                instruction(result, 56, {dst(2, 4), s.position, src(0, 0xff), s.temps + 1,
                                         0x00004001u, floatBits(.5f)});
            } else {
                for (uint32_t c = 0; c < 4; ++c)
                    append(result, {0x08000011u, dst(2, 1u << c), s.position, src(0), s.temps, cbSrc(), cb, c});
            }
        }
        if (s.vertex && contract.knownVs94SavedDenominator && in.opcode == 62) {
            instruction(result, 18, {});
            instruction(result, 54, {dst(2,15),s.position,0x00004001u,0});
            instruction(result, 21, {});
        }
        if (!s.vertex && contract.manualDepth && in.opcode == 62)
            depthEpilogue(result, s.temps, cb, depthSrv);
        if (!s.vertex && contract.manualStencil && in.opcode == 62)
            stencilEpilogue(result, s.temps, cb, stencilSrv);
        std::vector<uint32_t> copy(s.t.begin() + in.at, s.t.begin() + in.at + in.length);
        const auto roles = shape(in.opcode);
        for (size_t k = 0; k < in.operand.size(); ++k) {
            const size_t p = in.operand[k];
            const bool replace = s.vertex ? (k < roles.destinations && op::typeOf(s.t[p]) == 2) :
                                           (op::typeOf(s.t[p]) == 1);
            if (replace && s.t[op::indexWordAt(s.t, p)] == s.position) {
                copy[p - in.at] &= ~(255u << 12); // original mask/swizzle/modifier preserved
                copy[op::indexWordAt(s.t, p) - in.at] = s.temps;
            }
        }
        result.insert(result.end(), copy.begin(), copy.end());
        if (hologramRelief && in.length == 8 && in.at + ui_holo_remap::kReliefLength <= s.t.size()) {
            for (const auto& stock : ui_holo_remap::kReliefStock) {
                if (!std::equal(std::begin(stock), std::end(stock), s.t.begin() + in.at)) continue;
                // MUL the MAX result in place, before the game applies cb2[21].y.
                instruction(result, 56, {stock[1], stock[2], stock[11], stock[12], cbSrc(0xff), cb, 0});
                ++reliefEdits;
            }
        }
        if (captureEnd && in.at + in.length == captureEnd)
            instruction(result, 54, {dst(0,1),savedW,src(0,0),0});
    }
    need(!hologramRelief || reliefEdits == 1, "one pinned target-hologram Sobel radius");
    return bytes(std::move(result));
}

inline std::vector<BYTE> rebuild(Shader s, uint32_t cb, uint32_t varying,
                                 const DrawContract& contract, uint32_t depthSrv, uint32_t stencilSrv = ~0u) {
    for (auto& c : s.chunks) {
        if (programTag(c.tag)) c.bytes = patchProgram(s, cb, varying, contract, depthSrv, stencilSrv);
        if (c.tag == (s.vertex ? kOsgn : kIsgn)) {
            auto elements = s.vertex ? s.out : s.in;
            dc::SignatureElement clip;
            clip.name = kClipSemantic; clip.componentType = 3;
            clip.registerIndex = varying; clip.masks = s.vertex ? 0x000fu : 0x0f0fu;
            elements.push_back(clip);
            std::stable_sort(elements.begin(), elements.end(), [](const dc::SignatureElement& a, const dc::SignatureElement& b) {
                return a.registerIndex < b.registerIndex;
            });
            c.bytes = dc::makeSignature(elements);
        }
    }
    return dc::makeContainer(s.chunks);
}
} // namespace detail

// All-or-nothing: failure clears both bytecodes and port metadata and reports a
// reason. Inputs must not alias output vectors. Slots are shader-free only;
// caller must save/bind/restore existing context CB bindings at those slots.
inline bool patchPair(const void* vs, size_t vsSize, const void* ps, size_t psSize,
                      const DrawContract& contract, Pair& output, std::string& reason) {
    output = {}; reason.clear();
    try {
        detail::need(contract.directVsPsSingleSampleTriangles && contract.sourceDepthUnbiasedInsideClip &&
                     contract.clipWConventionConfirmed && contract.rawGameShadersAndOriginalViewport,
                     "RAW game shader / original viewport contract not established");
        detail::need(contract.originalDepthStencilTestsDisabled || contract.manualDepth,
                     "original depth/stencil test requires manual source-pixel mode");
        detail::need(!contract.manualStencil || contract.manualDepth,
                     "manual stencil requires manual source-pixel depth mode");
        if (contract.manualDepth) {
            detail::need(contract.affineRasterNoDepth && (contract.originalStencilDisabled || contract.manualStencil) &&
                         contract.readOnlySingleSampleDepthNoBias,
                         "manual depth requires phase-no-depth, original stencil disabled or manual stencil, single sample and no bias");
            detail::need(contract.depthSrvFormat == 41 || contract.depthSrvFormat == 21,
                         "unsupported depth SRV format");
        }
        if (contract.manualStencil) {
            detail::need(!contract.originalStencilDisabled,
                         "manual stencil requires an active read-only EQUAL/KEEP source stencil");
            detail::need(contract.depthSrvFormat == 21 && contract.stencilSrvFormat == 22,
                         "unsupported depth/stencil SRV format pair");
        }
        if (contract.knownVs94SavedDenominator) {
            detail::need(contract.affineRasterNoDepth, "VS94 recipe requires affine/no-depth mode");
            detail::need(contract.vs94DenominatorConstantPerPrimitive,
                         "VS94 requires proven POSITION0 per-instance constant denominator per triangle");
            detail::need(detail::exactVs94(vs, vsSize, contract.verifiedVsHash), "VS94 exact hash/size/retail identity mismatch");
        }
        const bool pinnedSincos=contract.knownVs94SavedDenominator ||
            detail::exactIconCore(vs,vsSize,contract.verifiedVsHash) ||
            detail::exactRadarRange(vs,vsSize,contract.verifiedVsHash);
        auto v = detail::inspect(vs, vsSize, true, pinnedSincos);
        if (contract.knownVs94SavedDenominator) detail::vs94CaptureEnd(v);
        const detail::TargetHologramIcbRecipe* targetHologram = nullptr;
        if (contract.knownTargetHologramIcb) {
            targetHologram = detail::exactTargetHologramIcbRecipe(vs, vsSize, ps, psSize, contract);
            detail::need(targetHologram != nullptr, "target hologram exact bytecode identity mismatch");
        }
        auto p = detail::inspect(ps, psSize, false, false, targetHologram);
        detail::returns(v); detail::returns(p);
        detail::need(!contract.manualDepth || !p.writesDepth, "manual depth refuses PS-authored depth");
        // Existing user varyings must already agree in semantic, register and
        // component layout; no relocation of original material ports is done.
        for (const auto& input : p.in) if (input.systemValue == 0) {
            bool match = false;
            for (const auto& e : v.out)
                if (detail::dc::equalName(input.name, e.name.c_str()) && input.semanticIndex == e.semanticIndex &&
                    e.systemValue == 0 && input.registerIndex == e.registerIndex && input.componentType == e.componentType &&
                    ((input.masks & 15u) & ~(e.masks & 15u)) == 0) match = true;
            detail::need(match, "original varying linkage mismatch");
        }
        uint32_t varying = 0;
        for (uint32_t i = 0; i < 32; ++i)
            if (v.outputMask[i] || p.inputMask[i]) varying = i + 1;
        detail::need(varying < 32, "no trailing free VS/PS varying register");
        Pair candidate;
        candidate.vsCb = detail::freeCb(v); candidate.psCb = detail::freeCb(p); candidate.varying = varying;
        candidate.psCbRows = contract.manualStencil ? 4u : contract.manualDepth ? 3u : 2u;
        candidate.metricRecipeHash = contract.knownVs94SavedDenominator ? kHoloContactE : 0;
        if (contract.manualDepth) candidate.psDepthSrv = detail::freeSrv(p);
        if (contract.manualStencil) candidate.psStencilSrv = detail::freeSrv(p, candidate.psDepthSrv);
        candidate.vs = detail::rebuild(v, candidate.vsCb, varying, contract, candidate.psDepthSrv, candidate.psStencilSrv);
        candidate.ps = detail::rebuild(p, candidate.psCb, varying, contract, candidate.psDepthSrv, candidate.psStencilSrv);
        output = std::move(candidate);
        return true;
    } catch (const std::exception& e) { reason = e.what(); return false; }
}

// Pure viewport packing; invalid/nonfinite D3D11 viewport values produce no
// constants. This helper does not capture a context or choose a projection.
inline bool viewportConstants(float x, float y, float width, float height,
                              float minDepth, float maxDepth, ViewportConstants& out) {
    out = {};
    const float values[] = {x, y, width, height, minDepth, maxDepth};
    for (float value : values) if (!std::isfinite(value)) return false;
    if (width <= 0 || height <= 0 || minDepth < 0 || maxDepth > 1 || minDepth > maxDepth) return false;
    ViewportConstants candidate{{width * .5f, height * -.5f, maxDepth - minDepth, 0},
                                {x + width * .5f, y + height * .5f, minDepth, 0}, {}};
    for (float value : candidate.bias) if (!std::isfinite(value)) return false;
    out = candidate; return true;
}
// Use the same isotropic radius correction as the native HUD layer. The map's
// two axis ratios can differ slightly because layer dimensions are integers.
inline bool hologramReliefConstants(float densityX, float densityY, ViewportConstants& constants) {
    constants.scale[3] = 0;
    if (!std::isfinite(densityX) || !std::isfinite(densityY) || densityX <= 0 || densityY <= 0) return false;
    const float density = static_cast<float>(ui_holo_remap::rasterScale(densityX, densityY));
    if (!std::isfinite(density) || density <= 0) return false;
    constants.scale[3] = density;
    return true;
}
// Pack exact D3D11 comparison enumeration (1..8) as float values. Width/height
// describe the bound original-B depth Texture2D SRV, not the phase RT.
// Callers replaying an active original depth test must pass enabled=true.
inline bool manualDepthConstants(uint32_t comparison, bool enabled, uint32_t width,
                                 uint32_t height, ViewportConstants& constants) {
    for (float& value : constants.depthTest) value = 0;
    if (comparison < 1 || comparison > 8 || width == 0 || height == 0 || width > 16384 || height > 16384) return false;
    constants.depthTest[0] = static_cast<float>(comparison);
    constants.depthTest[1] = enabled ? 1.0f : 0.0f;
    constants.depthTest[2] = static_cast<float>(width);
    constants.depthTest[3] = static_cast<float>(height);
    return true;
}
// Pack the only supported source stencil comparison. Main attests both faces
// are EQUAL with all KEEP operations and zero write mask. Invalid input clears
// only this row, preventing reuse of a previous enabled stencil comparison.
inline bool manualStencilConstants(uint32_t comparison, uint32_t reference, uint32_t mask,
                                   ViewportConstants& constants) {
    for (uint32_t& value : constants.stencilTest) value = 0;
    if (comparison != 3 || reference > 255 || mask > 255) return false;
    constants.stencilTest[0] = comparison;
    constants.stencilTest[1] = reference;
    constants.stencilTest[2] = mask;
    constants.stencilTest[3] = 1;
    return true;
}
} // namespace native_hud_phase
} // namespace edvr
