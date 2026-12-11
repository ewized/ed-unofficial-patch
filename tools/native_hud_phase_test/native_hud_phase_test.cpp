// Actual production UI replay module on WARP.
// Proves 2x/3x both-eye geometry against an independent ray/plane oracle,
// ordered L/T/colored-multiply, source-B screen/depth semantics, HDR tone and
// coverage, native pending/state preservation, refusals and SEH recovery.
// --red-post-writeback deliberately snapshots after native depth writeback;
// its nonzero result proves the source-B LESS self-occlusion regression.
// --target-hologram draws archived shader fixtures directly. Both paths use
// WARP without a game installation or XR runtime.
#define vScreenOMSetBlendStateRaw fixtureOriginalBlend
#define main ui_layer_world_fixture_main
#include "../ui_layer_world_test/ui_layer_world_test.cpp"
#undef main
#undef vScreenOMSetBlendStateRaw
namespace edvr {
unsigned fixtureBlendFaults=0;
void vScreenOMSetBlendStateRaw(ID3D11DeviceContext* c,ID3D11BlendState* state,const float f[4],uint32_t mask){
    if(fixtureBlendFaults){--fixtureBlendFaults;RaiseException(0xe0421414,0,0,nullptr);}
    fixtureOriginalBlend(c,state,f,mask);
}
}
#ifndef EDVR_NATIVE_HUD_PHASE_TEST
#error Build this fixture with EDVR_NATIVE_HUD_PHASE_TEST.
#endif
#include "../../src/d3d11/ui_layer.cpp"
#include "../../src/d3d11/draw_census.h"
#include <array>
#include <map>
#include <stdexcept>

namespace {
bool expectedRed=false;
void phaseCheck(bool ok,const char* what) {
    ++g_checks;
    if(!ok){
        ++g_fails;
        if(g_fails<=12)std::printf("%s: %s\n",expectedRed?"EXPECTED RED":"FAIL",what);
    }
}
std::map<std::pair<char,uint64_t>,std::vector<uint8_t>> shaderBytes;
edvr::native_hud_phase::Source pairSource;
bool sourceAvailable=true;
unsigned replayIssues=0;
const edvr::DrawArgs fixtureOffsets{};
const edvr::UiLayerNativeHudDrawArguments fixtureArguments{'D',6,1,&fixtureOffsets};
unsigned geometryProviderCalls=0;
unsigned panelProbeCaptureCalls=0,panelProbeCaptureFaults=0;
bool panelProbeGameplay=true;
edvr::JournalRawStatus panelProbeStatus;
uint64_t panelProbeClock=0;
std::array<char,2> panelProbeCaptureStages{};
std::array<uint64_t,2> panelProbeCaptureHashes{};
struct ArgumentObservation {
    char kind=0;
    uint32_t count=0,instances=0;
    const edvr::DrawArgs* identity=nullptr;
    edvr::DrawArgs offsets{};
} observedArguments;
struct ArgumentIssue {
    ID3D11DeviceContext* context;
    const edvr::UiLayerNativeHudDrawArguments* arguments;
};
void issueArguments(void* cookie){
    const auto& call=*static_cast<ArgumentIssue*>(cookie);
    const auto& a=*call.arguments;
    const auto& offsets=*a.offsets;
    ++replayIssues;
    // Same owner representation and calls as pureDrawReissue; no HRC lookup.
    switch(a.kind){
    case 'D':call.context->Draw(a.count,UINT(offsets.base));break;
    case 'I':call.context->DrawIndexed(a.count,offsets.start,offsets.base);break;
    case 'N':call.context->DrawInstanced(a.count,a.instances,UINT(offsets.base),offsets.startInstance);break;
    case 'X':call.context->DrawIndexedInstanced(a.count,a.instances,offsets.start,offsets.base,offsets.startInstance);break;
    }
}
bool phaseProvider(uint64_t sequence,edvr::native_hud_phase::Source& out) noexcept {
    if(!sourceAvailable || sequence!=pairSource.current.sequence)return false;
    out=pairSource;return true;
}
std::vector<uint8_t> compileCode(const char* source,const char* stage){
    ComPtr<ID3DBlob> code,error;
    const auto result=D3DCompile(source,std::strlen(source),"phase module fixture",nullptr,nullptr,"main",stage,
        D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error);
    if(FAILED(result)){if(error)std::printf("%s\n",static_cast<const char*>(error->GetBufferPointer()));throw std::runtime_error("fixture shader compile");}
    const auto* bytes=static_cast<const uint8_t*>(code->GetBufferPointer());return {bytes,bytes+code->GetBufferSize()};
}
uint64_t remember(char stage,const std::vector<uint8_t>& code){
    const auto hash=edvr::ui_holo_remap::hash(code.data(),code.size());shaderBytes[{stage,hash}]=code;return hash;
}
void issue(void* cookie){++replayIssues;static_cast<ID3D11DeviceContext*>(cookie)->Draw(6,0);}
using Q=std::array<double,4>;using V=std::array<double,3>;
Q mul(const Q& a,const Q& b){return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
 a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};}
