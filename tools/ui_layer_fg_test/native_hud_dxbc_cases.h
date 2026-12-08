#pragma once

// Synthetic regression cases for the normal UI FG rig. No game bytecode,
// archives, camera units or live configuration are used. Caller wires runCpu()
// and runGpu(device, context); runGpu clears the private fixture context.
// Link the existing third_party/dxbc_hash/DxilHash.cpp checksum owner.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4456) // existing shadowed local in dxbc_skin_clone.h
#endif
#include "../../src/d3d11/dxbc_native_hud_phase.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <functional>
#include <cstdio>
#include <limits>

namespace native_hud_dxbc_cases {
namespace hud = edvr::native_hud_phase;
namespace dc = edvr::dxbc_container;
namespace operands = edvr::dxbc_skin_detail;
using Microsoft::WRL::ComPtr;
using Words = std::vector<uint32_t>;
using Pixel = std::array<float,4>;

struct Checks {
    unsigned count = 0;
    void operator()(bool ok, const char* message) {
        ++count;
        if (!ok) throw std::runtime_error(message);
    }
    void hr(HRESULT result, const char* message) { (*this)(SUCCEEDED(result), message); }
};

// The compiler remains loaded while its blobs have compiler-owned vtables.
inline std::vector<BYTE> compile(Checks& check, const char* source, const char* profile) {
    static HMODULE module = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto function = module ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(module,"D3DCompile")) : nullptr;
    check(function != nullptr, "native HUD cases: system D3DCompile available");
    ComPtr<ID3DBlob> code, errors;
    check.hr(function(source,std::strlen(source),"native HUD synthetic regression",nullptr,nullptr,"main",profile,
                      D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors), "native HUD cases: SM5 toy compiled");
    const auto* first = static_cast<const BYTE*>(code->GetBufferPointer());
    return {first,first + code->GetBufferSize()};
}
inline hud::DrawContract facts() {
    hud::DrawContract contract;
    contract.directVsPsSingleSampleTriangles = true;
    contract.sourceDepthUnbiasedInsideClip = true;
    contract.clipWConventionConfirmed = true;
    contract.rawGameShadersAndOriginalViewport = true;
    contract.originalDepthStencilTestsDisabled = true;
    contract.affineRasterNoDepth = true;
    contract.discardInvalidSourceClip = true;
    return contract;
}
inline hud::DrawContract depthFacts() {
    auto contract = facts();
    contract.originalDepthStencilTestsDisabled = false;
    contract.manualDepth = contract.originalStencilDisabled = contract.readOnlySingleSampleDepthNoBias = true;
    contract.depthSrvFormat = DXGI_FORMAT_R32_FLOAT;
    return contract;
}
inline hud::DrawContract stencilFacts(uint32_t depthFormat=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS,
                                      uint32_t stencilFormat=DXGI_FORMAT_X32_TYPELESS_G8X24_UINT) {
    auto contract=depthFacts();contract.originalStencilDisabled=false;contract.manualStencil=true;
    contract.depthSrvFormat=depthFormat;contract.stencilSrvFormat=stencilFormat;
    return contract;
}
inline hud::Pair patch(Checks& check, const std::vector<BYTE>& vs, const std::vector<BYTE>& ps,
                       const hud::DrawContract& contract) {
    hud::Pair result; std::string reason;
    const bool succeeded = hud::patchPair(vs.data(),vs.size(),ps.data(),ps.size(),contract,result,reason);
    check(succeeded,reason.c_str());
    return result;
}
inline void refuses(Checks& check, const std::vector<BYTE>& vs, const std::vector<BYTE>& ps,
                    const hud::DrawContract& contract, const char* fragment) {
    hud::Pair result; result.vs = {1}; result.ps = {2}; result.vsCb = 7; result.psDepthSrv = 8;
    result.psCbRows = 3; result.metricRecipeHash = 1; result.psStencilSrv = 9; std::string reason;
    check(!hud::patchPair(vs.data(),vs.size(),ps.data(),ps.size(),contract,result,reason),"native HUD cases: unsafe pair refused");
    check(result.vs.empty() && result.ps.empty() && result.vsCb == ~0u && result.psCb == ~0u &&
          result.varying == ~0u && result.psDepthSrv == ~0u && result.psStencilSrv == ~0u && result.psCbRows == 0 && result.metricRecipeHash == 0,
          "native HUD cases: refusal clears all bytecode and metadata");
    if(reason.find(fragment)==std::string::npos)
        throw std::runtime_error(std::string("native HUD cases: expected refusal ")+fragment+"; got "+reason);
    check(true,"native HUD cases: specific refusal reason");
}
inline Words program(const std::vector<BYTE>& bytes, bool vertex) {
    const auto chunks = dc::parseContainer(bytes.data(),bytes.size(),vertex ? 0x10050u : 0x50u);
    for (const auto& chunk : chunks) if (hud::detail::programTag(chunk.tag)) return hud::detail::words(chunk.bytes);
    throw std::runtime_error("native HUD cases: missing program");
}
inline std::vector<BYTE> mutate(const std::vector<BYTE>& bytes, bool vertex, const std::function<void(Words&)>& change) {
    auto chunks = dc::parseContainer(bytes.data(),bytes.size(),vertex ? 0x10050u : 0x50u);
    for (auto& chunk : chunks) if (hud::detail::programTag(chunk.tag)) {
        auto words = hud::detail::words(chunk.bytes); change(words); chunk.bytes = hud::detail::bytes(words);
    }
    return dc::makeContainer(chunks);
}

// Verify emitted declarations independently of instruction emission. Rename
// only the reserved semantic in a checksummed test copy so inspect can validate
// the whole emitted program without its deliberate re-patching refusal.
inline void inputlessDeclarations(Checks& check, const hud::Pair& pair) {
    const auto t=program(pair.ps,false);
    unsigned declarations=0,reads=0;
    for (size_t at=2;at<t.size();at+=dc::instructionLength(t,at)) {
        const uint32_t opcode=t[at]&2047u;
        if (opcode>=98 && opcode<=100 && operands::typeOf(t[at+1])==1 &&
            t[operands::indexWordAt(t,at+1)]==pair.varying) {
            ++declarations;
            check(opcode==98 && ((t[at]>>11)&15u)==2 && ((t[at+1]>>4)&15u)==15,
                  "native HUD cases: inputless PS declares a full center-perspective clip port");
        }
        if (!operands::isDeclaration(opcode)) {
            const auto in=operands::parseInstr(t,at);
            for (size_t operand:in.operand) reads += operands::typeOf(t[operand])==1;
        }
    }
    check(declarations==1 && reads>0,"native HUD cases: inputless PS clip reads have exactly one declaration");
    auto chunks=dc::parseContainer(pair.ps.data(),pair.ps.size(),0x50u);
    for (auto& chunk:chunks) if (chunk.tag==hud::detail::kIsgn) {
        auto signature=dc::parseSignature(chunk.bytes);
        check(signature.size()==1 && signature[0].name==hud::kClipSemantic && signature[0].registerIndex==pair.varying,
              "native HUD cases: inputless PS gains exactly its clip signature port");
        signature[0].name="SYNTHETIC_SOURCE_CLIP";chunk.bytes=dc::makeSignature(signature);
    }
    const auto renamed=dc::makeContainer(chunks);
    const auto verified=hud::detail::inspect(renamed.data(),renamed.size(),false);
    hud::detail::returns(verified);
    check(verified.lastInputEnd!=0,"native HUD cases: emitted inputless PS passes declaration/control checks");
}