Q conj(Q q){for(unsigned i=0;i<3;++i)q[i]=-q[i];return q;}
V rotate(const Q& q,const V& p){const auto x=mul(mul(q,{p[0],p[1],p[2],0}),conj(q));return {x[0],x[1],x[2]};}
Q turn(double y,double p){return mul({0,std::sin(y/2),0,std::cos(y/2)},{std::sin(p/2),0,0,std::cos(p/2)});}
Q interpolate(const Q& a,const Q& b,double fraction){
    auto d=mul(conj(a),b);if(d[3]<0)for(auto& x:d)x=-x;
    const double angle=std::atan2(std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]),d[3]);
    if(angle<1.e-10)return a;
    const double k=std::sin(angle*fraction)/std::sin(angle);
    return mul(a,{d[0]*k,d[1]*k,d[2]*k,std::cos(angle*fraction)});
}
void matrix(const Q& q,const V& t,float out[12]){
    for(unsigned col=0;col<3;++col){V v{};v[col]=1;const auto axis=rotate(q,v);
      for(unsigned row=0;row<3;++row)out[row*4+col]=float(axis[row]);}
    for(unsigned row=0;row<3;++row)out[row*4+3]=float(t[row]);
}
struct Geometry {Q a,b;V pa,pb;};
Geometry geometry(unsigned eye){
    const auto hA=turn(-.08,.04),hB=turn(.17,-.09),cant=turn(eye?.07:-.07,0);
    const V offset{(eye?.032:-.032)/1.3,.003,-.012};
    Geometry g;g.a=mul(hA,cant);g.b=mul(hB,cant);
    const auto oa=rotate(hA,offset),ob=rotate(hB,offset);
    for(unsigned i=0;i<3;++i){g.pa[i]=oa[i];g.pb[i]=ob[i]+V{.04,-.018,.025}[i];}return g;
}
std::array<edvr::native_hud_camera::Pair,2> fixtureWorldCameras;
bool fixtureWorldCameraAvailable=true;
bool fixtureWorldCamera(unsigned eye,uint64_t previous,uint64_t current,edvr::native_hud_camera::Pair& out) noexcept {
    return fixtureWorldCameraAvailable && eye<2 &&
        edvr::native_hud_camera::select(fixtureWorldCameras[eye].previous,fixtureWorldCameras[eye].current,previous,current,out);
}
// Independently generated world-draw camera observations. Use B's eye as the
// world coordinate basis, so its original scene matrix remains identity. The
// previous camera carries the full measured rotation and translation from A.
void stageFixtureWorldCamera(unsigned eye) {
    const auto g=geometry(eye);auto& pair=fixtureWorldCameras[eye];pair={};
    V delta{};for(unsigned i=0;i<3;++i)delta[i]=g.pa[i]-g.pb[i];
    delta=rotate(conj(g.b),delta);delta[2]=-delta[2];
    const auto q=mul(conj(g.b),g.a);float previous[12];matrix(q,{},previous);
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)
        pair.previous.rows[row*4+col]=previous[row*4+col]*((row==2)!=(col==2)?-1.f:1.f);
    for(unsigned row=0;row<3;++row)pair.previous.rows[row*4+3]=float(delta[row]);
    pair.current.rows[0]=pair.current.rows[5]=pair.current.rows[10]=1;
    for(unsigned endpoint=0;endpoint<2;++endpoint){
        auto& sample=endpoint?pair.current:pair.previous;
        const auto& source=endpoint?pairSource.current:pairSource.previous;
        sample.sequence=source.sequence;sample.generation=source.generation;
        sample.referenceGeneration=source.referenceGeneration;sample.valid=true;
    }
}
bool badProjection=false;
bool geometryProvider(ID3D11DeviceContext*,const edvr::native_hud_phase::Source& pair,unsigned eye,uint64_t vs,uint64_t ps,const edvr::UiLayerNativeHudDrawArguments& arguments,edvr::native_hud_phase::DrawGeometry& out) noexcept {
    ++geometryProviderCalls;
    observedArguments={arguments.kind,arguments.count,arguments.instances,arguments.offsets,arguments.offsets?*arguments.offsets:edvr::DrawArgs{}};
    if(!arguments.valid() || arguments.count!=6 || arguments.instances!=1 || arguments.offsets->start || arguments.offsets->base)return false;
    // Synthetic provenance only: ordinary Draw uses zero offsets; this fixture
    // explicitly owns instance 7. Instance 8 has no attested placement record.
    // Matching shaders/buffers alone must not admit that second instance.
    if(arguments.kind=='D'){
        if(arguments.offsets->startInstance)return false;
    } else if(arguments.kind!='N' || arguments.offsets->startInstance!=7)return false;
    if(vs!=edvr::g_nativeHudTestVs || ps!=edvr::g_nativeHudTestPs)return false;
    const auto g=geometry(eye);const auto seat=turn(.43,-.21);const V origin{.9,-.3,1.2};
    const auto q=mul(conj(seat),g.b);V position{};for(unsigned i=0;i<3;++i)position[i]=g.pb[i]-origin[i];position=rotate(conj(seat),position);
    out={};out.eye=eye;out.generation=pair.current.generation;out.sequence=pair.current.sequence;out.referenceGeneration=pair.current.referenceGeneration;
    out.gameEye={{float(q[0]),float(q[1]),float(q[2]),float(q[3])},{float(position[0]),float(position[1]),float(position[2])}};
    const auto& t=pair.temporalCurrent.frusta[eye];const double dx=-g_stubs.jx*(double(t[1])-t[0])/kEyeW,dy=g_stubs.jy*(double(t[3])-t[2])/kEyeH;
    out.tangents={float(t[0]+dx),float(t[1]+dx),float(t[2]+dy),float(t[3]+dy)};
    if(badProjection)out.tangents.left+=.01f;
    // Fixture vertices carry actual metric projection W by construction;
    // there is no shader-label or raw-game-camera inference in this provider.
    out.verifiedGeometry=out.clipWIsMetres=out.verifiedProjection=true;
    out.attachment=edvr::native_hud_phase::Attachment::ReferenceSpace;out.depth=edvr::native_hud_phase::Depth::PreserveNdc;return true;
}
void sourcePair(unsigned multiplier,uint64_t sequence){
    using namespace edvr;
    pairSource={};pairSource.historyGeneration=11;pairSource.multiplier=multiplier;
    const auto seat=turn(.43,-.21);const V origin{.9,-.3,1.2};
    for(unsigned endpoint=0;endpoint<2;++endpoint){
      auto& fg=endpoint?pairSource.current:pairSource.previous;
      auto& temporal=endpoint?pairSource.temporalCurrent:pairSource.temporalPrevious;
      fg.size=sizeof(fg);fg.version=1;fg.generation=9;fg.referenceGeneration=7;fg.configGeneration=3;
      fg.sequence=endpoint?sequence:sequence-1;fg.poseDisplayTime=endpoint?20000000:10000000;fg.width=kDoorW;fg.height=kDoorH;
      temporal.size=sizeof(temporal);temporal.version=1;temporal.generation=9;temporal.referenceGeneration=7;temporal.sequence=fg.sequence;
      const auto h=endpoint?turn(.17,-.09):turn(-.08,.04);const V pos=endpoint?V{.04,-.018,.025}:V{};
      V seated{};for(unsigned i=0;i<3;++i)seated[i]=pos[i]-origin[i];seated=rotate(conj(seat),seated);
      matrix(mul(conj(seat),h),seated,temporal.head);
      for(unsigned eye=0;eye<2;++eye){
        const auto cant=turn(eye?.07:-.07,0);const V physicalOffset{eye?.032:-.032,.003,-.012};
        matrix(cant,{physicalOffset[0]/1.3,physicalOffset[1],physicalOffset[2]},temporal.eyeToHead[eye]);
        const auto q=mul(h,cant);const auto offset=rotate(h,physicalOffset);
        for(unsigned i=0;i<4;++i)fg.views[eye].orientation[i]=float(q[i]);
        for(unsigned i=0;i<3;++i)fg.views[eye].position[i]=float(pos[i]+offset[i]);
        const float fov[4]={-.68f,.85f,.73f,-.62f};
        for(unsigned i=0;i<4;++i)fg.views[eye].fov[i]=fov[i];
        temporal.frusta[eye][0]=std::tan(fov[0]);temporal.frusta[eye][1]=std::tan(fov[1]);
        temporal.frusta[eye][2]=std::tan(fov[3]);temporal.frusta[eye][3]=std::tan(fov[2]);
      }
    }
}
constexpr size_t temporalDataEnd=offsetof(EdvrNativeTemporalFrame,preZoom)+sizeof(EdvrNativeTemporalFrame{}.preZoom);
static_assert(temporalDataEnd==252 && sizeof(EdvrNativeTemporalFrame)==256,"padding control pins the native 64-bit temporal ABI");
void temporalPadding(EdvrNativeTemporalFrame& frame,unsigned char value){
    auto* bytes=reinterpret_cast<unsigned char*>(&frame);
    std::memset(bytes+temporalDataEnd,value,sizeof(frame)-temporalDataEnd);
}
void pairPadding(edvr::native_hud_phase::Source& pair,unsigned char value){
    temporalPadding(pair.temporalPrevious,value);temporalPadding(pair.temporalCurrent,value);
}
void testPairSemanticIdentity(){
    using namespace edvr;
    const auto checksBefore=g_checks,callsBefore=geometryProviderCalls,issuesBefore=replayIssues;
    sourcePair(3,300);
    auto first=pairSource,second=pairSource;
    pairPadding(first,0x11);pairPadding(second,0xee);
    phaseCheck(std::memcmp(&first.temporalPrevious,&second.temporalPrevious,sizeof(EdvrNativeTemporalFrame))!=0 &&
        std::memcmp(&first.temporalCurrent,&second.temporalCurrent,sizeof(EdvrNativeTemporalFrame))!=0,"both temporal DTOs have deliberately different tail bytes");
    phaseCheck(nativeHudPairMatches(first,second),"equal temporal fields with different tail padding match source identity");
    using Mutation=void (*)(EdvrNativeTemporalFrame&);
    const Mutation metadata[]={
        +[](EdvrNativeTemporalFrame& f){++f.size;},+[](EdvrNativeTemporalFrame& f){++f.version;},
        +[](EdvrNativeTemporalFrame& f){++f.generation;},+[](EdvrNativeTemporalFrame& f){++f.referenceGeneration;},
        +[](EdvrNativeTemporalFrame& f){++f.sequence;},+[](EdvrNativeTemporalFrame& f){++f.recommendedWidth;},
        +[](EdvrNativeTemporalFrame& f){++f.recommendedHeight;},+[](EdvrNativeTemporalFrame& f){++f.askedWidth;},
        +[](EdvrNativeTemporalFrame& f){++f.askedHeight;},+[](EdvrNativeTemporalFrame& f){f.trueUp+=.125f;},
        +[](EdvrNativeTemporalFrame& f){f.trueDown+=.125f;},+[](EdvrNativeTemporalFrame& f){f.zoomed^=1;}
    };
    for(unsigned endpoint=0;endpoint<2;++endpoint){
        for(const auto mutate:metadata){
            auto changed=first;pairPadding(changed,0x11);
            mutate(endpoint?changed.temporalCurrent:changed.temporalPrevious);
            phaseCheck(!nativeHudPairMatches(first,changed),"real temporal metadata mutation refuses source identity");
        }
        for(unsigned array=0;array<4;++array){
            const unsigned sizes[]={12,24,8,4};
            for(unsigned component=0;component<sizes[array];++component){
                auto changed=first;pairPadding(changed,0x11);
                auto& frame=endpoint?changed.temporalCurrent:changed.temporalPrevious;
                if(array==0)frame.head[component]+=.125f;
                else if(array==1)frame.eyeToHead[component/12][component%12]+=.125f;
                else if(array==2)frame.frusta[component/4][component%4]+=.125f;
                else frame.preZoom[component]+=.125f;
                phaseCheck(!nativeHudPairMatches(first,changed),"real temporal array component mutation refuses source identity");
            }
        }
    }
    // Exercise the production source cache as well as its pure comparison.
    sourcePair(3,301);native_hud_phase::Source selected;
    phaseCheck(nativeHudFrame(0,301,selected),"semantic cache baseline accepts source metadata");
    pairPadding(pairSource,0xa5);
    phaseCheck(nativeHudFrame(0,301,selected) && !g_nativeHudPhases[0].failure,"padding-only publication does not cut an existing source");
    pairSource.temporalCurrent.frusta[1][3]+=.125f;
    phaseCheck(!nativeHudFrame(0,301,selected) && g_nativeHudPhases[0].failure==2,"real temporal array drift poisons the existing phase source");
    sourcePair(3,302);
    phaseCheck(nativeHudFrame(0,302,selected),"new source clears prior semantic drift refusal");
    ++pairSource.temporalPrevious.recommendedWidth;
    phaseCheck(!nativeHudFrame(0,302,selected) && g_nativeHudPhases[0].failure==2,"real temporal metadata drift poisons the existing phase source");
    phaseCheck(geometryProviderCalls==callsBefore && replayIssues==issuesBefore,"identity controls never call a geometry provider or issue a draw");
    std::printf("native HUD semantic identity: checks=%u tail_padding_bytes=%zu\n",g_checks-checksBefore,sizeof(EdvrNativeTemporalFrame)-temporalDataEnd);
}
std::array<float,4> projectB(unsigned eye,V point,double depthZ){
    const auto g=geometry(eye);for(unsigned i=0;i<3;++i)point[i]-=g.pb[i];const auto local=rotate(conj(g.b),point);
    const auto& tan=pairSource.temporalCurrent.frusta[eye];
    const double l=tan[0]-g_stubs.jx*(double(tan[1])-tan[0])/kEyeW,r=tan[1]-g_stubs.jx*(double(tan[1])-tan[0])/kEyeW;
    const double d=tan[2]+g_stubs.jy*(double(tan[3])-tan[2])/kEyeH,u=tan[3]+g_stubs.jy*(double(tan[3])-tan[2])/kEyeH;
    const double w=-local[2];return {float((2*local[0]-(r+l)*w)/(r-l)),float((2*local[1]-(u+d)*w)/(u-d)),float(depthZ*w),float(w)};
}
struct Material{float c[4];double depth,z;};
const Material materials[]={{{.32f,.12f,.18f,.5f},1.1,.25},{{.08f,.19f,.03f,0},1.5,.75},{{.6f,.8f,.4f,1},1.9,.25}};
float quantize(double x){return float(std::floor(std::fmax(0.,std::fmin(1.,x))*255+.5)/255.);}
struct Hit {bool inside=false,edge=false;double x=0;};
Hit hit(unsigned eye,unsigned phase,unsigned multiplier,unsigned x,unsigned y,double planeDepth){
    const auto g=geometry(eye);const double fraction=double(phase)/multiplier;const auto q=interpolate(g.a,g.b,fraction);
    V origin{};for(unsigned k=0;k<3;++k)origin[k]=g.pa[k]+fraction*(g.pb[k]-g.pa[k]);
    const auto& t=pairSource.temporalCurrent.frusta[eye];
    const V ray=rotate(q,{t[0]+(double(t[1])-t[0])*(x+.5)/kDoorW,t[3]+(double(t[2])-t[3])*(y+.5)/kDoorH,-1});
    const double travel=(-planeDepth-origin[2])/ray[2];V point{};
    for(unsigned k=0;k<3;++k)point[k]=origin[k]+travel*ray[k];
    Hit result;result.inside=travel>0 && std::fabs(point[0])<.32 && std::fabs(point[1])<.25;
    result.edge=std::fabs(std::fabs(point[0])-.32)<.025 || std::fabs(std::fabs(point[1])-.25)<.025;
    const auto source=projectB(eye,point,.25);result.x=(source[0]/source[3]*.5+.5)*kEyeW;
    if(std::fabs(result.x-32)<.8)result.edge=true;return result;
}
std::vector<uint32_t> pixels(Rig& r,ID3D11Texture2D* source){
    D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=desc.MiscFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;phaseCheck(SUCCEEDED(r.dev->CreateTexture2D(&desc,nullptr,&staging)),"staging created");
    r.ctx->CopyResource(staging.Get(),source);D3D11_MAPPED_SUBRESOURCE map{};
    phaseCheck(SUCCEEDED(r.ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"pixels mapped");
    std::vector<uint32_t> output(desc.Width*desc.Height);
    for(unsigned y=0;y<desc.Height;++y)std::memcpy(output.data()+y*desc.Width,static_cast<const char*>(map.pData)+y*map.RowPitch,desc.Width*4);
    r.ctx->Unmap(staging.Get(),0);return output;
}
struct RangedProof {
    ComPtr<ID3D11DeviceContext1> context;
    ComPtr<ID3D11Buffer> borrowed,tone;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps,tonePs;
    Tex target;
    void setup(Rig& r){
        phaseCheck(SUCCEEDED(r.ctx.As(&context)),"WARP exposes Context1 for exact constant binding tests");
        if(!context)throw std::runtime_error("Context1 required by ranged regression");
        D3D11_BUFFER_DESC d{};d.ByteWidth=32*16;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        float rows[32][4]{};rows[0][0]=.375f;rows[0][1]=.125f;
        rows[16][0]=.125f;rows[16][1]=.25f;rows[16][2]=.375f;
        D3D11_SUBRESOURCE_DATA data{rows,0,0};phaseCheck(SUCCEEDED(r.dev->CreateBuffer(&d,&data,&borrowed)),"distinct borrowed CB rows created");
        std::memset(rows,0,sizeof(rows));for(unsigned c=0;c<3;++c){rows[0][c]=.125f;rows[16][c]=1;}
        phaseCheck(SUCCEEDED(r.dev->CreateBuffer(&d,&data,&tone)),"distinct tone CB rows created");
        const auto v=compileCode("cbuffer V:register(b0){float4 c;}struct O{float4 p:SV_Position;float3 c:TEXCOORD;};O main(uint id:SV_VertexID){O o;float2 uv=float2((id<<1)&2,id&2);o.p=float4(uv*float2(2,-2)+float2(-1,1),.5,1);o.c=c.rgb;return o;}","vs_5_0");
        const auto p=compileCode("cbuffer P:register(b1){float4 c;}float4 main(float4 p:SV_Position,float3 v:TEXCOORD):SV_Target{return float4(v+c.rgb,1);}","ps_5_0");
        const auto t=compileCode("cbuffer P:register(b2){float4 c;}float4 main(float4 p:SV_Position):SV_Target{return float4(c.rgb*.5,1);}","ps_5_0");
        phaseCheck(SUCCEEDED(r.dev->CreateVertexShader(v.data(),v.size(),nullptr,&vs)),"ranged row probe VS created");
        phaseCheck(SUCCEEDED(r.dev->CreatePixelShader(p.data(),p.size(),nullptr,&ps)),"ranged row probe PS created");
        phaseCheck(SUCCEEDED(r.dev->CreatePixelShader(t.data(),t.size(),nullptr,&tonePs)),"ranged tone row probe PS created");
        target=makeTex(r,4,4,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_RENDER_TARGET,DXGI_FORMAT_R8G8B8A8_UNORM,0);
    }
    void bindBorrowed(){UINT first=16,count=16;ID3D11Buffer* b=borrowed.Get();context->VSSetConstantBuffers1(0,1,&b,&first,&count);context->PSSetConstantBuffers1(1,1,&b,&first,&count);}
    void bindTone(){UINT first=16,count=16;ID3D11Buffer* b=tone.Get();context->PSSetConstantBuffers1(2,1,&b,&first,&count);}
    void query(bool vertex,unsigned slot,ID3D11Buffer* expected){
        ComPtr<ID3D11Buffer> b;UINT first=0,count=0;
        if(vertex)context->VSGetConstantBuffers1(slot,1,&b,&first,&count);else context->PSGetConstantBuffers1(slot,1,&b,&first,&count);
        phaseCheck(b.Get()==expected && first==16 && count==16,"original CB object and exact first=16/count=16 restored");
    }
    void probe(Rig& r,bool isTone){
        if(isTone)query(false,2,tone.Get());else{query(true,0,borrowed.Get());query(false,1,borrowed.Get());}
        NativeHudPipeline state;state.save(r.ctx.Get(),false);
        ComPtr<ID3D11VertexShader> oldVs;ComPtr<ID3D11PixelShader> oldPs;ComPtr<ID3D11InputLayout> oldLayout;
        r.ctx->VSGetShader(&oldVs,nullptr,nullptr);r.ctx->PSGetShader(&oldPs,nullptr,nullptr);r.ctx->IAGetInputLayout(&oldLayout);
        D3D11_PRIMITIVE_TOPOLOGY topology{};r.ctx->IAGetPrimitiveTopology(&topology);
        ID3D11RenderTargetView* out=target.rtv.Get();r.ctx->OMSetRenderTargets(1,&out,nullptr);
        r.ctx->OMSetDepthStencilState(r.dsOff.Get(),0);r.ctx->OMSetBlendState(nullptr,nullptr,~0u);
        const D3D11_VIEWPORT viewport{0,0,4,4,0,1};const D3D11_RECT scissor{0,0,4,4};r.ctx->RSSetViewports(1,&viewport);r.ctx->RSSetScissorRects(1,&scissor);
        r.ctx->VSSetShader(vs.Get(),nullptr,0);r.ctx->PSSetShader(isTone?tonePs.Get():ps.Get(),nullptr,0);
        r.ctx->IASetInputLayout(nullptr);r.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);r.ctx->Draw(3,0);
        const auto result=pixels(r,target.tex.Get());const int wanted[3]={isTone?128:64,128,isTone?128:191};
        for(auto pixel:result)for(unsigned c=0;c<3;++c)phaseCheck(std::abs(int((pixel>>(8*c))&255)-wanted[c])<=1,"actual draw reads restored CB row16 rather than row0");
        phaseCheck(state.restore(r.ctx.Get()),"range pixel probe restores pipeline");
        r.ctx->VSSetShader(oldVs.Get(),nullptr,0);r.ctx->PSSetShader(oldPs.Get(),nullptr,0);r.ctx->IASetInputLayout(oldLayout.Get());r.ctx->IASetPrimitiveTopology(topology);
    }
};
// After the synthetic native tone draw, a live OM UAV requires both tone
// paths to decline. WARP checks the actual binding after the phase refusal.
int runToneUavRefusal() {
    using namespace edvr;
    Rig rig;
    if (!setup(rig, false)) return 2;
    auto* ctx = rig.ctx.Get();
    RangedProof ranges;
    ranges.setup(rig);
    auto& cfg = Config::get();
    cfg.set("fix.ui_quality", "100");
    cfg.set("fix.temporal_aa", "dlss");
    cfg.set("fix.hud_antialiasing", "off");
    uiLayerConfigure(cfg);
    g_screenHeld = 0;
    g_stubs.ownerValid = true;
    g_stubs.ownerDevice = rig.dev.Get();
    g_stubs.ownerContext = ctx;
    g_stubs.jitterOk = true;

    constexpr unsigned eye = 0;
    constexpr uint64_t sequence = 420;
    sourcePair(2, sequence);
    g_stubs.seq = sequence;
    native_hud_phase::sourceProvider.store(&phaseProvider);
    native_hud_phase::enabled.store(true);
    native_hud_phase::Source pair;
    if (!nativeHudFrame(eye, sequence, pair)) return 2;

    auto& phase = g_nativeHudPhases[eye].eyes[0];
    std::swap(g_eye[eye], phase);
    g_eye[eye].door.fullW = kDoorW;
    g_eye[eye].door.fullH = kDoorH;
    const bool phaseReady = ensureLayerFor(ctx, eye) && ensureHdrLayerFor(ctx, eye);
    g_eye[eye].hdrSeq = sequence;
    g_eye[eye].hdrDraws = 1;
    std::swap(g_eye[eye], phase);
    auto& native = g_eye[eye];
    native.door.fullW = kDoorW;
    native.door.fullH = kDoorH;
    if (!phaseReady || !ensureLayerFor(ctx, eye) || !ensureHdrLayerFor(ctx, eye) ||
        !ensureSharpStates(ctx) || !ranges.tone) return 2;
    native.hdrSeq = sequence;
    native.hdrDraws = 1;
    const auto hdrSource = makeTex(rig, kEyeW, kEyeH, DXGI_FORMAT_R11G11B10_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, DXGI_FORMAT_R11G11B10_FLOAT, 0);
    if (!hdrSource.srv) return 2;
    native.hdrTarget = hdrSource.tex.Get();

    D3D11_BUFFER_DESC bufferDesc{};
    bufferDesc.ByteWidth = 16;
    bufferDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    D3D11_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
    viewDesc.Format = DXGI_FORMAT_R32_UINT;
    viewDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    viewDesc.Buffer.NumElements = 4;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11UnorderedAccessView> uav;
    if (FAILED(rig.dev->CreateBuffer(&bufferDesc, nullptr, &buffer)) ||
        FAILED(rig.dev->CreateUnorderedAccessView(buffer.Get(), &viewDesc, &uav))) return 2;

    bindGame(rig, eye);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ranges.bindTone();
    auto* hdr = hdrSource.srv.Get();
    ctx->PSSetShaderResources(0, 1, &hdr);
    auto& inputSlot = detail::g_bindingSlots[static_cast<size_t>(BindSlot::PsSrv0)];
    inputSlot.ptr = hdr;
    ++inputSlot.gen;
    auto* rtv = rig.eye[eye].rtv.Get();
    auto* view = uav.Get();
    constexpr UINT uavSlot = 1; // RTV0 occupies slot zero.
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(1, &rtv, nullptr, uavSlot, 1, &view, nullptr);
    const auto uavStillBound = [&] {
        ComPtr<ID3D11UnorderedAccessView> bound;
        ctx->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, uavSlot, 1, &bound);
        return bound.Get() == uav.Get();
    };
    const auto admit = [&] { return uiLayerCrispNoteEyeDrawBody(ctx, 'D', 3, 1, 0); };
    if (!uavStillBound() || !admit()) {
        std::puts("FAIL: tone UAV fixture could not bind u1 and admit the synthetic tone");
        return 2;
    }
    ctx->Draw(3, 0);
    // Confirm the ordinary UAV decline with this exact state before testing
    // the outer phase bracket. The original tone is armed again below.
    const auto uavReason = static_cast<size_t>(CrispToneDecline::kUav);
    const auto declinesBefore = g_win.hdrDeclined[uavReason];
    if (!uavStillBound() || uiLayerCrispToneBegin(ctx) ||
        g_win.hdrDeclined[uavReason] != declinesBefore + 1 || !admit()) {
        std::puts("FAIL: tone UAV fixture did not reach the ordinary UAV refusal");
        return 2;
    }

    const auto before = take(ctx);
    unsigned draws = 0;
    uiLayerNativeHudTonePhases(ctx, +[](void* cookie) { ++*static_cast<unsigned*>(cookie); }, &draws);
    const bool preserved = uavStillBound();
    phaseCheck(preserved, "refused phase tone preserves game OM UAV slot u1");
    phaseCheck(g_nativeHudPhases[eye].failure == 12 && draws == 0 &&
        !phase.hdrToneSeq && !detail::g_uiLayerIssueBlocked, "UAV refuses the phase without issuing or publishing tone");
    phaseCheck(same(before, take(ctx)), "UAV refusal preserves native RTVs, shaders, SRVs and raster state");
    ranges.query(false, 2, ranges.tone.Get());
    phaseCheck(g_crispPending.pending && detail::g_uiLayerCrispPending &&
        g_crispPending.seq == sequence && !native.hdrToneSeq, "phase refusal leaves the native tone pending");
    if (preserved) {
        const auto declines = g_win.hdrDeclined[uavReason];
        phaseCheck(!uiLayerCrispToneBegin(ctx) && g_win.hdrDeclined[uavReason] == declines + 1 &&
            uavStillBound(), "the following native tone also declines and leaves u1 bound");
    }
    native_hud_phase::enabled.store(false);
    native_hud_phase::sourceProvider.store(nullptr);
    uiLayerShutdown();
    std::printf("native HUD tone UAV refusal WARP: checks=%u failures=%u hardware=0\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

void testEmptyPhases(Rig& r){
    using namespace edvr;
    const auto before=g_checks,issues=replayIssues,calls=geometryProviderCalls;
    g_fgSceneSafety.reset();unsigned cases=0,accepted=0;
    for(unsigned multiplier:{2u,3u}){
        const uint64_t sequence=400+multiplier;sourcePair(multiplier,sequence);
        for(unsigned eye=0;eye<2;++eye){
            auto& e=g_eye[eye];e.seq=e.hdrSeq=e.wSeq=e.mSeq=e.worldSeq=e.screenTakenSeq=e.dSeq=0;
            e.draws=e.hdrDraws=e.wDraws=e.dDraws=0;e.coveragePending=false;e.compositedSeq=0;
            e.temporalOut=r.frame[eye].tex.Get();e.temporalOutSeq=sequence;e.submitted=r.eye[eye].tex.Get();e.submittedSeq=sequence;
            e.door={sequence,sequence,kDoorW,kDoorH};e.doorFromPass=true;
        }
        for(unsigned eye=0;eye<2;++eye)for(unsigned phase=1;phase<multiplier;++phase){
            struct Sink{unsigned calls=0;UiLayerFgPlanes planes;} sink;
            const auto capture=+[](void* cookie,const UiLayerFgPlanes& planes) noexcept {auto& s=*static_cast<Sink*>(cookie);++s.calls;s.planes=planes;return true;};
            const uint32_t region[4]={0,0,kDoorW,kDoorH};const float uv[4]={0,0,1,1};UiLayerFgInfo info;
            const bool ok=uiLayerFgCapturePhaseTo(r.ctx.Get(),sequence,eye,r.frame[eye].tex.Get(),region,uv,phase,pairSource,capture,&sink,&info);
            phaseCheck(ok && sink.calls==1,"empty stereo 2x/3x phase enters actual capture sink without replay");
            phaseCheck(info.fullSupported && info.empty && info.refusal==UiLayerFgRefusal::None && info.sequence==sequence && info.eye==eye,"empty phase returns explicit supported neutral info");
            phaseCheck(sink.planes.info.fullSupported && sink.planes.info.empty && !sink.planes.layer && !sink.planes.multiply && !sink.planes.useMult,"empty phase delivers explicit neutral operator planes");
            phaseCheck(info.width==kDoorW && info.height==kDoorH && sink.planes.layerUv[0]==0 && sink.planes.layerUv[1]==0 && sink.planes.layerUv[2]==1 && sink.planes.layerUv[3]==1,"empty phase keeps exact full-eye extent and UV");
            ++cases;if(ok)++accepted;
        }
    }
    phaseCheck(cases==6 && replayIssues==issues && geometryProviderCalls==calls,"all six empty phases require no geometry provider or replay");
    std::printf("native HUD empty phase capture: cases=%u accepted=%u checks=%u\n",cases,accepted,g_checks-before);
}

}
namespace edvr {
bool journalGameplay(){return panelProbeGameplay;}
JournalRawStatus journalRawStatus(){
    auto status=panelProbeStatus;
    status.gameplay=panelProbeGameplay;
    return status;
}
bool captureNativeHudProbeShader(char stage,uint64_t hash){
    const unsigned at=panelProbeCaptureCalls++;
    if(at<panelProbeCaptureStages.size()){
        panelProbeCaptureStages[at]=stage;panelProbeCaptureHashes[at]=hash;
    }
    if(panelProbeCaptureFaults){
        --panelProbeCaptureFaults;g_flatComputeInternal=true;
        RaiseException(0xe0421515,0,0,nullptr);
    }
    return false; // The probe test never writes a shader file.
}
bool flatProbeShaderLookup(char stage,uint64_t hash,const uint8_t** data,size_t* size){
    const auto it=shaderBytes.find({stage,hash});if(it==shaderBytes.end())return false;
    *data=it->second.data();*size=it->second.size();return true;
}
}
#include "native_hud_projection_cases.h"
#include "../native_hud_camera_test/native_hud_camera_cases.h"
#include "native_hud_input_cases.h"
#include "native_hud_constant_cases.h"
#include "native_hud_live_cases.h"
#include "native_hud_stencil_cases.h"
namespace {
void nativeHudPanelProbeCases(Rig& rig){
    using namespace edvr;
    const auto checksBefore=g_checks,failuresBefore=g_fails;
    auto& cfg=Config::get();
    const auto savedDeveloper=cfg.getString("menu.developer","off");
    cfg.set("menu.developer","on");
    uiLayerConfigure(cfg);
    const auto savedFamily=g_draw.family;
    g_draw.family=UiLayerFamily::kHolo;
    constexpr uint64_t panelVs337337[] = {0x9A80F437CC6C9D3Cull,0x85CA0AD783DA26B9ull,0xF021E50C34D03EA8ull};
    constexpr uint64_t panelPs337337[] = {0x2A24AB58F7A95816ull,0x4BFF67D4B566EE0Cull,0x738A98ED038E58B7ull};
    for(unsigned i=0;i<3;++i){
        NativeHudClipRecipe clip;
        phaseCheck(nativeHudRecipePair(panelVs337337[i],panelPs337337[i]) &&
            nativeHudClipRecipe(panelVs337337[i],panelPs337337[i],clip) &&
            clip.slot==0 && clip.row==4 && !clip.columns,
            "337337 cockpit panel uses the native HUD cb0 DP4 recipe");
    }
    NativeHudClipRecipe mismatched;
    phaseCheck(!nativeHudClipRecipe(panelVs337337[1],kHoloGuiFxOffPs334925,mismatched) &&
        !nativeHudClipRecipe(panelVs337337[2],panelPs337337[0],mismatched) &&
        !nativeHudClipRecipe(panelVs337337[2],panelPs337337[2]^1ull,mismatched),
        "new cockpit variant recipes require their archive PS companions");
    g_draw.family=savedFamily;
    constexpr uint64_t panelPs=0x015EF9349EC097E8ull;
    std::array<std::array<float,4>,8> draw{};
    std::array<std::array<float,4>,275> scene{};
    for(unsigned i=0;i<draw.size();++i)for(unsigned j=0;j<4;++j)draw[i][j]=float(i*4+j)/8;
    for(unsigned i=0;i<scene.size();++i)for(unsigned j=0;j<4;++j)scene[i][j]=float(i*4+j)/16;
    const auto buffer=[&](const void* data,UINT bytes){
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=bytes;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA initial{data,0,0};ComPtr<ID3D11Buffer> out;
        phaseCheck(SUCCEEDED(rig.dev->CreateBuffer(&desc,&initial,&out)),"panel probe original CB created");
        if(!out)throw std::runtime_error("panel probe original CB");
        return out;
    };
    native_hud_constants::reset(); // Unobserved originals force the real ordered GPU read.
    auto drawBuffer=buffer(draw.data(),UINT(sizeof(draw))),sceneBuffer=buffer(scene.data(),UINT(sizeof(scene)));
    bindGame(rig,0);
    ID3D11Buffer* originals[]={drawBuffer.Get(),sceneBuffer.Get()};rig.ctx->VSSetConstantBuffers(0,2,originals);
    const uint32_t savedFailures[]={g_nativeHudPhases[0].failure,g_nativeHudPhases[1].failure};
    g_nativeHudPhases[0].failure=0;g_nativeHudPhases[1].failure=16;
    const auto source0=g_nativeHudPhases[0].source,source1=g_nativeHudPhases[1].source;
    const auto sequence0=g_nativeHudPhases[0].sequence,sequence1=g_nativeHudPhases[1].sequence;
    const auto before=take(rig.ctx.Get());const auto reads=g_nativeHudProjectionReader.gpuReads();
    const auto issues=replayIssues,captures=panelProbeCaptureCalls;
    const bool savedGameplay=panelProbeGameplay;panelProbeGameplay=false;
    nativeHudPanelProbe(rig.ctx.Get(),0,901,kUiVsPanel,panelPs,10000);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==reads && panelProbeCaptureCalls==captures,
        "panel probe ignores pre-game draws without consuming its sample window");
    panelProbeGameplay=true;
    nativeHudPanelProbe(nullptr,0,901,kUiVsPanel,panelPs,10000);
    nativeHudPanelProbe(rig.ctx.Get(),0,901,0x123456789ABCDEF0ull,panelPs,10000);
    nativeHudPanelProbe(rig.ctx.Get(),0,901,kUiVsPanel,0x123456789ABCDEF0ull,10000);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==reads && panelProbeCaptureCalls==captures,
        "panel probe ignores null context, unrelated VS and unknown PS before consuming its window");
    nativeHudPanelProbe(rig.ctx.Get(),0,901,kUiVsPanel,panelPs,10000);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==reads+1,"panel probe reads original GPU CBs exactly once");
    phaseCheck(panelProbeCaptureCalls==captures+2 && panelProbeCaptureStages[0]=='v' && panelProbeCaptureStages[1]=='p' &&
        panelProbeCaptureHashes[0]==kUiVsPanel && panelProbeCaptureHashes[1]==panelPs,
        "panel probe requests original VS and PS capture even when capture reports false");
    for(unsigned i=0;i<8;++i)nativeHudPanelProbe(rig.ctx.Get(),i%2,902+i,kUiVsPanel,panelPs,10001+i);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==reads+1 && panelProbeCaptureCalls==captures+2,
        "panel probe same-window repeats perform no extra GPU read or capture");
    phaseCheck(same(before,take(rig.ctx.Get())),"panel probe preserves the original D3D pipeline");
    phaseCheck(!g_nativeHudPhases[0].failure && g_nativeHudPhases[1].failure==16 &&
        g_nativeHudPhases[0].sequence==sequence0 && g_nativeHudPhases[1].sequence==sequence1 &&
        nativeHudPairMatches(source0,g_nativeHudPhases[0].source) &&
        nativeHudPairMatches(source1,g_nativeHudPhases[1].source),
        "panel probe neither poisons a valid source nor clears an existing source refusal");
    phaseCheck(replayIssues==issues,"panel probe never reissues a draw");
    phaseCheck(!nativeHudRecipePair(kUiVsPanel,panelPs),"diagnostic panel probe does not admit A888 geometry");
    // Camera diagnostics consume the caller's held values, without rereading
    // either constant buffer or changing the existing source refusal.
    native_hud_projection::Reader::Snapshot held;
    held.sceneBuffer=sceneBuffer;held.drawBuffer=drawBuffer;
    held.sceneCount=UINT(scene.size());held.drawCount=UINT(draw.size());
    std::memcpy(held.scene.view,scene.data()+232,sizeof(held.scene.view));
    std::memcpy(held.scene.clip,scene.data()+269,sizeof(held.scene.clip));
    std::memcpy(held.draw,draw.data()+4,sizeof(held.draw));
    native_hud_camera::Pair cameras;
    cameras.previous.sequence=900;cameras.current.sequence=901;
    cameras.previous.valid=cameras.current.valid=true;
    cameras.previous.generation=cameras.current.generation=9;
    cameras.previous.referenceGeneration=cameras.current.referenceGeneration=7;
    cameras.current.resource=reinterpret_cast<uintptr_t>(sceneBuffer.Get());
    cameras.current.constantCount=UINT(scene.size());
    std::memcpy(cameras.previous.rows,held.scene.view,sizeof(cameras.previous.rows));
    std::memcpy(cameras.current.rows,held.scene.view,sizeof(cameras.current.rows));
    cameras.current.rows[3]+=1;
    const auto cameraReads=g_nativeHudProjectionReader.gpuReads();
    nativeHudCameraProbe(0,0xE904566E3F50C11Full,panelPs,held,held.scene.view,cameras,
                         native_hud_camera::Refusal::BoundCamera,10000);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==cameraReads,
        "camera probe logs held snapshots without any extra GPU read");
    phaseCheck(same(before,take(rig.ctx.Get())) && replayIssues==issues && panelProbeCaptureCalls==captures+2,
        "camera probe preserves D3D state and requests no draw or shader capture");
    phaseCheck(!g_nativeHudPhases[0].failure && g_nativeHudPhases[1].failure==16 &&
        g_nativeHudPhases[0].sequence==sequence0 && g_nativeHudPhases[1].sequence==sequence1 &&
        nativeHudPairMatches(source0,g_nativeHudPhases[0].source) && nativeHudPairMatches(source1,g_nativeHudPhases[1].source),
        "camera probe preserves both source identities and existing refusal state");
    // Exercise the actual refusal-branch guard, not a substitute SEH wrapper.
    // The capture stub models an inner reader scope whose destructor did not run.
    const auto savedDraw=g_draw;const auto savedPair=pairSource;
    const auto savedSourceProvider=native_hud_phase::sourceProvider.load();
    const bool savedEnabled=native_hud_phase::enabled.load(),savedAvailable=sourceAvailable;
    const bool savedInternal=g_flatComputeInternal;
    const auto savedRevision=g_nativeHudPhases[0].geometryRevision;
    auto& vsSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];
    auto& psSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)];
    const auto savedVs=vsSlot,savedPs=psSlot;
    cfg.set("fix.ui_quality","100");cfg.set("fix.temporal_aa","dlss");cfg.set("fix.hud_antialiasing","off");
    uiLayerConfigure(cfg);native_hud_phase::enabled.store(true);
    native_hud_phase::sourceProvider.store(&phaseProvider);sourceAvailable=true;sourcePair(2,980);
    g_nativeHudPhases[0].sequence=980;g_nativeHudPhases[0].failure=16;
    g_draw.decided=g_draw.counted=true;g_draw.active=g_draw.saved=false;
    g_draw.eye=0;g_draw.seq=980;g_draw.family=UiLayerFamily::kPanel;
    vsSlot.hash=kUiVsPanel;psSlot.hash=kUiPanelPs[0];
    g_flatComputeInternal=false;panelProbeCaptureFaults=1;
    const auto faultReads=g_nativeHudProjectionReader.gpuReads();const auto faultCaptures=panelProbeCaptureCalls;
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(!panelProbeCaptureFaults && panelProbeCaptureCalls==faultCaptures+1 &&
        g_nativeHudProjectionReader.gpuReads()==faultReads+1,
        "panel probe real refusal branch reaches controlled SEH after reading the original CBs");
    phaseCheck(!g_flatComputeInternal,"panel probe SEH restores the original false internal-observer flag");
    phaseCheck(g_nativeHudPhases[0].sequence==980 && g_nativeHudPhases[0].failure==16,
        "panel probe SEH preserves the source's pre-existing refusal reason 16");
    phaseCheck(same(before,take(rig.ctx.Get())) && replayIssues==issues,
        "panel probe SEH preserves D3D state and never reissues a draw");
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==faultReads+1 && g_nativeHudPhases[0].failure==16,
        "panel probe refused source does not retry GPU reads in the same frame");
    const auto savedStatus=panelProbeStatus;
    const bool savedKnown=g_stubs.journalKnown,savedOnFoot=g_stubs.journalOnFoot;
    const auto savedClock=g_clockForTest;
    panelProbeClock=nowMs()+3000;
    g_clockForTest=+[]{return panelProbeClock;};
    panelProbeGameplay=false;g_stubs.journalKnown=true;g_stubs.journalOnFoot=true;
    panelProbeStatus.active=true;panelProbeStatus.statusContentRevision=1;
    panelProbeStatus.statusContentMs=panelProbeClock-1;
    const auto statusReads=g_nativeHudProjectionReader.gpuReads();
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==statusReads,
        "panel probe ignores an occupied startup status without LoadGame");
    panelProbeStatus.statusContentRevision=2;panelProbeStatus.statusContentMs=panelProbeClock-5001;
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==statusReads,
        "panel probe ignores stale occupied status without spending its sample");
    panelProbeStatus.statusContentMs=panelProbeClock-1;
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==statusReads+1 &&
        g_nativeHudPhases[0].sequence==980 && g_nativeHudPhases[0].failure==16 && replayIssues==issues,
        "fresh occupied status admits exactly one panel read on a refused source without LoadGame");
    // A fresh eligible draw after a live settings change must skip readback
    // before taking a sample from the existing quota.
    panelProbeClock+=3000;
    panelProbeStatus.statusContentMs=panelProbeClock-1;
    const auto toggleReads=g_nativeHudProjectionReader.gpuReads();
    const auto toggleCaptures=panelProbeCaptureCalls;
    psSlot.hash=kUiPanelPs[1]; // This shader pair has not been saved yet.
    cfg.set("menu.developer","off");
    uiLayerConfigure(cfg);
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==toggleReads && panelProbeCaptureCalls==toggleCaptures &&
        g_nativeHudPhases[0].failure==16 && replayIssues==issues,
        "developer mode off skips the panel probe and preserves the production refusal");
    cfg.set("menu.developer","on");
    uiLayerConfigure(cfg);
    uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
    phaseCheck(g_nativeHudProjectionReader.gpuReads()==toggleReads+1 && panelProbeCaptureCalls==toggleCaptures+2,
        "developer mode on reads and captures the pair skipped while off");
    cfg.set("menu.developer",savedDeveloper.c_str());
    uiLayerConfigure(cfg);
    g_clockForTest=savedClock;panelProbeStatus=savedStatus;
    g_stubs.journalKnown=savedKnown;g_stubs.journalOnFoot=savedOnFoot;
    g_flatComputeInternal=savedInternal;g_draw=savedDraw;vsSlot=savedVs;psSlot=savedPs;
    pairSource=savedPair;sourceAvailable=savedAvailable;
    native_hud_phase::enabled.store(savedEnabled);native_hud_phase::sourceProvider.store(savedSourceProvider);
    g_nativeHudPhases[0].source=source0;g_nativeHudPhases[0].sequence=sequence0;g_nativeHudPhases[0].geometryRevision=savedRevision;
    g_nativeHudPhases[0].failure=savedFailures[0];g_nativeHudPhases[1].failure=savedFailures[1];
    panelProbeGameplay=savedGameplay;
    std::printf("native HUD panel probe: checks=%u failures=%u gpu_reads=%llu capture_requests=%u draw_reissues=%u\n",
        g_checks-checksBefore,g_fails-failuresBefore,
        static_cast<unsigned long long>(g_nativeHudProjectionReader.gpuReads()-reads),panelProbeCaptureCalls-captures,replayIssues-issues);
}
}
#include "native_hud_predication_cases.h"
#include "native_hud_target_hologram_cases.h"