// Device-free admission/parser/checksum tests use real D3DCompile output and
// freshly checksummed mutations, rather than accepting an arbitrary token blob.
inline unsigned runCpu() {
    Checks check;
    const auto vs = compile(check,
        "cbuffer C:register(b0){float4 bias;}struct O{float4 p:SV_Position;float2 uv:TEXCOORD0;};"
        "O main(float4 p:POSITION,float2 uv:TEXCOORD0){O o;o.p=p+bias;o.uv=uv;return o;}","vs_5_0");
    const auto ps = compile(check,
        "Texture2D t:register(t0);SamplerState s:register(s0);cbuffer C:register(b0){float4 gain;}"
        "float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{"
        "float4 c=t.SampleLevel(s,uv,0);clip(c.a-.2);return c*gain+float4(p.xy*.001,p.z,p.w);}","ps_5_0");
    // Regression first: the live D32F+S8 read-only source was rejected wholesale.
    const auto stencilPair=patch(check,vs,ps,stencilFacts());
    check(stencilPair.psDepthSrv==1 && stencilPair.psStencilSrv==2 && stencilPair.psCbRows==4,
          "native HUD cases: stencil uses separate shader-free SRV and fourth constant row");
    // D24 hardware quantizes incoming depth; comparing unquantized float Z
    // with its normalized stored value does not reproduce that comparison.
    refuses(check,vs,ps,stencilFacts(DXGI_FORMAT_R24_UNORM_X8_TYPELESS,DXGI_FORMAT_X24_TYPELESS_G8_UINT),
            "unsupported depth SRV format");
    auto d24Depth=depthFacts();d24Depth.depthSrvFormat=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    refuses(check,vs,ps,d24Depth,"unsupported depth SRV format");
    auto packedDepth=depthFacts();packedDepth.depthSrvFormat=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    check(patch(check,vs,ps,packedDepth).psStencilSrv==~0u,
          "native HUD cases: packed D32F depth needs no stencil SRV when disabled");
    const auto pair = patch(check,vs,ps,depthFacts());
    check(pair.vsCb == 1 && pair.psCb == 1 && pair.psDepthSrv == 1 && pair.psCbRows == 3,
          "native HUD cases: occupied CB/SRV slots are skipped");
    // Compare every original material word at its exact expected offset. Only
    // parsed SV_Position sources are renamed; sample/discard/export/literal
    // words stay exact. The independent GPU oracle below checks suffix behavior.
    const auto original = hud::detail::inspect(ps.data(),ps.size(),false);
    const auto changed = program(pair.ps,false);
    Words suffix; hud::detail::depthEpilogue(suffix,original.temps,pair.psCb,pair.psDepthSrv);
    size_t returns=0; for (const auto& in:original.body) returns += in.opcode==62;
    const size_t bodySize=original.t.size()-original.firstExec+returns*suffix.size();
    check(bodySize<=changed.size(),"native HUD cases: original material body retained");
    size_t cursor=changed.size()-bodySize;
    for (const auto& in:original.body) {
        if (in.opcode==62) cursor+=suffix.size();
        Words expected(original.t.begin()+in.at,original.t.begin()+in.at+in.length);
        for (size_t at:in.operand) if (operands::typeOf(original.t[at])==1 &&
            original.t[operands::indexWordAt(original.t,at)]==original.position) {
            expected[at-in.at]&=~(255u<<12);
            expected[operands::indexWordAt(original.t,at)-in.at]=original.temps;
        }
        check(std::equal(expected.begin(),expected.end(),changed.begin()+cursor),
              "native HUD cases: original material/UV/discard/export words preserved");
        cursor+=in.length;
    }
    check(cursor==changed.size(),"native HUD cases: original body ends at expected RET");
    const auto stenciled=program(stencilPair.ps,false);
    Words stencilSuffix;hud::detail::depthEpilogue(stencilSuffix,original.temps,stencilPair.psCb,stencilPair.psDepthSrv);
    hud::detail::stencilEpilogue(stencilSuffix,original.temps,stencilPair.psCb,stencilPair.psStencilSrv);
    cursor=stenciled.size()-(original.t.size()-original.firstExec+returns*stencilSuffix.size());
    for(const auto& in:original.body) {
        if(in.opcode==62) {
            check(std::equal(stencilSuffix.begin(),stencilSuffix.end(),stenciled.begin()+cursor),
                  "native HUD cases: both source tests precede every original PS return");
            cursor+=stencilSuffix.size();
        }
        Words expected(original.t.begin()+in.at,original.t.begin()+in.at+in.length);
        for(size_t at:in.operand)if(operands::typeOf(original.t[at])==1 &&
            original.t[operands::indexWordAt(original.t,at)]==original.position) {
            expected[at-in.at]&=~(255u<<12);
            expected[operands::indexWordAt(original.t,at)-in.at]=original.temps;
        }
        check(std::equal(expected.begin(),expected.end(),stenciled.begin()+cursor),
              "native HUD cases: stencil preserves original sample discard material and color words");
        cursor+=in.length;
    }
    check(cursor==stenciled.size(),"native HUD cases: stencil original body ends at expected RET");
    // Unit-test the normalized-mode PS emitter with a synthetic program. This
    // does not bypass public identity admission or embed the game shader.
    auto normalized=depthFacts();normalized.knownVs94SavedDenominator=true;
    const auto normalizedCode=hud::detail::words(hud::detail::patchProgram(original,pair.psCb,pair.varying,normalized,pair.psDepthSrv));
    unsigned literalW1=0;
    for (size_t at=2;at<normalizedCode.size();at+=dc::instructionLength(normalizedCode,at)) {
        if ((normalizedCode[at]&2047u)!=54) continue;
        const auto in=operands::parseInstr(normalizedCode,at);
        if (in.operand.size()!=2) continue;
        const size_t dst=in.operand[0],src=in.operand[1];
        if (normalizedCode[dst]==hud::detail::dst(0,8) && normalizedCode[operands::indexWordAt(normalizedCode,dst)]==original.temps &&
            normalizedCode[src]==0x00004001u && normalizedCode[src+1]==0x3f800000u) ++literalW1;
    }
    check(literalW1==1,"native HUD cases: exact normalized W1 restore, not interpolated physical W");
    auto occupiedPorts=dc::parseContainer(vs.data(),vs.size(),0x10050u);
    for (auto& chunk:occupiedPorts) {
        if (chunk.tag==hud::detail::kOsgn) {
            auto signature=dc::parseSignature(chunk.bytes);dc::SignatureElement reserved;
            reserved.name="SYNTHETIC_RESERVED";reserved.componentType=3;reserved.registerIndex=31;reserved.masks=0x0f0f;
            signature.push_back(reserved);chunk.bytes=dc::makeSignature(signature);
        } else if (hud::detail::programTag(chunk.tag)) {
            auto t=hud::detail::words(chunk.bytes);size_t at=2;
            while (at<t.size() && operands::isDeclaration(t[at]&2047u)) at+=dc::instructionLength(t,at);
            t.insert(t.begin()+at,{0x03000065u,0x001020f2u,31});chunk.bytes=hud::detail::bytes(t);
        }
    }
    refuses(check,dc::makeContainer(occupiedPorts),ps,depthFacts(),"no trailing free");
    auto badChecksum = vs; badChecksum[4] ^= 1;
    refuses(check,badChecksum,ps,depthFacts(),"checksum");
    auto contract = depthFacts(); contract.originalStencilDisabled = false;
    refuses(check,vs,ps,contract,"stencil disabled");
    contract = depthFacts(); contract.readOnlySingleSampleDepthNoBias = false;
    refuses(check,vs,ps,contract,"single sample");
    contract = depthFacts(); contract.depthSrvFormat = DXGI_FORMAT_D32_FLOAT;
    refuses(check,vs,ps,contract,"unsupported depth SRV format");
    contract=stencilFacts();contract.manualDepth=false;
    refuses(check,vs,ps,contract,"manual source-pixel");
    contract=stencilFacts();contract.originalStencilDisabled=true;
    refuses(check,vs,ps,contract,"active read-only EQUAL/KEEP");
    contract=stencilFacts();contract.stencilSrvFormat=DXGI_FORMAT_X24_TYPELESS_G8_UINT;
    refuses(check,vs,ps,contract,"format pair");
    contract=stencilFacts();contract.depthSrvFormat=DXGI_FORMAT_R32_FLOAT;
    refuses(check,vs,ps,contract,"format pair");
    contract=stencilFacts();contract.readOnlySingleSampleDepthNoBias=false;
    refuses(check,vs,ps,contract,"single sample");
    contract = facts(); contract.originalDepthStencilTestsDisabled = false;
    refuses(check,vs,ps,contract,"manual source-pixel");
    contract = facts(); contract.rawGameShadersAndOriginalViewport = false;
    refuses(check,vs,ps,contract,"RAW game");
    contract = depthFacts(); contract.knownVs94SavedDenominator = true;
    refuses(check,vs,ps,contract,"per-instance constant denominator");
    contract.vs94DenominatorConstantPerPrimitive = true;
    contract.verifiedVsHash = 0x94d5c556dfd6d705ull;
    refuses(check,vs,ps,contract,"identity mismatch"); // never infer a recipe from W1 or a label
    const auto depthPs = compile(check,"float main(float4 p:SV_Position):SV_Depth{return p.z;}","ps_5_0");
    refuses(check,vs,depthPs,depthFacts(),"PS-authored depth");
    const auto loopPs = compile(check,
        "cbuffer C:register(b0){float4 count;}float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{"
        "float4 c=p;[loop]for(int i=0;i<(int)count.x;++i){c+=float4(uv,0,0);if(c.x>100)break;}return c;}","ps_5_0");
    patch(check,vs,loopPs,depthFacts());
    const auto vertexPlan=hud::detail::inspect(vs.data(),vs.size(),true);
    const auto loopPrefix = [&](Words& t, bool loopWrite, bool earlyReturn) {
        size_t first=2;
        while (first<t.size() && operands::isDeclaration(t[first]&2047u)) first+=dc::instructionLength(t,first);
        Words loop={0x01000030u,0x03040003u,0x00004001u,1}; // LOOP; BREAKC_NZ true
        if (loopWrite) loop.insert(loop.end(),{0x05000036u,hud::detail::dst(2,15),vertexPlan.position,hud::detail::src(1),0});
        if (earlyReturn) loop.push_back(0x0100003eu);
        loop.push_back(0x01000016u); // ENDLOOP
        t.insert(t.begin()+first,loop.begin(),loop.end());
    };
    const auto materialLoopVs=mutate(vs,true,[&](Words& t){loopPrefix(t,false,false);});
    patch(check,materialLoopVs,ps,depthFacts());
    const auto unsafeLoopVs=mutate(vs,true,[&](Words& t){
        Words rebuilt{t[0],0};
        for (size_t at=2;at<t.size();at+=dc::instructionLength(t,at)) {
            const auto length=dc::instructionLength(t,at);
            if (!operands::isDeclaration(t[at]&2047u)) {
                const auto in=operands::parseInstr(t,at);const auto roles=hud::detail::shape(in.opcode);
                bool positionWrite=false;
                for (unsigned k=0;k<roles.destinations;++k) {
                    const size_t operand=in.operand[k];
                    positionWrite=positionWrite || (operands::typeOf(t[operand])==2 && t[operands::indexWordAt(t,operand)]==vertexPlan.position);
                }
                if (positionWrite) {rebuilt.push_back(0x0100003au);continue;} // NOP
            }
            rebuilt.insert(rebuilt.end(),t.begin()+at,t.begin()+at+length);
        }
        t=std::move(rebuilt);loopPrefix(t,true,false);
    });
    refuses(check,unsafeLoopVs,ps,depthFacts(),"incomplete position");
    const auto partialAfterLoop=mutate(materialLoopVs,true,[&](Words& t){
        for (size_t at=2;at<t.size();at+=dc::instructionLength(t,at)) if (!operands::isDeclaration(t[at]&2047u)) {
            const auto in=operands::parseInstr(t,at);const auto roles=hud::detail::shape(in.opcode);
            for (unsigned k=0;k<roles.destinations;++k) {
                const size_t operand=in.operand[k];
                if (operands::typeOf(t[operand])==2 && t[operands::indexWordAt(t,operand)]==vertexPlan.position)
                    t[operand]=(t[operand]&~(15u<<4))|(3u<<4);
            }
        }
    });
    refuses(check,partialAfterLoop,ps,depthFacts(),"incomplete position");
    const auto loopReturn=mutate(vs,true,[&](Words& t){loopPrefix(t,false,true);});
    refuses(check,loopReturn,ps,depthFacts(),"return inside VS loop");
    const auto unmatchedLoop=mutate(vs,true,[&](Words& t){
        loopPrefix(t,false,false);
        for (size_t at=2;at<t.size();at+=dc::instructionLength(t,at)) if ((t[at]&2047u)==22) {t.erase(t.begin()+at);break;}
    });
    refuses(check,unmatchedLoop,ps,depthFacts(),"inside VS loop");
    const operands::OperandParseOptions cbOptions{true,8};
    const Words relativeRow={0x04208e46u,1,0x0010000au,5};
    const Words offsetRow={0x06208e46u,1,302,0x0010003au,6};
    check(operands::operandLength(relativeRow,0,relativeRow.size(),cbOptions)==4 &&
          operands::operandLength(offsetRow,0,offsetRow.size(),cbOptions)==5,
          "native HUD cases: shared owner admits both TEMP CB row forms");
    const auto parserRefuses = [&](const Words& operand, bool optIn) {
        try { if (optIn) operands::operandLength(operand,0,operand.size(),cbOptions);
              else operands::operandLength(operand,0,operand.size()); }
        catch (const std::exception&) { return true; }
        return false;
    };
    check(parserRefuses(relativeRow,false) && parserRefuses(offsetRow,false),
          "native HUD cases: shared default refuses relative forms");
    for (unsigned variant=0;variant<9;++variant) {
        auto unsafe=offsetRow;
        if (variant==0) unsafe[3]=0x0010100au; // nested INPUT/SV_Position
        if (variant==1) unsafe[3]=0x0010700au; // nested resource
        if (variant==2) unsafe[3]|=2u<<22; // recursively relative TEMP
        if (variant==3) unsafe[4]=8; // not in declared TEMP bank
        if (variant==4) unsafe[0]=(unsafe[0]&~(255u<<12))|(2u<<12); // dynamic output
        if (variant==5) unsafe[0]|=2u<<22; // dynamic CB slot
        if (variant==6) unsafe[0]=(unsafe[0]&~(7u<<25))|(4u<<25); // immediate64+relative
        if (variant==7) unsafe.pop_back(); // truncated nested index
        if (variant==8) unsafe[3]=0x00100e46u; // vector, not scalar selector
        check(parserRefuses(unsafe,true),"native HUD cases: unsafe relative CB index refused");
    }
    const auto dynamicPs=compile(check,
        "cbuffer C:register(b0){float4 data[16];}"
        "float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{float4 c=p;"
        "[loop]for(uint i=0;i<(uint)data[0].x;++i){c+=data[i+2]*float4(uv,1,1);if(c.x>100)break;}return c;}","ps_5_0");
    const auto dynamicPair=patch(check,vs,dynamicPs,depthFacts());
    const auto dynamicOriginal=hud::detail::inspect(dynamicPs.data(),dynamicPs.size(),false);
    const auto dynamicWords=program(dynamicPair.ps,false);
    bool measuredRelative=false;
    for (const auto& in:dynamicOriginal.body) {
        bool strict=false;
        try { operands::parseInstr(dynamicOriginal.t,in.at); } catch (const std::exception&) { strict=true; }
        if (strict) {
            measuredRelative=true;
            check(std::search(dynamicWords.begin(),dynamicWords.end(),dynamicOriginal.t.begin()+in.at,
                              dynamicOriginal.t.begin()+in.at+in.length)!=dynamicWords.end(),
                  "native HUD cases: relative material instruction bytes preserved");
        }
    }
    check(measuredRelative,"native HUD cases: compiled loop actually used dynamic CB indexing");
    const auto gatherPs=compile(check,
        "Texture2D<float4> t:register(t0);SamplerState s:register(s0);"
        "float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{return t.Gather(s,uv)+p;}","ps_5_0");
    patch(check,vs,gatherPs,depthFacts());
    const auto constantPs=compile(check,"float4 main():SV_Target{return float4(1,.5,.25,1);}","ps_5_0");
    const auto originalConstant=hud::detail::inspect(constantPs.data(),constantPs.size(),false);
    check(originalConstant.in.empty() && originalConstant.lastInputEnd==0,
          "native HUD cases: compiled constant PS really has no original inputs");
    const auto noFlagsConstant=mutate(constantPs,false,[](Words& t){
        for (size_t at=2;at<t.size();) {
            const auto length=dc::instructionLength(t,at);
            if ((t[at]&2047u)==106) t.erase(t.begin()+at,t.begin()+at+length);
            else at+=length;
        }
    });
    for (const auto* constant:{&constantPs,&noFlagsConstant}) for (bool manual:{false,true})
        inputlessDeclarations(check,patch(check,vs,*constant,manual?depthFacts():facts()));
    const auto noPosition = compile(check,"float4 main(float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);}","ps_5_0");
    const auto userFirstVs = compile(check,
        "struct O{float2 uv:TEXCOORD0;float4 p:SV_Position;};"
        "O main(float4 p:POSITION,float2 uv:TEXCOORD0){O o;o.uv=uv;o.p=p;return o;}","vs_5_0");
    patch(check,userFirstVs,noPosition,depthFacts());
    auto occupiedSrv = mutate(ps,false,[](Words& t) {
        size_t insert = 2;
        if ((t[2] & 2047u) == 106) insert += dc::instructionLength(t,2);
        for (uint32_t slot = 1; slot < 128; ++slot)
            t.insert(t.begin() + insert,{0x04001858u,0x00107000u,slot,0x5555u});
    });
    refuses(check,vs,occupiedSrv,depthFacts(),"no free PS depth SRV");
    auto relativeOutput = mutate(vs,true,[](Words& t) {
        for (size_t at = 2; at < t.size(); at += dc::instructionLength(t,at)) {
            const uint32_t op = t[at] & 2047u;
            if (operands::isDeclaration(op)) continue;
            const auto instruction = operands::parseInstr(t,at);
            for (size_t operand : instruction.operand) if (operands::typeOf(t[operand]) == 2) {
                t[operand] |= 2u << 22; return;
            }
        }
        throw std::runtime_error("native HUD cases: output mutation was not exercised");
    });
    refuses(check,relativeOutput,ps,depthFacts(),"relative or 64-bit");
    // GE roles and both SINCOS destinations are checked separately; a generic
    // SINCOS toy is still refused because it has no pinned recipe identity.
    const auto ge = hud::detail::shape(29), sincos = hud::detail::shape(77);
    check(ge.destinations == 1 && ge.operands == 3 && sincos.destinations == 2 && sincos.operands == 3,
          "native HUD cases: GE and multi-destination SINCOS roles");
    const auto trigVs=compile(check,
        "float4 main(float4 p:POSITION):SV_Position{float s,c;sincos(p.x,s,c);return p+float4(s,c,0,0);}","vs_5_0");
    const auto trigProgram=program(trigVs,true);
    bool sawTrig=false;
    for(size_t at=2;at<trigProgram.size();at+=dc::instructionLength(trigProgram,at))sawTrig=sawTrig || (trigProgram[at]&2047u)==77;
    check(sawTrig,"native HUD cases: compiled trigonometric toy contains actual SINCOS");
    auto spoofed=facts();spoofed.verifiedVsHash=0xF8D8A92E96419901ull;
    refuses(check,trigVs,ps,spoofed,"unsupported opcode 77");
    check(!hud::detail::exactIconCore(trigVs.data(),trigVs.size(),spoofed.verifiedVsHash),
          "native HUD cases: a claimed icon hash cannot admit another shader");
    const auto inspectedTrig=hud::detail::inspect(trigVs.data(),trigVs.size(),true,true);
    const auto patchedTrig=hud::detail::words(hud::detail::patchProgram(inspectedTrig,7,7,facts(),~0u));
    for(const auto& instruction:inspectedTrig.body)if(instruction.opcode==77)
        check(std::search(patchedTrig.begin(),patchedTrig.end(),inspectedTrig.t.begin()+instruction.at,
              inspectedTrig.t.begin()+instruction.at+instruction.length)!=patchedTrig.end(),
              "native HUD cases: supported SINCOS instruction and both destinations are unchanged");
    hud::ViewportConstants constants;
    check(hud::viewportConstants(3,2,24,18,.125f,.875f,constants),"native HUD cases: original viewport packed");
    check(constants.scale[0] == 12 && constants.scale[1] == -9 && constants.scale[2] == .75f &&
          constants.bias[0] == 15 && constants.bias[1] == 11 && constants.bias[2] == .125f,
          "native HUD cases: original viewport equations");
    check(!hud::manualDepthConstants(0,true,32,24,constants) && constants.depthTest[1] == 0,
          "native HUD cases: invalid depth comparison clears row");
    check(sizeof(constants)==64 && hud::manualStencilConstants(3,0x41,0x80,constants) &&
          constants.stencilTest[0]==3 && constants.stencilTest[1]==0x41 &&
          constants.stencilTest[2]==0x80 && constants.stencilTest[3]==1,
          "native HUD cases: exact uint stencil reference and read mask packed");
    for(uint32_t function:{0u,1u,2u,4u,5u,6u,7u,8u,9u}) {
        check(!hud::manualStencilConstants(function,0,0x80,constants) && constants.stencilTest[3]==0,
              "native HUD cases: non-EQUAL stencil comparison refuses and disables stale row");
    }
    check(!hud::manualStencilConstants(3,256,0x80,constants) &&
          !hud::manualStencilConstants(3,0,256,constants),"native HUD cases: stencil reference and mask are eight-bit");
    check(hud::manualStencilConstants(3,255,0,constants),"native HUD cases: zero read mask is valid EQUAL");
    check(!hud::viewportConstants(0,0,0,1,0,1,constants) && constants.scale[0] == 0,
          "native HUD cases: invalid viewport clears constants");
    return check.count;
}

inline bool comparison(unsigned function, float a, float b) {
    switch (function) {
    case 1:return false; case 2:return a<b; case 3:return a==b; case 4:return a<=b;
    case 5:return a>b; case 6:return a!=b; case 7:return a>=b; case 8:return true;
    default:throw std::runtime_error("native HUD cases: invalid comparison oracle");
    }
}


// Native D32F/S8 depth/stencil, with an independent original-pixel bitmask
// oracle. The phase matrix only translates X; the oracle projects each vertex
// and derives barycentric source positions without production mapping helpers.
inline unsigned runStencilGpu(ID3D11Device* device, ID3D11DeviceContext* context) {
    Checks check;context->ClearState();
    constexpr unsigned width=32,height=24;
    const auto originalVs=compile(check,
        "struct O{float4 p:SV_Position;float2 uv:TEXCOORD0;};"
        "O main(float4 p:POSITION,float2 uv:TEXCOORD0){O o;o.p=p;o.uv=uv;return o;}","vs_5_0");
    const auto originalPs=compile(check,
        "Texture2D<float4> a:register(t0);Texture2D<float4> b:register(t2);"
        "struct O{float4 p:SV_Target0;float4 m:SV_Target1;};"
        "O main(float4 p:SV_Position,float2 uv:TEXCOORD0){clip(uv.x-.08);O o;o.p=p;"
        "o.m=float4(uv,p.z,1)+a.Load(int3(0,0,0))+b.Load(int3(0,0,0));"
        "[branch]if(uv.x>.55){o.m.z+=.25;return o;}return o;}","ps_5_0");
    const D3D11_INPUT_ELEMENT_DESC elements[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> layout;
    check.hr(device->CreateInputLayout(elements,2,originalVs.data(),originalVs.size(),&layout),"stencil: layout");
    auto makeBuffer=[&](UINT size,UINT flags){
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=size;desc.BindFlags=flags;
        ComPtr<ID3D11Buffer> value;check.hr(device->CreateBuffer(&desc,nullptr,&value),"stencil: buffer");return value;
    };
    struct Vertex {float clip[4],uv[2];};
    const Vertex vertices[]={{{-.875f,-.875f,.5f,1},{0,0}},
                             {{-1.75f,1.75f,1,2},{0,1}},
                             {{1.3125f,-1.3125f,.75f,1.5f},{1,0}}};
    auto vb=makeBuffer(sizeof(vertices),D3D11_BIND_VERTEX_BUFFER);
    auto matrixCb=makeBuffer(sizeof(hud::MatrixConstants),D3D11_BIND_CONSTANT_BUFFER);
    auto viewportCb=makeBuffer(sizeof(hud::ViewportConstants),D3D11_BIND_CONSTANT_BUFFER);
    context->UpdateSubresource(vb.Get(),0,nullptr,vertices,0,0);
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;
    desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> output[2],staging[2];ComPtr<ID3D11RenderTargetView> targets[2];
    for(unsigned i=0;i<2;++i){
        check.hr(device->CreateTexture2D(&desc,nullptr,&output[i]),"stencil: output");
        check.hr(device->CreateRenderTargetView(output[i].Get(),nullptr,&targets[i]),"stencil: RTV");
        auto stage=desc;stage.BindFlags=0;stage.Usage=D3D11_USAGE_STAGING;stage.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check.hr(device->CreateTexture2D(&stage,nullptr,&staging[i]),"stencil: output staging");
    }
    const Pixel materialPixels[2]={{.0625f,.125f,.25f,.5f},{.125f,.0625f,.5f,.25f}};
    ComPtr<ID3D11Texture2D> materials[2];ComPtr<ID3D11ShaderResourceView> materialViews[2];
    for(unsigned i=0;i<2;++i){
        auto texture=desc;texture.Width=texture.Height=1;texture.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{&materialPixels[i],sizeof(Pixel),0};
        check.hr(device->CreateTexture2D(&texture,&data,&materials[i]),"stencil: material texture");
        check.hr(device->CreateShaderResourceView(materials[i].Get(),nullptr,&materialViews[i]),"stencil: material SRV");
    }
    D3D11_RASTERIZER_DESC rasterDesc{};rasterDesc.FillMode=D3D11_FILL_SOLID;
    rasterDesc.CullMode=D3D11_CULL_NONE;rasterDesc.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> raster;
    check.hr(device->CreateRasterizerState(&rasterDesc,&raster),"stencil: raster");
    D3D11_DEPTH_STENCIL_DESC disabledDesc{};ComPtr<ID3D11DepthStencilState> disabled;
    check.hr(device->CreateDepthStencilState(&disabledDesc,&disabled),"stencil: phase depth/stencil disabled");
    unsigned visible=0,hidden=0,depthOff=0,sourcePixelDifferences=0;
    {
        const DXGI_FORMAT resourceFormat=DXGI_FORMAT_R32G8X24_TYPELESS;
        const DXGI_FORMAT depthFormat=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        const DXGI_FORMAT stencilFormat=DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
        struct Depth32 {float depth;uint32_t stencil;};
        std::array<Depth32,width*height> data32{};
        std::array<uint32_t,width*height> sourceStencil{};std::array<float,width*height> sourceDepth{};
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
            const unsigned i=y*width+x;
            const uint32_t bit=((x/5+y/7)&1)?0x80u:0u;
            sourceStencil[i]=bit|((x+3*y)&0x7fu);
            const float depth=(x%3==0)?.75f:.25f;
            sourceDepth[i]=depth;
            data32[i]={depth,sourceStencil[i]};
        }
        auto sourceDesc=desc;sourceDesc.Format=resourceFormat;
        sourceDesc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initial{data32.data(),width*sizeof(Depth32),0};
        ComPtr<ID3D11Texture2D> source,sourceStaging;
        check.hr(device->CreateTexture2D(&sourceDesc,&initial,&source),"stencil: exact source DS family");
        auto readDesc=sourceDesc;readDesc.BindFlags=0;readDesc.Usage=D3D11_USAGE_STAGING;readDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check.hr(device->CreateTexture2D(&readDesc,nullptr,&sourceStaging),"stencil: source staging");
        D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc{};viewDesc.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        viewDesc.Texture2D.MipLevels=1;viewDesc.Format=depthFormat;
        ComPtr<ID3D11ShaderResourceView> depthView,stencilView;
        check.hr(device->CreateShaderResourceView(source.Get(),&viewDesc,&depthView),"stencil: float R depth view");
        viewDesc.Format=stencilFormat;
        check.hr(device->CreateShaderResourceView(source.Get(),&viewDesc,&stencilView),"stencil: uint G stencil view");
        const auto pair=patch(check,originalVs,originalPs,stencilFacts(depthFormat,stencilFormat));
        check(pair.psDepthSrv==1 && pair.psStencilSrv==3 && pair.psCbRows==4,
              "stencil: occupied material SRVs skipped and depth/stencil distinct");
        ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;
        check.hr(device->CreateVertexShader(pair.vs.data(),pair.vs.size(),nullptr,&vs),"stencil: patched VS");
        check.hr(device->CreatePixelShader(pair.ps.data(),pair.ps.size(),nullptr,&ps),"stencil: patched PS");
        context->IASetInputLayout(layout.Get());UINT stride=sizeof(Vertex),offset=0;ID3D11Buffer* vertex=vb.Get();
        context->IASetVertexBuffers(0,1,&vertex,&stride,&offset);context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->RSSetState(raster.Get());context->OMSetDepthStencilState(disabled.Get(),0);
        const D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};context->RSSetViewports(1,&viewport);
        context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
        ID3D11ShaderResourceView* materialSrvs[]={materialViews[0].Get(),nullptr,materialViews[1].Get()};
        context->PSSetShaderResources(0,3,materialSrvs);
        ID3D11ShaderResourceView* srv=depthView.Get();context->PSSetShaderResources(pair.psDepthSrv,1,&srv);
        srv=stencilView.Get();context->PSSetShaderResources(pair.psStencilSrv,1,&srv);
        ID3D11Buffer* cb=matrixCb.Get();context->VSSetConstantBuffers(pair.vsCb,1,&cb);
        cb=viewportCb.Get();context->PSSetConstantBuffers(pair.psCb,1,&cb);
        ID3D11RenderTargetView* rt[]={targets[0].Get(),targets[1].Get()};context->OMSetRenderTargets(2,rt,nullptr);
        for(unsigned multiplier:{2u,3u})for(unsigned phase=0;phase<multiplier;++phase)
        for(bool depthEnabled:{false,true})for(uint32_t mask:{0u,0x80u,0xffu})for(uint32_t reference:{0u,0x41u,0x80u}) {
            const float fraction=phase?float(phase)/multiplier:1.f;
            const float shift=.625f*(1-fraction);
            const hud::MatrixConstants matrix{{{1,0,shift,0},{0,1,0,0},{0,0,0,0},{0,0,0,1}}};
            hud::ViewportConstants constants;
            check(hud::viewportConstants(0,0,float(width),float(height),0,1,constants) &&
                  hud::manualDepthConstants(7,depthEnabled,width,height,constants) &&
                  hud::manualStencilConstants(3,reference,mask,constants),"stencil: EQUAL/GREATER_EQUAL constants");
            context->UpdateSubresource(matrixCb.Get(),0,nullptr,&matrix,0,0);
            context->UpdateSubresource(viewportCb.Get(),0,nullptr,&constants,0,0);
            const float clear[4]={-99,-99,-99,-99};for(auto& target:targets)context->ClearRenderTargetView(target.Get(),clear);
            context->Draw(3,0);
            std::array<std::vector<Pixel>,2> image;
            for(unsigned c=0;c<2;++c){
                context->CopyResource(staging[c].Get(),output[c].Get());D3D11_MAPPED_SUBRESOURCE read{};
                check.hr(context->Map(staging[c].Get(),0,D3D11_MAP_READ,0,&read),"stencil: phase output readback");
                image[c].resize(width*height);
                for(unsigned y=0;y<height;++y)std::memcpy(image[c].data()+y*width,static_cast<const BYTE*>(read.pData)+y*read.RowPitch,width*sizeof(Pixel));
                context->Unmap(staging[c].Get(),0);
            }
            double x[3]{},y[3]{};
            for(unsigned i=0;i<3;++i){
                x[i]=std::round(((vertices[i].clip[0]+shift)/vertices[i].clip[3]*.5+.5)*width*256)/256;
                y[i]=std::round((.5-vertices[i].clip[1]/vertices[i].clip[3]*.5)*height*256)/256;
            }
            const double det=(y[1]-y[2])*(x[0]-x[2])+(x[2]-x[1])*(y[0]-y[2]);
            for(unsigned py=0;py<height;++py)for(unsigned px=0;px<width;++px){
                const double cx=px+.5,cy=py+.5;
                double weights[3]={((y[1]-y[2])*(cx-x[2])+(x[2]-x[1])*(cy-y[2]))/det,
                    ((y[2]-y[0])*(cx-x[2])+(x[0]-x[2])*(cy-y[2]))/det,0};
                weights[2]=1-weights[0]-weights[1];
                if(weights[0]<.025 || weights[1]<.025 || weights[2]<.025)continue;
                double total=0;for(unsigned i=0;i<3;++i){weights[i]/=vertices[i].clip[3];total+=weights[i];}
                double original[4]{},uv[2]{};
                for(unsigned i=0;i<3;++i){for(unsigned c=0;c<4;++c)original[c]+=weights[i]/total*vertices[i].clip[c];
                    for(unsigned c=0;c<2;++c)uv[c]+=weights[i]/total*vertices[i].uv[c];}
                const double sourceX=(original[0]/original[3]*.5+.5)*width;
                const double sourceY=(.5-original[1]/original[3]*.5)*height;
                if(sourceX<0 || sourceY<0 || sourceX>=width || sourceY>=height ||
                   std::fabs(sourceX-std::round(sourceX))<.003 || std::fabs(sourceY-std::round(sourceY))<.003 ||
                   std::fabs(uv[0]-.08)<.002 || std::fabs(uv[0]-.55)<.002)continue;
                const unsigned sourceIndex=unsigned(sourceY)*width+unsigned(sourceX);
                const bool stencilPass=(sourceStencil[sourceIndex]&mask)==(reference&mask);
                const bool pass=stencilPass && (!depthEnabled || .5f>=sourceDepth[sourceIndex]) && uv[0]>=.08;
                const bool actual=image[0][py*width+px][0]!=-99;
                check(actual==pass,"stencil: independent original-B mask/depth coverage");
                if(!depthEnabled)++depthOff;
                if(mask==0x80 && phase && ((sourceStencil[py*width+px]&mask)==(reference&mask))!=stencilPass)++sourcePixelDifferences;
                if(!pass){++hidden;check(image[1][py*width+px][0]==-99,"stencil: reject kills every MRT");continue;}
                ++visible;
                const double expected[4]={sourceX,sourceY,.5,original[3]};
                for(unsigned c=0;c<4;++c)check(std::fabs(image[0][py*width+px][c]-expected[c])<.002,
                    "stencil: original source clip and depth preserved");
                const double material[4]={uv[0]+.1875,uv[1]+.1875,.5+.75+(uv[0]>.55?.25:0),1.75};
                for(unsigned c=0;c<4;++c)check(std::fabs(image[1][py*width+px][c]-material[c])<.002,
                    "stencil: original material sampling and interpolation preserved");
            }
        }
        // Reading source after all phases proves the source depth AND stencil
        // remained unchanged, including low bits ignored by the read mask.
        ID3D11ShaderResourceView* none[4]{};context->PSSetShaderResources(0,4,none);
        context->CopyResource(sourceStaging.Get(),source.Get());D3D11_MAPPED_SUBRESOURCE read{};
        check.hr(context->Map(sourceStaging.Get(),0,D3D11_MAP_READ,0,&read),"stencil: source immutability readback");
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
            const auto* row=static_cast<const BYTE*>(read.pData)+y*read.RowPitch;
            Depth32 value{};std::memcpy(&value,row+x*sizeof(value),sizeof(value));
            check(value.depth==data32[y*width+x].depth && (value.stencil&255)==sourceStencil[y*width+x],
                  "stencil: D32F/S8 source unchanged");
        }
        context->Unmap(sourceStaging.Get(),0);
    }
    check(visible>100 && hidden>100 && depthOff>100 && sourcePixelDifferences>100,
          "stencil: visible hidden depth-disabled and moved-source cases executed");
    std::printf("native HUD stencil: checks=%u visible=%u hidden=%u depth_off=%u source_pixel_counterexamples=%u\n",
                check.count,visible,hidden,depthOff,sourcePixelDifferences);
    context->ClearState();return check.count;
}