int runPhaseProof(bool redWriteback){
    expectedRed=redWriteback;
    using namespace edvr;
    Rig rig;if(!setup(rig,false))return 2;
    if(!redWriteback)nativeHudPanelProbeCases(rig);
    if(!redWriteback)nativeHudProjectionCases(rig.dev.Get(),rig.ctx.Get());
    if(!redWriteback)nativeHudCameraCases(phaseCheck);
    if(!redWriteback)nativeHudInputCases(rig.dev.Get(),rig.ctx.Get(),phaseCheck);
    if(!redWriteback)nativeHudConstantCases(rig.dev.Get(),rig.ctx.Get(),phaseCheck);
    RangedProof ranges;ranges.setup(rig);
    auto& cfg=Config::get();cfg.set("fix.ui_quality","100");cfg.set("fix.temporal_aa","dlss");cfg.set("fix.hud_antialiasing","off");
    uiLayerConfigure(cfg);g_screenHeld=0;g_stubs.journalOnFoot=false;
    g_stubs.ownerValid=true;g_stubs.ownerDevice=rig.dev.Get();g_stubs.ownerContext=rig.ctx.Get();
    const auto vb=compileCode("float4 main(float4 p:POSITION):SV_Position{return p;}","vs_5_0");
    const auto pb=compileCode("cbuffer C:register(b0){float4 color;}float4 main(float4 p:SV_Position):SV_Target{return float4(color.rgb*(p.x<32?1:.5),color.a);}","ps_5_0");
    const auto vh=remember('v',vb),ph=remember('p',pb);
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11InputLayout> layout;
    phaseCheck(SUCCEEDED(rig.dev->CreateVertexShader(vb.data(),vb.size(),nullptr,&vs)),"metric VS created");
    phaseCheck(SUCCEEDED(rig.dev->CreatePixelShader(pb.data(),pb.size(),nullptr,&ps)),"original material PS created");
    D3D11_INPUT_ELEMENT_DESC element{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    phaseCheck(SUCCEEDED(rig.dev->CreateInputLayout(&element,1,vb.data(),vb.size(),&layout)),"input layout created");
    g_nativeHudTestVs=vh;g_nativeHudTestPs=ph;uiLayerSetNativeHudGeometryProvider(&geometryProvider);
    ComPtr<ID3D11Buffer> vertices,material;
    D3D11_BUFFER_DESC bd{};bd.ByteWidth=6*16;bd.Usage=D3D11_USAGE_DYNAMIC;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    phaseCheck(SUCCEEDED(rig.dev->CreateBuffer(&bd,nullptr,&vertices)),"vertices created");
    bd.ByteWidth=16;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    phaseCheck(SUCCEEDED(rig.dev->CreateBuffer(&bd,nullptr,&material)),"material created");
    ComPtr<ID3D11BlendState> blends[3];
    for(unsigned op=0;op<3;++op){D3D11_BLEND_DESC b{};auto& t=b.RenderTarget[0];t.BlendEnable=TRUE;t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
      t.BlendOp=t.BlendOpAlpha=D3D11_BLEND_OP_ADD;t.SrcBlend=op==2?D3D11_BLEND_ZERO:D3D11_BLEND_ONE;
      t.DestBlend=op==0?D3D11_BLEND_INV_SRC_ALPHA:op==1?D3D11_BLEND_ONE:D3D11_BLEND_SRC_COLOR;
      t.SrcBlendAlpha=D3D11_BLEND_ONE;t.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
      phaseCheck(SUCCEEDED(rig.dev->CreateBlendState(&b,&blends[op])),"affine blend created");}
    native_hud_phase::sourceProvider.store(&phaseProvider);native_hud_phase::enabled.store(true);
    ComPtr<ID3D11DepthStencilView> depthOff=rig.dsv,readOnlyDepth;
    ComPtr<ID3D11Texture2D> depthTexture;
    D3D11_TEXTURE2D_DESC dt{};dt.Width=kEyeW;dt.Height=kEyeH;dt.MipLevels=dt.ArraySize=1;dt.Format=DXGI_FORMAT_R32_TYPELESS;dt.SampleDesc.Count=1;dt.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    phaseCheck(SUCCEEDED(rig.dev->CreateTexture2D(&dt,nullptr,&depthTexture)),"read-only D32 texture created");
    D3D11_DEPTH_STENCIL_VIEW_DESC dv{};dv.Format=DXGI_FORMAT_D32_FLOAT;dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11DepthStencilView> clearDepth;
    phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilView(depthTexture.Get(),&dv,&clearDepth)),"D32 clear view created");
    rig.ctx->ClearDepthStencilView(clearDepth.Get(),D3D11_CLEAR_DEPTH,.5f,0);dv.Flags=0; // read-only STATE; ordinary view remains compatible with native UI admission
    phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilView(depthTexture.Get(),&dv,&readOnlyDepth)),"D32 read-only view created");
    D3D11_DEPTH_STENCIL_DESC dsd{};dsd.DepthEnable=TRUE;dsd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dsd.DepthFunc=D3D11_COMPARISON_LESS;
    ComPtr<ID3D11DepthStencilState> compareDepth;phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilState(&dsd,&compareDepth)),"source depth compare created");
    auto writerDesc=dsd;writerDesc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
    ComPtr<ID3D11DepthStencilState> writerDepth;phaseCheck(SUCCEEDED(rig.dev->CreateDepthStencilState(&writerDesc,&writerDepth)),"depth writer state created");
    for(unsigned depthKind:{0u,1u,2u})for(unsigned multiplier:{2u,3u}){
      const bool depthCase=depthKind!=0,writerCase=depthKind==2;
      const uint64_t sequence=10+depthKind*10+multiplier;rig.dsv=depthCase?readOnlyDepth:depthOff;g_stubs.seq=sequence;g_stubs.jx=.3125f;g_stubs.jy=-.28125f;sourcePair(multiplier,sequence);
      g_fgSceneSafety.reset();doorFrame(rig,sequence-1);
      for(unsigned eye=0;eye<2;++eye){
        rig.ctx->ClearDepthStencilView(clearDepth.Get(),D3D11_CLEAR_DEPTH,.5f,0);
        auto& native=g_eye[eye];native.door.fullW=kDoorW;native.door.fullH=kDoorH;
        for(unsigned op=0;op<3;++op){
          bindGame(rig,int(eye),blends[op].Get(),writerCase && op<2?writerDepth.Get():depthCase?compareDepth.Get():nullptr);const D3D11_RECT sc{0,0,LONG(kEyeW),LONG(kEyeH)};rig.ctx->RSSetScissorRects(1,&sc);
          rig.ctx->VSSetShader(vs.Get(),nullptr,0);rig.ctx->PSSetShader(ps.Get(),nullptr,0);rig.ctx->IASetInputLayout(layout.Get());
          rig.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
          const auto& m=materials[op];std::array<std::array<float,4>,6> v{};
          const V points[6]={{-.32,-.25,-m.depth},{-.32,.25,-m.depth},{.32,.25,-m.depth},{-.32,-.25,-m.depth},{.32,.25,-m.depth},{.32,-.25,-m.depth}};
          for(unsigned i=0;i<6;++i)v[i]=projectB(eye,points[i],m.z);
          phaseCheck(nativeHudUpload(rig.ctx.Get(),vertices.Get(),v.data(),sizeof(v)),"vertex upload");
          phaseCheck(nativeHudUpload(rig.ctx.Get(),material.Get(),m.c,sizeof(m.c)),"material upload");
          ID3D11Buffer* vertex=vertices.Get();UINT stride=16,offset=0;rig.ctx->IASetVertexBuffers(0,1,&vertex,&stride,&offset);
          ID3D11Buffer* mc=material.Get();rig.ctx->PSSetConstantBuffers(0,1,&mc);ID3D11Buffer* sentinel=ranges.borrowed.Get();ranges.bindBorrowed();
          auto& vslot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];vslot.ptr=vs.Get();vslot.hash=vh;++vslot.gen;
          auto& pslot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)];pslot.ptr=ps.Get();pslot.hash=ph;++pslot.gen;
          const bool decided=uiLayerDecide(rig.ctx.Get(),int(UiLayerFamily::kPanel),true,false);if(!decided)std::printf("decision=%u live=%u target=%g kind=%d door=%llu seq=%llu\n",g_lastDecision,unsigned(detail::g_uiQualityLive),double(g_target),uiLayerTargetKind(),(unsigned long long)native.door.doorSeq,(unsigned long long)sequence);phaseCheck(decided,"original UI decision admitted");
          phaseCheck(uiLayerBegin(rig.ctx.Get()),"native original begin");rig.ctx->Draw(6,0);uiLayerEnd(rig.ctx.Get());
          if(uiLayerMultiplyBegin(rig.ctx.Get())){rig.ctx->Draw(6,0);uiLayerEnd(rig.ctx.Get());}
          const auto before=take(rig.ctx.Get());
          const auto writeback=[&]{if(uiLayerWriteBackBegin(rig.ctx.Get())){rig.ctx->Draw(6,0);uiLayerWriteBackEnd(rig.ctx.Get());}};
          if(redWriteback && writerCase)writeback();
          uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
          if(!redWriteback && writerCase)writeback();
          uiLayerSeedDrawOutcome(true,false,true,true);
          phaseCheck(same(before,take(rig.ctx.Get())),"phase replay restores original shaders/targets/DS/viewport/blend/SRVs");
          ComPtr<ID3D11Buffer> restored;rig.ctx->PSGetConstantBuffers(1,1,&restored);
          phaseCheck(restored.Get()==sentinel,"free PS CB slot sentinel restored");
          phaseCheck(!g_nativeHudPhases[eye].failure,"phase capture succeeded");ranges.probe(rig,false);
        }
        native.temporalOut=rig.frame[eye].tex.Get();native.temporalOutSeq=sequence;native.submitted=rig.eye[eye].tex.Get();native.submittedSeq=sequence;
        native.door.doorSeq=sequence;native.doorFromPass=true;
        for(unsigned phase=1;phase<multiplier;++phase){
          struct Captured{ComPtr<ID3D11Texture2D> layer,multiply;} captured;
          const auto sink=+[](void* cookie,const UiLayerFgPlanes& planes) noexcept {auto& c=*static_cast<Captured*>(cookie);c.layer=planes.layer;c.multiply=planes.multiply;return true;};
          const uint32_t region[4]={0,0,kDoorW,kDoorH};const float uv[4]={0,0,1,1};UiLayerFgInfo info;
          const bool published=uiLayerFgCapturePhaseTo(rig.ctx.Get(),sequence,eye,rig.frame[eye].tex.Get(),region,uv,phase,pairSource,sink,&captured,&info);if(!published)std::printf("capture refusal=%u nseq=%llu draws=%u target=%p mine=%p phaseDraws=%u phaseTarget=%p\n",unsigned(info.refusal),(unsigned long long)native.seq,native.draws,native.target,native.submitted,g_nativeHudPhases[eye].eyes[phase-1].draws,g_nativeHudPhases[eye].eyes[phase-1].target);phaseCheck(published,"actual module publishes immutable-ready phase operators");
          if(!captured.layer || !captured.multiply)continue;
          const auto l=pixels(rig,captured.layer.Get()),mt=pixels(rig,captured.multiply.Get());
          for(unsigned y=0;y<kDoorH;++y)for(unsigned x=0;x<kDoorW;++x){
            float color[3]{},transmission=1,multiply[3]={1,1,1};bool edge=false;
            for(unsigned op=0;op<3;++op){const auto h=hit(eye,phase,multiplier,x,y,materials[op].depth);edge|=h.edge;if(!h.inside || (depthCase && (materials[op].z>=.5 || (writerCase && op==2))))continue;
              const float gain=h.x<32?1.f:.5f;
              for(unsigned c=0;c<3;++c){const double source=materials[op].c[c]*gain;
                color[c]=quantize(op==0?source+color[c]*(1-materials[op].c[3]):op==1?color[c]+source:color[c]*source);
                if(op==2)multiply[c]=quantize(multiply[c]*source);}
              if(op==0)transmission=quantize(transmission*(1-materials[op].c[3]));}
            if(edge)continue;const auto at=y*kDoorW+x;
            for(unsigned c=0;c<3;++c){phaseCheck(std::abs(int((l[at]>>(8*c))&255)-int(std::lround(color[c]*255)))<=2,"phase native color matches independent ray/plane+ordered blend oracle");
              phaseCheck(std::abs(int((mt[at]>>(8*c))&255)-int(std::lround(multiply[c]*255)))<=2,"phase colored multiply matches independent oracle");}
            phaseCheck(std::abs(int(l[at]>>24)-int(std::lround(transmission*255)))<=1,"phase transmittance preserves transparent/additive ordering");
          }
        }
      }
    }
    // Unsupported facts with live native bindings must issue nothing and never
    // stand down either native half. Each refusal gets a distinct source epoch.
    rig.dsv=depthOff;
    const auto savedDraw=g_draw;
    for(unsigned negative=0;negative<7;++negative){
      const uint64_t sequence=40+negative;sourcePair(3,sequence);g_draw=savedDraw;g_draw.seq=sequence;
      sourceAvailable=negative!=0;uiLayerSetNativeHudGeometryProvider(negative==5?nullptr:&geometryProvider);badProjection=negative==6;native_hud_phase::enabled.store(negative!=1);
      const auto savedVs=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];
      if(negative==2)detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)].hash=kHoloContactE;
      if(negative==3)detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)].hash=0x123456789;
      D3D11_VIEWPORT originalVp{};UINT one=1;rig.ctx->RSGetViewports(&one,&originalVp);
      if(negative==4){auto partial=originalVp;partial.Width-=1;rig.ctx->RSSetViewports(1,&partial);}
      const auto state=take(rig.ctx.Get());const auto issued=replayIssues;
      uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),fixtureArguments);
      phaseCheck(replayIssues==issued,"absent/Off/fixed-W/unknown/partial-viewport source refuses all phase issues");
      phaseCheck(same(state,take(rig.ctx.Get())) && !g_stoodDown && !g_crispStoodDown && !g_weaponsStoodDown,"refused phase preserves complete native bindings and availability");
      rig.ctx->RSSetViewports(1,&originalVp);detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)]=savedVs;
    }
    sourceAvailable=true;badProjection=false;uiLayerSetNativeHudGeometryProvider(&geometryProvider);native_hud_phase::enabled.store(true);g_draw=savedDraw;
    for(unsigned fault=0;fault<4;++fault){
      const uint64_t sequence=50+fault;sourcePair(3,sequence);g_draw=savedDraw;g_draw.seq=sequence;
      ranges.bindBorrowed();const auto before=take(rig.ctx.Get());const auto counters=g_win;
      struct FaultIssue{ID3D11DeviceContext* ctx;unsigned fault;};FaultIssue cookie{rig.ctx.Get(),fault};
      const auto crash=+[](void* raw){const auto& f=*static_cast<FaultIssue*>(raw);if(f.fault)f.ctx->Draw(6,0);if(f.fault>=2)fixtureBlendFaults=f.fault==2?1:3;RaiseException(0xe0421414,0,0,nullptr);};
      uiLayerNativeHudPhases(rig.ctx.Get(),crash,&cookie,fixtureArguments);
      phaseCheck(g_nativeHudPhases[unsigned(savedDraw.eye)].failure!=0,"faulted geometry source is withheld whole");
      if(fault==3){phaseCheck(detail::g_uiLayerIssueBlocked && g_nativeHudPipeline.saved,"persistent restoration fault retains originals and blocks owner issues");settleIssueFence(rig.ctx.Get());}
      phaseCheck(same(before,take(rig.ctx.Get())) && !detail::g_uiLayerIssueBlocked,"draw/End faults recover exact original pipeline through bounded restoration");
      phaseCheck(!g_stoodDown && !g_crispStoodDown && !g_weaponsStoodDown && std::memcmp(&counters,&g_win,sizeof(counters))==0,"faulted phase never stands down native or pollutes native counters");phaseCheck(!g_flatComputeInternal,"phase SEH restores private binding-observer scope");ranges.probe(rig,false);
    }
    // Tone execution uses actual production Begin/Next/End and coverage pass.
    // Constant HDR light isolates ordering and publication from geometry edges.
    const auto toneV=compileCode("struct O{float4 p:SV_Position;float2 uv:TEXCOORD;};O main(uint id:SV_VertexID){O o;o.uv=float2((id<<1)&2,id&2);o.p=float4(o.uv*float2(2,-2)+float2(-1,1),.5,1);return o;}","vs_5_0");
    const auto toneP=compileCode("Texture2D<float4> H:register(t0);SamplerState S:register(s0);cbuffer T:register(b2){float4 scale;}float4 main(float4 p:SV_Position,float2 uv:TEXCOORD):SV_Target{float3 h=H.Sample(S,uv).rgb*scale.rgb;return float4(h/(1+h),1);}","ps_5_0");
    ComPtr<ID3D11VertexShader> toneVs;ComPtr<ID3D11PixelShader> tonePs;
    phaseCheck(SUCCEEDED(rig.dev->CreateVertexShader(toneV.data(),toneV.size(),nullptr,&toneVs)),"tone VS created");
    phaseCheck(SUCCEEDED(rig.dev->CreatePixelShader(toneP.data(),toneP.size(),nullptr,&tonePs)),"tone PS created");
    for(unsigned multiplier:{2u,3u})for(unsigned eye=0;eye<2;++eye){
      const uint64_t sequence=60+multiplier*2+eye;sourcePair(multiplier,sequence);g_stubs.seq=sequence;
      native_hud_phase::Source selected;phaseCheck(nativeHudFrame(eye,sequence,selected),"tone phase source selected");
      auto& native=g_eye[eye];native.door.fullW=kDoorW;native.door.fullH=kDoorH;
      for(unsigned phase=0;phase<multiplier;++phase){
        if(phase)std::swap(g_eye[eye],g_nativeHudPhases[eye].eyes[phase-1]);
        auto& e=g_eye[eye];e.door.fullW=kDoorW;e.door.fullH=kDoorH;
        phaseCheck(ensureLayerFor(rig.ctx.Get(),int(eye)) && ensureHdrLayerFor(rig.ctx.Get(),int(eye)),"private HDR tone planes allocated");
        const float light[4]={.25f*(phase+1),.5f,.75f,.5f};rig.ctx->ClearRenderTargetView(e.hdrRtv.Get(),light);
        e.hdrSeq=sequence;e.hdrDraws=1;e.seq=e.hdrToneSeq=0;e.draws=0;e.wDraws=0;
        if(phase)std::swap(g_eye[eye],g_nativeHudPhases[eye].eyes[phase-1]);
      }
      bindGame(rig,int(eye));rig.ctx->VSSetShader(toneVs.Get(),nullptr,0);rig.ctx->PSSetShader(tonePs.Get(),nullptr,0);
      rig.ctx->IASetInputLayout(nullptr);rig.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ID3D11ShaderResourceView* input=native.hdrSrv.Get();rig.ctx->PSSetShaderResources(0,1,&input);
      auto& sr=detail::g_bindingSlots[static_cast<size_t>(BindSlot::PsSrv0)];sr.ptr=input;++sr.gen;
      ranges.bindBorrowed();ranges.bindTone();
      crispArm(int(eye),sequence,0,rig.eye[eye].tex.Get(),native.hdrTex.Get(),11,12);
      const auto pending=g_crispPending;const auto before=take(rig.ctx.Get());
      const auto toneDraw=+[](void* cookie){static_cast<ID3D11DeviceContext*>(cookie)->Draw(3,0);};
      uiLayerNativeHudTonePhases(rig.ctx.Get(),toneDraw,rig.ctx.Get());
      phaseCheck(!g_nativeHudPhases[eye].failure,"phase HDR tone completes");
      phaseCheck(std::memcmp(&pending,&g_crispPending,sizeof(pending))==0 && detail::g_uiLayerCrispPending && native.hdrToneSeq!=sequence,"phase tone preserves pending native tone and native publication");
      phaseCheck(same(before,take(rig.ctx.Get())),"phase tone restores all native bindings");ranges.probe(rig,true);
      for(unsigned phase=1;phase<multiplier;++phase){
        const auto& e=g_nativeHudPhases[eye].eyes[phase-1];phaseCheck(e.hdrToneSeq==sequence && e.draws==1,"each phase HDR tone published exactly once");
        const auto p=pixels(rig,e.tex.Get());const double light[3]={.25*(phase+1),.5,.75};
        for(const auto pixel:p){for(unsigned c=0;c<3;++c)phaseCheck(std::abs(int((pixel>>(8*c))&255)-int(std::lround(light[c]/(1+light[c])*255)))<=1,"HDR tone per-phase nonlinear light numeric oracle");phaseCheck(std::abs(int(pixel>>24)-128)<=1,"HDR coverage remains phase transmittance");}
      }
      phaseCheck(uiLayerCrispToneBegin(rig.ctx.Get()),"native tone still begins after phases");toneDraw(rig.ctx.Get());while(uiLayerCrispToneNext(rig.ctx.Get()))toneDraw(rig.ctx.Get());uiLayerCrispToneEnd(rig.ctx.Get());
      phaseCheck(native.hdrToneSeq==sequence && !g_crispPending.pending,"original native tone publishes independently");
      const auto nativePixels=pixels(rig,native.tex.Get());const double nativeLight[3]={.25,.5,.75};
      for(unsigned c=0;c<3;++c)phaseCheck(std::abs(int((nativePixels[nativePixels.size()/2]>>(8*c))&255)-int(std::lround(nativeLight[c]/(1+nativeLight[c])*255)))<=1,"native tone after phases reads correct ranged b2 row16");
    }
    // A tone issue that faults still has to restore b2's range before the
    // original native tone consumes its preserved pending record.
    {
        const unsigned eye=0;const uint64_t sequence=350;sourcePair(3,sequence);g_stubs.seq=sequence;
        native_hud_phase::Source selected;phaseCheck(nativeHudFrame(eye,sequence,selected),"tone fault phase source selected");
        for(unsigned phase=0;phase<3;++phase){
            if(phase)std::swap(g_eye[eye],g_nativeHudPhases[eye].eyes[phase-1]);
            auto& e=g_eye[eye];e.door.fullW=kDoorW;e.door.fullH=kDoorH;
            phaseCheck(ensureLayerFor(rig.ctx.Get(),int(eye)) && ensureHdrLayerFor(rig.ctx.Get(),int(eye)),"tone fault planes ready");
            const float light[4]={.25f,.5f,.75f,.5f};rig.ctx->ClearRenderTargetView(e.hdrRtv.Get(),light);
            e.hdrSeq=sequence;e.hdrDraws=1;e.seq=e.hdrToneSeq=e.mSeq=0;e.draws=e.wDraws=0;e.coveragePending=false;
            if(phase)std::swap(g_eye[eye],g_nativeHudPhases[eye].eyes[phase-1]);
        }
        auto& native=g_eye[eye];bindGame(rig,int(eye));rig.ctx->VSSetShader(toneVs.Get(),nullptr,0);rig.ctx->PSSetShader(tonePs.Get(),nullptr,0);
        rig.ctx->IASetInputLayout(nullptr);rig.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11ShaderResourceView* input=native.hdrSrv.Get();rig.ctx->PSSetShaderResources(0,1,&input);
        auto& slot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::PsSrv0)];slot.ptr=input;++slot.gen;
        ranges.bindBorrowed();ranges.bindTone();crispArm(int(eye),sequence,0,rig.eye[eye].tex.Get(),native.hdrTex.Get(),11,12);
        const auto pending=g_crispPending;const auto before=take(rig.ctx.Get());
        const auto fault=+[](void* cookie){static_cast<ID3D11DeviceContext*>(cookie)->Draw(3,0);RaiseException(0xe0421414,0,0,nullptr);};
        uiLayerNativeHudTonePhases(rig.ctx.Get(),fault,rig.ctx.Get());
        phaseCheck(g_nativeHudPhases[eye].failure && same(before,take(rig.ctx.Get())),"tone SEH withholds phase and restores native pipeline");
        phaseCheck(std::memcmp(&pending,&g_crispPending,sizeof(pending))==0 && native.hdrToneSeq!=sequence,"tone SEH preserves unpublished native pending record");
        ranges.probe(rig,true);
        phaseCheck(uiLayerCrispToneBegin(rig.ctx.Get()),"native tone remains available after phase SEH");rig.ctx->Draw(3,0);
        while(uiLayerCrispToneNext(rig.ctx.Get()))rig.ctx->Draw(3,0);uiLayerCrispToneEnd(rig.ctx.Get());
        const auto color=pixels(rig,native.tex.Get());const double light[3]={.25,.5,.75};
        for(unsigned c=0;c<3;++c)phaseCheck(std::abs(int((color[color.size()/2]>>(8*c))&255)-int(std::lround(light[c]/(1+light[c])*255)))<=1,"native tone after SEH reads original b2 row16");
        phaseCheck(!g_stoodDown && !g_crispStoodDown && !g_weaponsStoodDown,"phase tone fault does not stand down native halves");phaseCheck(!g_flatComputeInternal,"tone SEH restores private binding-observer scope");
    }
    const unsigned baselineChecks=g_checks;
    const unsigned baselineIssues=replayIssues;
    // A real SV_InstanceID shader makes StartInstance part of this synthetic
    // draw's object identity. Only record 7 has fixture-owned attachment/unit
    // evidence; record 8 remains refused. This is not evidence about game HRCs.
    const auto instanceCode=compileCode("float4 main(float4 p:POSITION,uint instance:SV_InstanceID):SV_Position{p.x+=(float(instance)-7)*.125*p.w;return p;}","vs_5_0");
    const auto instanceHash=remember('v',instanceCode);
    ComPtr<ID3D11VertexShader> instanceVs;
    ComPtr<ID3D11InputLayout> instanceLayout;
    phaseCheck(SUCCEEDED(rig.dev->CreateVertexShader(instanceCode.data(),instanceCode.size(),nullptr,&instanceVs)),"instance-sensitive synthetic VS created");
    phaseCheck(SUCCEEDED(rig.dev->CreateInputLayout(&element,1,instanceCode.data(),instanceCode.size(),&instanceLayout)),"instance-sensitive input layout created");
    const auto oldVsSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];
    const auto oldPsSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)];
    NativeHudPipeline originalPipeline;originalPipeline.save(rig.ctx.Get(),false);
    g_nativeHudTestVs=instanceHash;
    for(unsigned multiplier:{2u,3u})for(unsigned eye=0;eye<2;++eye){
        Snap identicalBindings{};
        for(unsigned trial=0;trial<3;++trial){
            const uint64_t sequence=80+(multiplier-2)*20+eye*4+trial;
            sourcePair(multiplier,sequence);g_stubs.seq=sequence;doorFrame(rig,sequence-1);
            bindGame(rig,int(eye),blends[0].Get(),rig.dsOff.Get());
            const D3D11_RECT scissor{0,0,LONG(kEyeW),LONG(kEyeH)};rig.ctx->RSSetScissorRects(1,&scissor);
            rig.ctx->VSSetShader(instanceVs.Get(),nullptr,0);rig.ctx->PSSetShader(ps.Get(),nullptr,0);
            rig.ctx->IASetInputLayout(instanceLayout.Get());rig.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            std::array<std::array<float,4>,6> vertexData{};
            const V points[6]={{-.32,-.25,-1.1},{-.32,.25,-1.1},{.32,.25,-1.1},{-.32,-.25,-1.1},{.32,.25,-1.1},{.32,-.25,-1.1}};
            for(unsigned i=0;i<6;++i)vertexData[i]=projectB(eye,points[i],.25);
            phaseCheck(nativeHudUpload(rig.ctx.Get(),vertices.Get(),vertexData.data(),sizeof(vertexData)),"synthetic instance metric vertices uploaded");
            phaseCheck(nativeHudUpload(rig.ctx.Get(),material.Get(),materials[0].c,sizeof(materials[0].c)),"synthetic instance material uploaded");
            ID3D11Buffer* vertex=vertices.Get();UINT stride=16,offset=0;rig.ctx->IASetVertexBuffers(0,1,&vertex,&stride,&offset);
            ID3D11Buffer* color=material.Get();rig.ctx->PSSetConstantBuffers(0,1,&color);
            auto& vertexSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)];vertexSlot.ptr=instanceVs.Get();vertexSlot.hash=instanceHash;++vertexSlot.gen;
            auto& pixelSlot=detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)];pixelSlot.ptr=ps.Get();pixelSlot.hash=ph;++pixelSlot.gen;
            DrawArgs offsets{};offsets.startInstance=trial==1?8:7;
            const UiLayerNativeHudDrawArguments arguments{'N',6,1,&offsets};
            ArgumentIssue call{rig.ctx.Get(),&arguments};
            phaseCheck(uiLayerDecide(rig.ctx.Get(),int(UiLayerFamily::kPanel),true,false),"instance original draw admitted by native UI");
            phaseCheck(uiLayerBegin(rig.ctx.Get()),"instance original draw begins");
            rig.ctx->DrawInstanced(arguments.count,arguments.instances,UINT(offsets.base),offsets.startInstance);uiLayerEnd(rig.ctx.Get());
            const auto before=take(rig.ctx.Get());
            if(!trial)identicalBindings=before;
            else phaseCheck(same(identicalBindings,before),"different StartInstance has identical shaders/targets/DS/viewport/blend/SRVs");
            const auto callsBefore=geometryProviderCalls,issuesBefore=replayIssues;
            uiLayerNativeHudPhases(rig.ctx.Get(),issueArguments,&call,arguments);
            uiLayerSeedDrawOutcome(true,false,true,true);
            phaseCheck(geometryProviderCalls==callsBefore+1,"provider receives each distinct instance draw synchronously");
            phaseCheck(observedArguments.identity==&offsets && observedArguments.kind=='N' && observedArguments.count==6 &&
                observedArguments.instances==1 && observedArguments.offsets.start==offsets.start && observedArguments.offsets.base==offsets.base &&
                observedArguments.offsets.startInstance==offsets.startInstance,"provider receives exact original DrawArgs object and values");
            phaseCheck(same(before,take(rig.ctx.Get())),"instance admission/refusal restores native pipeline");
            const auto& phases=g_nativeHudPhases[eye];
            if(trial==1){
                phaseCheck(phases.failure==16 && replayIssues==issuesBefore,"same bindings with unattested StartInstance refuse all phase issues");
                offsets.startInstance=7;
                uiLayerNativeHudPhases(rig.ctx.Get(),issueArguments,&call,arguments);
                phaseCheck(phases.failure==16 && replayIssues==issuesBefore && geometryProviderCalls==callsBefore+1,"later attested instance cannot erase an earlier refusal in the same source");
            }else{
                phaseCheck(!phases.failure && replayIssues==issuesBefore+multiplier-1,"attested synthetic instance replays every requested phase");
                for(unsigned phase=1;phase<multiplier;++phase){
                    const auto& layer=phases.eyes[phase-1];
                    phaseCheck(layer.seq==sequence && layer.draws==1,"attested instance publishes one ordered phase draw");
                    const auto colorPixels=pixels(rig,layer.tex.Get());
                    bool colored=false;for(auto pixel:colorPixels)colored=colored || (pixel&0x00ffffffu)!=0;
                    phaseCheck(colored,"actual instanced phase draw produces native HUD light");
                }
            }
        }
    }
    g_nativeHudTestVs=vh;
    phaseCheck(originalPipeline.restore(rig.ctx.Get()),"provenance fixture restores original pipeline");
    rig.ctx->VSSetShader(vs.Get(),nullptr,0);rig.ctx->PSSetShader(ps.Get(),nullptr,0);rig.ctx->IASetInputLayout(layout.Get());
    detail::g_bindingSlots[static_cast<size_t>(BindSlot::Vs)]=oldVsSlot;
    detail::g_bindingSlots[static_cast<size_t>(BindSlot::Ps)]=oldPsSlot;
    g_draw=savedDraw;
    // Invalid or omitted arguments must poison the source before any provider
    // call, even though shaders, buffers and the prior attachment are known.
    DrawArgs validOffsets{};
    const UiLayerNativeHudDrawArguments invalidArguments[]={
        {},{'D',6,1,nullptr},{'?',6,1,&validOffsets},{'D',0,1,&validOffsets},
        {'D',6,0,&validOffsets},{'D',6,2,&validOffsets}
    };
    for(unsigned trial=0;trial<sizeof(invalidArguments)/sizeof(invalidArguments[0]);++trial){
        const uint64_t sequence=120+trial;sourcePair(3,sequence);g_draw=savedDraw;g_draw.seq=sequence;
        const auto before=take(rig.ctx.Get());const auto callsBefore=geometryProviderCalls,issuesBefore=replayIssues;
        if(!trial)uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get());
        else uiLayerNativeHudPhases(rig.ctx.Get(),issue,rig.ctx.Get(),invalidArguments[trial]);
        phaseCheck(g_nativeHudPhases[unsigned(savedDraw.eye)].failure==17,"missing/invalid draw arguments poison the complete phase source");
        phaseCheck(geometryProviderCalls==callsBefore && replayIssues==issuesBefore,"missing/invalid arguments refuse before provider or draw");
        phaseCheck(same(before,take(rig.ctx.Get())) && !g_stoodDown && !g_crispStoodDown && !g_weaponsStoodDown,"argument refusal preserves native bindings and availability");
    }
    std::printf("native HUD draw-argument provenance: checks=%u prior_checks=%u prior_replay_issues=%u\n",g_checks-baselineChecks,baselineChecks,baselineIssues);
    testPairSemanticIdentity();
    testEmptyPhases(rig);
    if(!redWriteback){nativeHudLiveCases(rig);nativeHudStencilCases(rig);nativeHudPredicationCases(rig);}
    native_hud_phase::enabled.store(false);native_hud_phase::sourceProvider.store(nullptr);uiLayerSetNativeHudGeometryProvider(nullptr);uiLayerShutdown();
    std::printf("native_hud_phase_test WARP: checks=%u failures=%u replay_issues=%u hardware=0\n",g_checks,g_fails,replayIssues);
    return g_fails?1:0;
}