// The fixture owner supplies its WARP device/context. This function never creates
// an adapter and clears that private context before/after its resource use.
inline unsigned runGpu(ID3D11Device* device, ID3D11DeviceContext* context) {
    Checks check; check(device && context,"native HUD cases: private GPU fixture available");
    constexpr unsigned width=16,height=12;
    const auto vsBytes = compile(check,
        "struct O{float4 p:SV_Position;float2 uv:TEXCOORD0;};"
        "O main(float4 p:POSITION,float2 uv:TEXCOORD0){O o;o.p=p;o.uv=uv;return o;}","vs_5_0");
    const auto psBytes = compile(check,
        "struct O{float4 p:SV_Target0;float4 uv:SV_Target1;};"
        "O main(float4 p:SV_Position,float2 uv:TEXCOORD0){clip(uv.x-.1);O o;o.p=p;o.uv=float4(uv,p.zw);return o;}","ps_5_0");
    const auto pair = patch(check,vsBytes,psBytes,depthFacts());
    context->ClearState();
    ComPtr<ID3D11VertexShader> vs, rawVs; ComPtr<ID3D11PixelShader> ps, rawPs;
    check.hr(device->CreateVertexShader(vsBytes.data(),vsBytes.size(),nullptr,&rawVs),"native HUD cases: original control VS");
    check.hr(device->CreatePixelShader(psBytes.data(),psBytes.size(),nullptr,&rawPs),"native HUD cases: original control PS");
    check.hr(device->CreateVertexShader(pair.vs.data(),pair.vs.size(),nullptr,&vs),"native HUD cases: patched VS creation");
    check.hr(device->CreatePixelShader(pair.ps.data(),pair.ps.size(),nullptr,&ps),"native HUD cases: patched PS creation");
    D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> layout;
    check.hr(device->CreateInputLayout(elements,2,vsBytes.data(),vsBytes.size(),&layout),"native HUD cases: input layout");
    auto buffer = [&](UINT bytes,UINT flags) {
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=bytes;desc.BindFlags=flags;ComPtr<ID3D11Buffer> value;
        check.hr(device->CreateBuffer(&desc,nullptr,&value),"native HUD cases: fixture buffer");return value;
    };
    struct Vertex {float clip[4],uv[2];};
    auto vertices=buffer(3*sizeof(Vertex),D3D11_BIND_VERTEX_BUFFER);
    auto matrixBuffer=buffer(sizeof(hud::MatrixConstants),D3D11_BIND_CONSTANT_BUFFER);
    auto viewportBuffer=buffer(sizeof(hud::ViewportConstants),D3D11_BIND_CONSTANT_BUFFER);
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> output[2],staging[2];ComPtr<ID3D11RenderTargetView> target[2];
    for (unsigned i=0;i<2;++i) {
        check.hr(device->CreateTexture2D(&desc,nullptr,&output[i]),"native HUD cases: output texture");
        check.hr(device->CreateRenderTargetView(output[i].Get(),nullptr,&target[i]),"native HUD cases: output view");
        auto stage=desc;stage.BindFlags=0;stage.Usage=D3D11_USAGE_STAGING;stage.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check.hr(device->CreateTexture2D(&stage,nullptr,&staging[i]),"native HUD cases: readback texture");
    }
    std::array<float,width*height> depth{};
    for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x) depth[y*width+x]=float(x%3+1)*.25f;
    desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{depth.data(),width*sizeof(float),0};ComPtr<ID3D11Texture2D> sourceDepth;
    check.hr(device->CreateTexture2D(&desc,&data,&sourceDepth),"native HUD cases: original B depth");
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R32_FLOAT;view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;view.Texture2D.MipLevels=1;
    ComPtr<ID3D11ShaderResourceView> depthView;
    check.hr(device->CreateShaderResourceView(sourceDepth.Get(),&view,&depthView),"native HUD cases: B depth view");
    D3D11_RASTERIZER_DESC rasterDesc{};rasterDesc.FillMode=D3D11_FILL_SOLID;rasterDesc.CullMode=D3D11_CULL_NONE;rasterDesc.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> raster;check.hr(device->CreateRasterizerState(&rasterDesc,&raster),"native HUD cases: raster state");
    D3D11_DEPTH_STENCIL_DESC noDepth{};ComPtr<ID3D11DepthStencilState> disabled;
    check.hr(device->CreateDepthStencilState(&noDepth,&disabled),"native HUD cases: phase depth/stencil disabled");
    const D3D11_VIEWPORT viewport{1,1,14,10,.125f,.875f};
    unsigned inspected=0,visible=0,hidden=0,rawConventionControls=0;
    for (bool unitW : {false,true}) for (unsigned family=0;family<4;++family)
    for (unsigned function=1;function<=8;++function) for (bool translated : {false,true}) {
        Vertex v[3]{};const float xy[3][2]={{-.75f,-.75f},{-.75f,.75f},{.75f,-.75f}},uv[3][2]={{0,1},{0,-1},{2,1}};
        for (unsigned i=0;i<3;++i) {
            const float w=unitW ? 1.0f : float(i*2+1);
            v[i]={{xy[i][0]*w,xy[i][1]*w,family==0?0:family==1?w:family==2?.5f*w:.025f,w},{uv[i][0],uv[i][1]}};
        }
        const float translation=translated ? .25f : 0;
        const hud::MatrixConstants matrix{{{1,0,translation,0},{0,1,0,0},{0,0,0,0},{0,0,0,1}}};
        hud::ViewportConstants constants;
        check(hud::viewportConstants(viewport.TopLeftX,viewport.TopLeftY,viewport.Width,viewport.Height,
                                    viewport.MinDepth,viewport.MaxDepth,constants),"native HUD cases: viewport constants");
        check(hud::manualDepthConstants(function,true,width,height,constants),"native HUD cases: comparison constants");
        context->UpdateSubresource(vertices.Get(),0,nullptr,v,0,0);
        context->UpdateSubresource(matrixBuffer.Get(),0,nullptr,&matrix,0,0);
        context->UpdateSubresource(viewportBuffer.Get(),0,nullptr,&constants,0,0);
        const float clear[4]={-99,-99,-99,-99};
        ID3D11RenderTargetView* targets[]={target[0].Get(),target[1].Get()};
        for (auto* t:targets) context->ClearRenderTargetView(t,clear);
        context->OMSetRenderTargets(2,targets,nullptr);context->OMSetDepthStencilState(disabled.Get(),0);
        context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
        ID3D11Buffer* cb=matrixBuffer.Get();context->VSSetConstantBuffers(pair.vsCb,1,&cb);cb=viewportBuffer.Get();context->PSSetConstantBuffers(pair.psCb,1,&cb);
        ID3D11ShaderResourceView* srv=depthView.Get();context->PSSetShaderResources(pair.psDepthSrv,1,&srv);
        ID3D11Buffer* vb=vertices.Get();UINT stride=sizeof(Vertex),offset=0;context->IASetVertexBuffers(0,1,&vb,&stride,&offset);
        context->IASetInputLayout(layout.Get());context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->RSSetViewports(1,&viewport);context->RSSetState(raster.Get());context->Draw(3,0);
        std::array<std::vector<Pixel>,2> image;
        for (unsigned i=0;i<2;++i) {
            context->CopyResource(staging[i].Get(),output[i].Get());D3D11_MAPPED_SUBRESOURCE mapped{};
            check.hr(context->Map(staging[i].Get(),0,D3D11_MAP_READ,0,&mapped),"native HUD cases: output map");image[i].resize(width*height);
            for (unsigned y=0;y<height;++y) std::memcpy(image[i].data()+y*width,static_cast<const BYTE*>(mapped.pData)+y*mapped.RowPitch,width*sizeof(Pixel));
            context->Unmap(staging[i].Get(),0);
        }
        std::vector<Pixel> rawControl;
        if (!translated) {
            // Decisive native convention control: no patcher or reconstructed
            // varying participates in the original PS's SV_Position.w export.
            for (auto* t:targets) context->ClearRenderTargetView(t,clear);
            context->VSSetShader(rawVs.Get(),nullptr,0);context->PSSetShader(rawPs.Get(),nullptr,0);
            context->Draw(3,0);context->CopyResource(staging[0].Get(),output[0].Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check.hr(context->Map(staging[0].Get(),0,D3D11_MAP_READ,0,&mapped),"native HUD cases: original W control map");
            rawControl.resize(width*height);
            for (unsigned y=0;y<height;++y) std::memcpy(rawControl.data()+y*width,static_cast<const BYTE*>(mapped.pData)+y*mapped.RowPitch,width*sizeof(Pixel));
            context->Unmap(staging[0].Get(),0);
        }
        double sx[3]{},sy[3]{};
        for (unsigned i=0;i<3;++i) {
            sx[i]=viewport.TopLeftX+(v[i].clip[0]+translation)/v[i].clip[3]*viewport.Width*.5+viewport.Width*.5;
            sy[i]=viewport.TopLeftY-v[i].clip[1]/v[i].clip[3]*viewport.Height*.5+viewport.Height*.5;
            sx[i]=std::round(sx[i]*256)/256;sy[i]=std::round(sy[i]*256)/256;
        }
        const double denominator=(sy[1]-sy[2])*(sx[0]-sx[2])+(sx[2]-sx[1])*(sy[0]-sy[2]);
        for (unsigned y=2;y<10;++y) for (unsigned x=2;x<14;++x) {
            const double px=x+.5,py=y+.5;
            double weights[3]={((sy[1]-sy[2])*(px-sx[2])+(sx[2]-sx[1])*(py-sy[2]))/denominator,
                               ((sy[2]-sy[0])*(px-sx[2])+(sx[0]-sx[2])*(py-sy[2]))/denominator,0};
            weights[2]=1-weights[0]-weights[1];
            if (weights[0]<.03 || weights[1]<.03 || weights[2]<.03) continue;
            double sum=0;for (unsigned i=0;i<3;++i) {weights[i]/=v[i].clip[3];sum+=weights[i];}
            double clip[4]{},tex[2]{};
            for (unsigned i=0;i<3;++i) {
                for (unsigned c=0;c<4;++c) clip[c]+=weights[i]/sum*v[i].clip[c];
                for (unsigned c=0;c<2;++c) tex[c]+=weights[i]/sum*v[i].uv[c];
            }
            const double sourceX=constants.bias[0]+clip[0]/clip[3]*constants.scale[0];
            const double sourceY=constants.bias[1]+clip[1]/clip[3]*constants.scale[1];
            const double sourceZ=constants.bias[2]+clip[2]/clip[3]*constants.scale[2];
            if (sourceX<0 || sourceX>=width || sourceY<0 || sourceY>=height || std::fabs(tex[0]-.1)<.002 ||
                std::fabs(sourceX-std::round(sourceX))<.002 || std::fabs(sourceY-std::round(sourceY))<.002) continue;
            const float incoming=family==2 ? .5f : static_cast<float>(sourceZ);
            const bool pass=tex[0]>=.1 && comparison(function,incoming,depth[static_cast<unsigned>(sourceY)*width+static_cast<unsigned>(sourceX)]);
            const auto& actual=image[0][y*width+x];
            check((actual[0]!=-99)==pass,"native HUD cases: original B pixel/depth/discard coverage");++inspected;
            if (!pass) {++hidden;continue;}++visible;
            if (!translated) {
                const auto& native=rawControl[y*width+x];
                check(native[0]!=-99,"native HUD cases: original control covered same pixel");
                check(std::fabs(native[3]-actual[3])<.00005,"native HUD cases: original PS SV_Position.w equals patched source W");
                if (std::fabs(native[3]-1.0f/native[3])>.5f) ++rawConventionControls;
            }
            const double expected[]={sourceX,sourceY,sourceZ,clip[3]};
            for (unsigned c=0;c<4;++c) {
                const bool agrees=std::fabs(actual[c]-expected[c])<.00025;
                if (!agrees) throw std::runtime_error("native HUD XYZW mismatch component="+std::to_string(c)+
                    " family="+std::to_string(family)+" expected="+std::to_string(expected[c])+" actual="+std::to_string(actual[c]));
                check(agrees,"native HUD cases: source XYZW/W1/metric readback");
            }
            check(std::fabs(image[1][y*width+x][0]-tex[0])<.00002 && std::fabs(image[1][y*width+x][1]-tex[1])<.00002,
                  "native HUD cases: natural original user varying interpolation");
        }
    }
    check(inspected>1000 && visible>100 && hidden>100,"native HUD cases: visible and occluded pixels exercised");
    // Execute a material loop with actual dynamic CB rows. Distinct source
    // and private CB slots must preserve its original index TEMP and values.
    const auto dynamicPsBytes=compile(check,
        "cbuffer C:register(b0){float4 data[16];}"
        "float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target{float4 c=p+float4(uv,0,0);"
        "[loop]for(uint i=0;i<(uint)data[0].x;++i)c+=data[i+2];return c;}","ps_5_0");
    const auto dynamicPair=patch(check,vsBytes,dynamicPsBytes,depthFacts());
    check(dynamicPair.psCb!=0,"native HUD cases: dynamic material CB is not overwritten");
    ComPtr<ID3D11VertexShader> dynamicVs;ComPtr<ID3D11PixelShader> dynamicPs;
    check.hr(device->CreateVertexShader(dynamicPair.vs.data(),dynamicPair.vs.size(),nullptr,&dynamicVs),"native HUD cases: dynamic-loop VS");
    check.hr(device->CreatePixelShader(dynamicPair.ps.data(),dynamicPair.ps.size(),nullptr,&dynamicPs),"native HUD cases: dynamic-loop PS");
    auto materialBuffer=buffer(16*sizeof(Pixel),D3D11_BIND_CONSTANT_BUFFER);
    Pixel rows[16]{};rows[0][0]=3;rows[2]={1,2,3,4};rows[3]={10,20,30,40};rows[4]={100,200,300,400};
    const Vertex triangle[3]={{{-.75f,-.75f,.5f,1},{.5f,.25f}},{{-.75f,.75f,.5f,1},{.5f,.25f}},{{.75f,-.75f,.5f,1},{.5f,.25f}}};
    const hud::MatrixConstants identity{{{1,0,0,0},{0,1,0,0},{0,0,0,0},{0,0,0,1}}};
    hud::ViewportConstants constants;
    check(hud::viewportConstants(1,1,14,10,.125f,.875f,constants) && hud::manualDepthConstants(8,true,width,height,constants),
          "native HUD cases: dynamic-loop viewport");
    context->UpdateSubresource(materialBuffer.Get(),0,nullptr,rows,0,0);
    context->UpdateSubresource(vertices.Get(),0,nullptr,triangle,0,0);
    context->UpdateSubresource(matrixBuffer.Get(),0,nullptr,&identity,0,0);
    context->UpdateSubresource(viewportBuffer.Get(),0,nullptr,&constants,0,0);
    ID3D11Buffer* cb=materialBuffer.Get();context->PSSetConstantBuffers(0,1,&cb);
    cb=viewportBuffer.Get();context->PSSetConstantBuffers(dynamicPair.psCb,1,&cb);
    cb=matrixBuffer.Get();context->VSSetConstantBuffers(dynamicPair.vsCb,1,&cb);
    ID3D11ShaderResourceView* depthSrv=depthView.Get();context->PSSetShaderResources(dynamicPair.psDepthSrv,1,&depthSrv);
    context->VSSetShader(dynamicVs.Get(),nullptr,0);context->PSSetShader(dynamicPs.Get(),nullptr,0);
    ID3D11RenderTargetView* destination=target[0].Get();const float clear[4]={-99,-99,-99,-99};
    context->ClearRenderTargetView(destination,clear);context->OMSetRenderTargets(1,&destination,nullptr);context->Draw(3,0);
    context->CopyResource(staging[0].Get(),output[0].Get());D3D11_MAPPED_SUBRESOURCE mapped{};
    check.hr(context->Map(staging[0].Get(),0,D3D11_MAP_READ,0,&mapped),"native HUD cases: dynamic-loop readback");
    Pixel result{};std::memcpy(result.data(),static_cast<const BYTE*>(mapped.pData)+6*mapped.RowPitch+6*sizeof(Pixel),sizeof(result));context->Unmap(staging[0].Get(),0);
    const Pixel expected{118,228.75f,333.5f,445};
    for (unsigned i=0;i<4;++i)check(std::fabs(result[i]-expected[i])<.0001,
        "native HUD cases: dynamic CB loop sums exact original rows and source position");
    // Actual creation and pixel proof for the zero-input shader, with and
    // without the manual-depth suffix. Existing-input cases above use the same
    // declaration path as before this regression fix.
    const auto constantPsBytes=compile(check,"float4 main():SV_Target{return float4(1,.5,.25,1);}","ps_5_0");
    const Pixel constantExpected{1,.5f,.25f,1};
    for (bool manual:{false,true}) {
        const auto constantPair=patch(check,vsBytes,constantPsBytes,manual?depthFacts():facts());
        inputlessDeclarations(check,constantPair);
        ComPtr<ID3D11VertexShader> constantVs;ComPtr<ID3D11PixelShader> constantPs;
        check.hr(device->CreateVertexShader(constantPair.vs.data(),constantPair.vs.size(),nullptr,&constantVs),
                 "native HUD cases: zero-input pair VS creation");
        check.hr(device->CreatePixelShader(constantPair.ps.data(),constantPair.ps.size(),nullptr,&constantPs),
                 "native HUD cases: zero-input constant PS creation");
        cb=matrixBuffer.Get();context->VSSetConstantBuffers(constantPair.vsCb,1,&cb);
        cb=viewportBuffer.Get();context->PSSetConstantBuffers(constantPair.psCb,1,&cb);
        if (manual) context->PSSetShaderResources(constantPair.psDepthSrv,1,&depthSrv);
        context->VSSetShader(constantVs.Get(),nullptr,0);context->PSSetShader(constantPs.Get(),nullptr,0);
        context->ClearRenderTargetView(destination,clear);context->Draw(3,0);
        context->CopyResource(staging[0].Get(),output[0].Get());
        check.hr(context->Map(staging[0].Get(),0,D3D11_MAP_READ,0,&mapped),"native HUD cases: zero-input constant pixel readback");
        std::memcpy(result.data(),static_cast<const BYTE*>(mapped.pData)+6*mapped.RowPitch+6*sizeof(Pixel),sizeof(result));
        context->Unmap(staging[0].Get(),0);
        check(result==constantExpected,"native HUD cases: zero-input shader preserves exact constant pixel");
    }
    check(rawConventionControls>16,"native HUD cases: unequal-W native controls distinguish W from reciprocal");
    context->ClearState();check.count+=runStencilGpu(device,context);return check.count;
}
} // namespace native_hud_dxbc_cases