int main(int argc,char** argv) {
    if ((argc == 2 || argc == 3) && std::strcmp(argv[1], "--target-hologram") == 0) {
        try {
            Rig rig;
            if (!setup(rig, false)) return 2;
            const char* vs = argc == 3 ? argv[2] : "tools/ui_holo_test/fixtures/vs_8F0406C30FE7F2DC.dxbc";
            native_hud_target_hologram::run(rig, vs);
            std::printf("native HUD target hologram WARP: checks=%u failures=%u hardware=0\n", g_checks, g_fails);
            return g_fails ? 1 : 0;
        } catch (const std::exception& e) {
            std::printf("FAIL: native HUD target hologram fixture: %s\n", e.what());
            return 2;
        }
    }
    if(argc==2 && std::strcmp(argv[1],"--panel-probe")==0){
        try {
            Rig rig;if(!setup(rig,false))return 2;
            nativeHudPanelProbeCases(rig);edvr::uiLayerShutdown();return g_fails?1:0;
        } catch(const std::exception& e){std::printf("FAIL: panel probe fixture exception: %s\n",e.what());return 2;}
    }
    if(argc==2 && std::strcmp(argv[1],"--dry-run")==0){
        std::puts("native_hud_phase_test: dry-run (no device, no files)");
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"--stencil")==0){
        try {
            Rig rig;if(!setup(rig,false))return 2;
            auto& cfg=edvr::Config::get();cfg.set("fix.ui_quality","100");cfg.set("fix.temporal_aa","dlss");cfg.set("fix.hud_antialiasing","off");
            edvr::uiLayerConfigure(cfg);g_screenHeld=0;g_stubs.journalOnFoot=false;
            g_stubs.ownerValid=true;g_stubs.ownerDevice=rig.dev.Get();g_stubs.ownerContext=rig.ctx.Get();
            nativeHudStencilCases(rig);
            edvr::native_hud_phase::enabled.store(false);edvr::uiLayerShutdown();return g_fails?1:0;
        } catch(const std::exception& e){std::printf("FAIL: stencil fixture exception: %s\n",e.what());return 2;}
    }
    if(argc==2 && std::strcmp(argv[1],"--tone-uav")==0){
        try {return runToneUavRefusal();}
        catch(const std::exception& e){std::printf("FAIL: tone UAV fixture exception: %s\n",e.what());return 2;}
    }
    if (argc == 2 && std::strcmp(argv[1], "--predication") == 0) {
        try {
            Rig rig;
            if (!setup(rig, false)) return 2;
            auto& cfg = edvr::Config::get();
            cfg.set("fix.ui_quality", "100");
            cfg.set("fix.temporal_aa", "dlss");
            cfg.set("fix.hud_antialiasing", "off");
            edvr::uiLayerConfigure(cfg);
            edvr::g_screenHeld = 0;
            g_stubs.ownerValid = true;
            g_stubs.ownerDevice = rig.dev.Get();
            g_stubs.ownerContext = rig.ctx.Get();
            nativeHudPredicationCases(rig);
            edvr::uiLayerShutdown();
            return g_fails ? 1 : 0;
        } catch (const std::exception& e) {
            std::printf("FAIL: predication fixture exception: %s\n", e.what());
            return 2;
        }
    }
    const bool red=argc==2 && std::strcmp(argv[1],"--red-post-writeback")==0;
    if(argc!=2 || (!red && std::strcmp(argv[1],"--self-test")!=0)){
        std::puts("usage: native_hud_phase_test --self-test | --red-post-writeback | --panel-probe | --tone-uav | --predication | --target-hologram [vs-path] | --dry-run");
        return 2;
    }
    try {return runPhaseProof(red);}
    catch(const std::exception& e){std::printf("FAIL: native HUD fixture exception: %s\n",e.what());return 2;}
}
