#pragma once
#include "../../src/d3d11/native_hud_draw_inputs.h"
#include <thread>

// Real WARP objects and production input reads. The check callback lets the
// gated phase rig count these cases without registering a synthetic provider.
template<class Check>
void nativeHudInputCases(ID3D11Device* device,ID3D11DeviceContext* context,Check check) {
    using Microsoft::WRL::ComPtr;
    namespace input=edvr::native_hud_inputs;
    using Snapshot=edvr::EyeDrawSnapshot;
    auto hr=[&](HRESULT result,const char* what){check(SUCCEEDED(result),what);return SUCCEEDED(result);};
    const char* shader=
        "float4 main(float3 p:POSITION,uint2 r:INSTANCEANDMODELDATAINDEX):SV_Position"
        "{return float4(p+float3(r.x,r.y,0),1);}";
    ComPtr<ID3DBlob> code,error;
    if(!hr(D3DCompile(shader,std::strlen(shader),"native HUD input cases",nullptr,nullptr,"main","vs_5_0",0,0,&code,&error),
           "compile real input signature"))return;
    auto layout=[&](uint64_t vs,DXGI_FORMAT recordFormat=DXGI_FORMAT_R32G32_UINT,UINT step=1,
                    D3D11_INPUT_CLASSIFICATION cls=D3D11_INPUT_PER_INSTANCE_DATA,bool instancePosition=false,bool remember=true) {
        D3D11_INPUT_ELEMENT_DESC desc[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,3,4,
             instancePosition?D3D11_INPUT_PER_INSTANCE_DATA:D3D11_INPUT_PER_VERTEX_DATA,instancePosition?step:0},
            {"INSTANCEANDMODELDATAINDEX",0,recordFormat,5,4,cls,cls==D3D11_INPUT_PER_INSTANCE_DATA?step:0}};
        ComPtr<ID3D11InputLayout> result;
        if(hr(device->CreateInputLayout(desc,2,code->GetBufferPointer(),code->GetBufferSize(),&result),"real CreateInputLayout") && remember)
            Snapshot::rememberLayout(result.Get(),desc,2,vs);
        return result;
    };
    auto buffer=[&](const void* values,UINT bytes,UINT bind,D3D11_USAGE usage=D3D11_USAGE_DEFAULT) {
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=bytes;desc.Usage=usage;desc.BindFlags=bind;
        if(usage==D3D11_USAGE_DYNAMIC)desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        D3D11_SUBRESOURCE_DATA data{values,0,0};ComPtr<ID3D11Buffer> result;
        hr(device->CreateBuffer(&desc,&data,&result),"real CreateBuffer");return result;
    };
    struct Vertex {uint32_t padding;float xyz[3];};
    Vertex vertices[16]{};
    uint32_t records[16][3]{};
    for(uint32_t i=0;i<16;++i) {
        vertices[i].xyz[0]=float(i);vertices[i].xyz[1]=float(i+20);vertices[i].xyz[2]=float(i+40);
        records[i][1]=100+i;records[i][2]=900+i;
    }
    auto vb=buffer(vertices,sizeof(vertices),D3D11_BIND_VERTEX_BUFFER);
    auto recordsBuffer=buffer(records,sizeof(records),D3D11_BIND_VERTEX_BUFFER);
    UINT vertexStride=sizeof(Vertex),recordStride=sizeof(records[0]),bindingOffset=0;
    ID3D11Buffer* raw=vb.Get();context->IASetVertexBuffers(3,1,&raw,&vertexStride,&bindingOffset);
    raw=recordsBuffer.Get();context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    auto ordinary=layout(Snapshot::kHolo);
    context->IASetInputLayout(ordinary.Get());
    input::Reader reader(context,GetCurrentThreadId());input::Evidence out;
    edvr::DrawArgs offsets{};offsets.base=2;offsets.startInstance=3;
    edvr::UiLayerNativeHudDrawArguments args{'N',3,4,&offsets};
    auto read=[&](uint64_t vs=Snapshot::kHolo){return reader.read(context,vs,args,out);};
    check(read() && out.vertices==std::vector<uint32_t>({2,3,4}) &&
          out.recordIndices==std::vector<uint32_t>({103,104,105,106}),"nonzero start vertex and start instance resolve actual bytes");
    const auto* position=out.element(0,1,2,12);float x=0;if(position)std::memcpy(&x,position,4);
    check(position && x==3 && out.layout[0].slot==3 && out.layout[1].slot==5,"geometry uses original slots, element offsets and strides");
    static unsigned inputUnmaps=0;
    const auto stageFault=[&](input::Reader& inputReader, const auto& readInputs) {
        for(bool afterUnmap:{false,true}){
            inputUnmaps=0;
            const bool previous=edvr::g_vrWorldInternal;
            const bool previousCompute=edvr::g_flatComputeInternal;
            inputReader.afterMapForTest=afterUnmap?nullptr:+[]{RaiseException(EXCEPTION_ACCESS_VIOLATION,0,0,nullptr);};
            inputReader.afterUnmapForTest=afterUnmap?+[]{++inputUnmaps;RaiseException(EXCEPTION_ACCESS_VIOLATION,0,0,nullptr);}
                                                    :+[]{++inputUnmaps;};
            bool accepted=false;
            edvr::guarded("nativeHudInputTest.driveStagingFault",[&]{accepted=readInputs();});
            const bool routeRestored=edvr::g_vrWorldInternal==previous&&edvr::g_flatComputeInternal==previousCompute;
            edvr::g_vrWorldInternal=previous;
            edvr::g_flatComputeInternal=previousCompute;
            inputReader.afterMapForTest=nullptr;
            inputReader.afterUnmapForTest=nullptr;
            check(!accepted && routeRestored && inputUnmaps==1,
                  "staging fault closes the map and restores the game draw route");
            check(readInputs(),"next original input read succeeds after staging fault");
        }
    };
    stageFault(reader,read);
    auto step2=layout(Snapshot::kHolo,DXGI_FORMAT_R32G32_UINT,2);context->IASetInputLayout(step2.Get());
    check(read() && out.recordIndices==std::vector<uint32_t>({103,103,104,104}),"step two adds start instance after division");
    bindingOffset=sizeof(records[0]);context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    check(read() && out.recordIndices==std::vector<uint32_t>({104,104,105,105}),"VB binding byte offset contributes to record index");
    bindingOffset=0;context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    for(uint64_t vs:{Snapshot::kHolo,Snapshot::kHoloGuiFxOff,Snapshot::kOnFootHudA,Snapshot::kOnFootHudB})
        check(read(vs) && out.recordIndices.size()==4,"each pool HUD family resolves current instance records");
    auto noShadow=layout(edvr::kHoloNoShadowVs);context->IASetInputLayout(noShadow.Get());
    check(read(edvr::kHoloNoShadowVs) && out.recordIndices==std::vector<uint32_t>({103,104,105,106}),
          "925A panel layout and full input read resolve original pool record indices");
    check(reader.readInstances(context,edvr::kHoloNoShadowVs,args,out) && out.vertices.empty() &&
          out.recordIndices==std::vector<uint32_t>({103,104,105,106}),
          "925A panel narrow input read resolves original pool record indices");

    // D/I ignore StartInstanceLocation even if DrawArgs carries stale data.
    context->IASetInputLayout(ordinary.Get());args.kind='D';args.instances=1;
    check(read() && out.recordIndices[0]==100 && out.vertices[0]==2,"Draw uses one instance from zero");
    const uint16_t indices16[]={99,99,4,5,6};
    auto ib16=buffer(indices16,sizeof(indices16),D3D11_BIND_INDEX_BUFFER,D3D11_USAGE_IMMUTABLE);
    context->IASetIndexBuffer(ib16.Get(),DXGI_FORMAT_R16_UINT,2);
    args.kind='I';offsets.start=1;offsets.base=-2;
    check(read() && out.vertices==std::vector<uint32_t>({2,3,4}) && out.recordIndices[0]==100,
          "DrawIndexed resolves R16 indices plus binding offset, start and signed base");
    const uint32_t indices32[]={99,99,4,5,6};
    auto ib32=buffer(indices32,sizeof(indices32),D3D11_BIND_INDEX_BUFFER);
    context->IASetIndexBuffer(ib32.Get(),DXGI_FORMAT_R32_UINT,4);args.kind='X';args.instances=4;
    check(read() && out.vertices==std::vector<uint32_t>({2,3,4}) && out.recordIndices[0]==103,
          "DrawIndexedInstanced resolves R32 and the instance start");
    offsets.base=-5;check(!read() && out.refusal==input::Refusal::Bounds && out.vertices.empty(),"negative resulting vertex refuses and clears partial evidence");
    offsets.base=INT32_MAX;check(!read(),"large signed base rejects out of bounds VB");offsets.base=-2;
    const uint32_t overflowIndices[]={UINT32_MAX,UINT32_MAX,UINT32_MAX};
    auto overflowIb=buffer(overflowIndices,sizeof(overflowIndices),D3D11_BIND_INDEX_BUFFER);
    context->IASetIndexBuffer(overflowIb.Get(),DXGI_FORMAT_R32_UINT,0);offsets.start=0;offsets.base=1;
    check(!read() && out.refusal==input::Refusal::Bounds,"R32 index plus signed base cannot wrap to a valid vertex");
    context->IASetIndexBuffer(ib32.Get(),DXGI_FORMAT_R32_UINT,4);offsets.start=1;offsets.base=-2;
    offsets.start=UINT32_MAX;check(!read(),"overflowing index range refuses before GPU copy");offsets.start=1;
    context->IASetIndexBuffer(ib32.Get(),DXGI_FORMAT_R32_UINT,2);check(!read(),"misaligned IB binding offset refuses");
    context->IASetIndexBuffer(nullptr,DXGI_FORMAT_R16_UINT,0);check(!read(),"missing IB refuses");
    context->IASetIndexBuffer(ib32.Get(),DXGI_FORMAT_R32_UINT,4);
    args.kind='N';offsets.base=2;

    auto wrongFormat=layout(Snapshot::kHolo,DXGI_FORMAT_R32G32_FLOAT);context->IASetInputLayout(wrongFormat.Get());
    check(!read() && out.refusal==input::Refusal::RecordInput,"float record input never reinterpreted as uint");
    auto perVertex=layout(Snapshot::kHolo,DXGI_FORMAT_R32G32_UINT,0,D3D11_INPUT_PER_VERTEX_DATA);context->IASetInputLayout(perVertex.Get());
    check(!read() && out.refusal==input::Refusal::RecordInput,"per-vertex record index is unsupported");
    auto zeroStep=layout(Snapshot::kHolo,DXGI_FORMAT_R32G32_UINT,0);context->IASetInputLayout(zeroStep.Get());
    check(!read(),"zero step cannot certify record progression");
    auto unknown=layout(Snapshot::kHolo,DXGI_FORMAT_R32G32_UINT,1,D3D11_INPUT_PER_INSTANCE_DATA,false,false);
    context->IASetInputLayout(unknown.Get());check(!read() && out.refusal==input::Refusal::Layout,"missing original metadata refuses");
    context->IASetInputLayout(nullptr);check(!read(),"missing layout refuses");context->IASetInputLayout(ordinary.Get());
    ID3D11Buffer* absent=nullptr;context->IASetVertexBuffers(5,1,&absent,&recordStride,&bindingOffset);
    check(!read() && out.refusal==input::Refusal::Binding,"misbound record slot refuses");
    UINT shortStride=4;context->IASetVertexBuffers(5,1,&raw,&shortStride,&bindingOffset);check(!read(),"element beyond stride refuses");
    context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    bindingOffset=2;context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    check(!read(),"misaligned VB byte offset refuses");
    bindingOffset=0;context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    offsets.startInstance=15;check(!read(),"instance range beyond bound buffer refuses");
    offsets.startInstance=UINT32_MAX;check(!read(),"instance address overflow refuses");offsets.startInstance=3;
    args.count=input::kMaxVertices+1;check(!read() && out.refusal==input::Refusal::Arguments,"vertex count bound");args.count=3;
    args.instances=input::kMaxInstances+1;check(!read(),"instance count bound");args.instances=4;
    args.count=0;check(!read(),"empty draw refuses");args.count=3;
    args.kind='Y';check(!read(),"indirect arguments without original values refuse");args.kind='D';
    check(!read(),"noninstanced draw cannot have multiple instances");args.kind='N';
    args.offsets=nullptr;check(!read(),"missing original offsets refuse");args.offsets=&offsets;
    check(!read(123),"unsupported shader refuses");
    bool wrongThreadAccepted=true;
    std::thread worker([&]{input::Evidence other;wrongThreadAccepted=reader.read(context,Snapshot::kHolo,args,other) || other.refusal!=input::Refusal::Thread;});worker.join();
    check(!wrongThreadAccepted,"wrong thread refuses before any context access");
    ComPtr<ID3D11DeviceContext> deferred;hr(device->CreateDeferredContext(0,&deferred),"create real deferred context");
    check(!reader.read(deferred.Get(),Snapshot::kHolo,args,out),"foreign deferred context refuses");
    input::Reader deferredReader(deferred.Get(),GetCurrentThreadId());
    check(!deferredReader.read(deferred.Get(),Snapshot::kHolo,args,out),"reader cannot adopt a deferred context");
    ComPtr<ID3D11Device> otherDevice;ComPtr<ID3D11DeviceContext> otherContext;
    if(hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&otherDevice,nullptr,&otherContext),
          "create second real device")) {
        check(!reader.read(otherContext.Get(),Snapshot::kHolo,args,out) && out.refusal==input::Refusal::Context,
              "old reader and immutable cache cannot cross a device change");
    }

    // No stale cache for writable DEFAULT or DYNAMIC streams.
    records[3][1]=777;context->UpdateSubresource(recordsBuffer.Get(),0,nullptr,records,0,0);
    check(read() && out.recordIndices[0]==777,"DEFAULT mutation is visible on the next draw");
    auto dynamic=buffer(records,sizeof(records),D3D11_BIND_VERTEX_BUFFER,D3D11_USAGE_DYNAMIC);
    raw=dynamic.Get();context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    check(read() && out.recordIndices[0]==777,"DYNAMIC initial content");
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(hr(context->Map(dynamic.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"map dynamic input")) {
        records[3][1]=888;std::memcpy(mapped.pData,records,sizeof(records));context->Unmap(dynamic.Get(),0);
    }
    check(read() && out.recordIndices[0]==888,"WRITE_DISCARD mutation cannot reuse earlier bytes");
    auto immutable=buffer(records,sizeof(records),D3D11_BIND_VERTEX_BUFFER,D3D11_USAGE_IMMUTABLE);
    raw=immutable.Get();context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    check(read() && out.recordIndices[0]==888 && read() && out.recordIndices[0]==888,"immutable retained-range cache preserves exact bytes");

    // B779 needs geometry but has no pool-record requirement. VS94 needs an
    // actual per-instance POSITION0, independent of any record-index input.
    const char* positionShader="float4 main(float3 p:POSITION):SV_Position{return float4(p,1);}";
    ComPtr<ID3DBlob> positionCode;
    if(!hr(D3DCompile(positionShader,std::strlen(positionShader),"position signature",nullptr,nullptr,"main","vs_5_0",0,0,&positionCode,&error),
           "compile position signature"))return;
    auto positionLayout=[&](uint64_t vs,D3D11_INPUT_CLASSIFICATION cls,UINT step) {
        D3D11_INPUT_ELEMENT_DESC desc{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,3,D3D11_APPEND_ALIGNED_ELEMENT,cls,step};
        ComPtr<ID3D11InputLayout> result;
        if(hr(device->CreateInputLayout(&desc,1,positionCode->GetBufferPointer(),positionCode->GetBufferSize(),&result),"position CreateInputLayout"))
            Snapshot::rememberLayout(result.Get(),&desc,1,vs);
        return result;
    };
    auto hud=positionLayout(Snapshot::kHud,D3D11_INPUT_PER_VERTEX_DATA,0);context->IASetInputLayout(hud.Get());
    check(read(Snapshot::kHud) && out.recordIndices.empty() && !out.vs94DenominatorConstantPerPrimitive,
          "B779 geometry layout captured without record index");
    auto radar=positionLayout(edvr::kHoloContactE,D3D11_INPUT_PER_INSTANCE_DATA,2);context->IASetInputLayout(radar.Get());
    check(read(edvr::kHoloContactE) && out.vs94DenominatorConstantPerPrimitive && out.offsets[0]==0,
          "VS94 original per-instance POSITION0 and step certify constant per primitive");
    const auto* p0=out.element(0,0,0,12);const auto* p1=out.element(0,2,1,12);const auto* p2=out.element(0,1,2,12);
    check(p0 && p1 && p2 && std::memcmp(p0,p1,12)==0 && std::memcmp(p0,p2,12)!=0,"VS94 position constant within step group but changes for next instance group");
    check(!out.element(1,0,0,4) && !out.element(0,3,0,4) && !out.element(0,0,4,4) && !out.element(0,0,0,16),
          "element access enforces semantic, vertex, instance and format bounds");
    auto radarVertex=positionLayout(edvr::kHoloContactE,D3D11_INPUT_PER_VERTEX_DATA,0);context->IASetInputLayout(radarVertex.Get());
    check(!read(edvr::kHoloContactE),"VS94 per-vertex position cannot certify interpolation");
    auto radarZero=positionLayout(edvr::kHoloContactE,D3D11_INPUT_PER_INSTANCE_DATA,0);context->IASetInputLayout(radarZero.Get());
    check(!read(edvr::kHoloContactE),"VS94 zero step refuses");

    // A small count with a sparse VB span must still respect the byte budget.
    std::vector<uint8_t> sparse(8192);auto large=buffer(sparse.data(),static_cast<UINT>(sparse.size()),D3D11_BIND_VERTEX_BUFFER);
    raw=large.Get();UINT sparseStride=2048;context->IASetVertexBuffers(3,1,&raw,&sparseStride,&bindingOffset);
    context->IASetInputLayout(hud.Get());offsets.base=0;
    check(!read(Snapshot::kHud) && out.refusal==input::Refusal::Budget,"4 KiB total copy cap refuses sparse geometry");

    // Existing owner CPU shadow is invoked first for a current exact range.
    struct Shadow {ID3D11Buffer* buffer;const void* data;size_t size;unsigned hits=0;} shadow{vb.Get(),vertices,sizeof(vertices)};
    auto shadowRead=+[](void* cookie,ID3D11Buffer* source,uint32_t first,uint32_t bytes,void* target) noexcept {
        auto& s=*static_cast<Shadow*>(cookie);
        if(source!=s.buffer || first>s.size || bytes>s.size-first)return false;
        std::memcpy(target,static_cast<const uint8_t*>(s.data)+first,bytes);++s.hits;return true;
    };
    input::Reader shadowReader(context,GetCurrentThreadId(),shadowRead,&shadow);
    raw=vb.Get();context->IASetVertexBuffers(3,1,&raw,&vertexStride,&bindingOffset);
    check(shadowReader.read(context,Snapshot::kHud,args,out) && shadow.hits==1,"existing owner shadow precedes GPU fallback");
    ComPtr<ID3D11InputLayout> preserved;context->IAGetInputLayout(&preserved);
    ComPtr<ID3D11Buffer> preservedBuffer;UINT preservedStride=0,preservedOffset=0;
    context->IAGetVertexBuffers(3,1,&preservedBuffer,&preservedStride,&preservedOffset);
    check(preserved.Get()==hud.Get() && preservedBuffer.Get()==vb.Get() && preservedStride==vertexStride && !preservedOffset,
          "evidence reads preserve original IA state");

    // Narrow evidence has no dependency on geometry count, IB, per-vertex VB,
    // or stride gaps. Exercise actual large-stride buffers, not synthetic bytes
    // passed directly into the reader.
    const UINT wideStride=128;
    std::vector<uint8_t> wideRecords(68*wideStride);
    for(uint32_t i=0;i<68;++i) {
        const uint32_t value=7000+i;std::memcpy(wideRecords.data()+i*wideStride+12,&value,4);
    }
    auto wide=buffer(wideRecords.data(),static_cast<UINT>(wideRecords.size()),D3D11_BIND_VERTEX_BUFFER);
    raw=wide.Get();bindingOffset=8;recordStride=wideStride;
    context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    context->IASetVertexBuffers(3,1,&absent,&vertexStride,&bindingOffset);
    context->IASetIndexBuffer(nullptr,DXGI_FORMAT_UNKNOWN,0);
    context->IASetInputLayout(ordinary.Get());
    args={'X',UINT32_MAX,64,&offsets};offsets={UINT32_MAX,INT32_MIN,3};
    check(reader.readInstances(context,Snapshot::kHolo,args,out) && out.vertices.empty() &&
          out.recordIndices.size()==64 && out.recordIndices.front()==7003 && out.recordIndices.back()==7066 &&
          out.readBytes==256,"large indexed draw reads only 64 record x values across large stride gaps");
    check(!out.element(0,0,0,4) && out.element(1,0,0,4) && !out.element(1,0,0,8),
          "narrow evidence exposes only selected instance x bytes, no geometry or y claim");
    check(!reader.read(context,Snapshot::kHolo,args,out),"full read retains original vertex count cap");
    for(char kind:{'D','I','N','X'}) {
        args.kind=kind;args.instances=(kind=='D' || kind=='I')?1:64;
        check(reader.readInstances(context,Snapshot::kHolo,args,out) &&
              out.recordIndices.front()==((kind=='D' || kind=='I')?7000u:7003u),
              "narrow mode preserves each original draw kind's instance semantics");
    }
    context->IASetInputLayout(step2.Get());
    check(reader.readInstances(context,Snapshot::kOnFootHudA,args,out) && out.readBytes==128 &&
          out.recordIndices[0]==7003 && out.recordIndices[1]==7003 && out.recordIndices[63]==7034,
          "narrow step two packs only 32 distinct semantic slices for 64 instances");
    D3D11_INPUT_ELEMENT_DESC appendedDesc[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,5,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"INSTANCEANDMODELDATAINDEX",0,DXGI_FORMAT_R32G32_UINT,5,D3D11_APPEND_ALIGNED_ELEMENT,D3D11_INPUT_PER_INSTANCE_DATA,1}};
    ComPtr<ID3D11InputLayout> appended;
    if(hr(device->CreateInputLayout(appendedDesc,2,code->GetBufferPointer(),code->GetBufferSize(),&appended),"create appended semantic layout")) {
        Snapshot::rememberLayout(appended.Get(),appendedDesc,2,Snapshot::kHolo);
        context->IASetInputLayout(appended.Get());bindingOffset=0;
        context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
        check(reader.readInstances(context,Snapshot::kHolo,args,out) && out.recordIndices.front()==7003 &&
              out.recordIndices.back()==7066 && out.offsets[1]==12 && out.readBytes==256 && !out.element(0,0,0,12),
              "narrow APPEND resolves preceding same-slot layout without reading its semantic");
    }
    bindingOffset=8;context->IASetVertexBuffers(5,1,&raw,&recordStride,&bindingOffset);
    context->IASetInputLayout(step2.Get());
    args.instances=65;check(!reader.readInstances(context,Snapshot::kHolo,args,out),"narrow mode retains 64-instance bound");
    args.instances=64;args.count=0;check(!reader.readInstances(context,Snapshot::kHolo,args,out),"narrow mode requires nonzero count");args.count=UINT32_MAX;
    context->IASetInputLayout(wrongFormat.Get());check(!reader.readInstances(context,Snapshot::kHolo,args,out),"narrow mode refuses wrong record format");
    context->IASetInputLayout(perVertex.Get());check(!reader.readInstances(context,Snapshot::kHolo,args,out),"narrow mode refuses per-vertex record input");
    context->IASetInputLayout(ordinary.Get());
    offsets.startInstance=67;check(!reader.readInstances(context,Snapshot::kHolo,args,out),"narrow mode validates last selected record range");offsets.startInstance=3;
    raw=vb.Get();bindingOffset=0;
    context->IASetVertexBuffers(3,1,&raw,&vertexStride,&bindingOffset);
    context->IASetInputLayout(radar.Get());args.instances=4;
    check(reader.readInstances(context,edvr::kHoloContactE,args,out) && out.vs94DenominatorConstantPerPrimitive &&
          out.vertices.empty() && out.recordIndices.empty() && out.readBytes==24 && out.element(0,0,3,12),
          "large VS94 draw proves per-instance POSITION0 range with no IB or vertex geometry");
    context->IASetInputLayout(radarVertex.Get());check(!reader.readInstances(context,edvr::kHoloContactE,args,out),"narrow VS94 rejects per-vertex position");
    context->IASetInputLayout(radarZero.Get());check(!reader.readInstances(context,edvr::kHoloContactE,args,out),"narrow VS94 rejects zero step");
    context->IASetInputLayout(radar.Get());offsets.startInstance=15;
    check(!reader.readInstances(context,edvr::kHoloContactE,args,out),"narrow VS94 validates entire position instance range");
    check(!reader.readInstances(context,Snapshot::kHud,args,out),"B779 has no narrow pool or VS94 evidence request");

    const char* wShader="float4 main(float4 p:POSITION):SV_Position{return p;}";
    ComPtr<ID3DBlob> wCode;
    if(!hr(D3DCompile(wShader,std::strlen(wShader),"unit POSITION.w",nullptr,nullptr,"main","vs_5_0",0,0,&wCode,&error),
           "compile unit POSITION.w signature"))return;
    auto wLayout=[&](DXGI_FORMAT format,D3D11_INPUT_CLASSIFICATION cls=D3D11_INPUT_PER_VERTEX_DATA,UINT step=0) {
        D3D11_INPUT_ELEMENT_DESC desc{"POSITION",0,format,2,4,cls,step};ComPtr<ID3D11InputLayout> result;
        if(hr(device->CreateInputLayout(&desc,1,wCode->GetBufferPointer(),wCode->GetBufferSize(),&result),"unit W CreateInputLayout"))
            Snapshot::rememberLayout(result.Get(),&desc,1,Snapshot::kHud);
        return result;
    };
    struct WVertex {float prefix,p[4],suffix;};
    std::vector<WVertex> wVertices(1028);
    for(auto& v:wVertices)v.p[3]=1.f;
    wVertices[0].p[3]=.5f; // outside the draw's [2,884) window
    auto wBuffer=buffer(wVertices.data(),UINT(wVertices.size()*sizeof(WVertex)),D3D11_BIND_VERTEX_BUFFER);
    UINT wStride=sizeof(WVertex),wOffset=0;raw=wBuffer.Get();
    context->IASetVertexBuffers(2,1,&raw,&wStride,&wOffset);
    offsets={0,2,0};args={'D',882,1,&offsets};
    auto rgb=wLayout(DXGI_FORMAT_R32G32B32_FLOAT),rg=wLayout(DXGI_FORMAT_R32G32_FLOAT),rgba=wLayout(DXGI_FORMAT_R32G32B32A32_FLOAT);
    context->IASetInputLayout(rgb.Get());
    unsigned wShadowCalls=0;
    auto countWReads=+[](void* cookie,ID3D11Buffer*,uint32_t,uint32_t,void*) noexcept {++*static_cast<unsigned*>(cookie);return false;};
    input::Reader wReader(context,GetCurrentThreadId(),countWReads,&wShadowCalls);
    check(wReader.unitPositionW(context,args) && !wShadowCalls,"882 RGB vertices prove implicit W without reading GPU bytes");
    context->IASetInputLayout(rg.Get());
    check(wReader.unitPositionW(context,args) && !wShadowCalls,"RG position also has implicit unit W");
    context->IASetVertexBuffers(2,1,&absent,&wStride,&wOffset);
    check(!wReader.unitPositionW(context,args),"unbound implicit-W VB must refuse because IA returns all zeros");
    context->IASetVertexBuffers(2,1,&raw,&wStride,&wOffset);
    wOffset=UINT(wVertices.size()*sizeof(WVertex));context->IASetVertexBuffers(2,1,&raw,&wStride,&wOffset);
    check(!wReader.unitPositionW(context,args),"implicit-W binding offset beyond the VB refuses");
    wOffset=0;context->IASetVertexBuffers(2,1,&raw,&wStride,&wOffset);
    context->IASetInputLayout(rgba.Get());
    check(wReader.unitPositionW(context,args),"882 float4 vertices with explicit W=1 qualify without 256-vertex cap");
    stageFault(wReader,[&]{return wReader.unitPositionW(context,args);});
    wVertices[883].p[3]=2.f;context->UpdateSubresource(wBuffer.Get(),0,nullptr,wVertices.data(),0,0);
    check(!wReader.unitPositionW(context,args),"nonunit W in the last draw-used vertex refuses");
    wVertices[883].p[3]=1.f;context->UpdateSubresource(wBuffer.Get(),0,nullptr,wVertices.data(),0,0);
    check(wReader.unitPositionW(context,args),"writable W mutation is reread and unused nonunit W is ignored");
    args.kind='N';args.instances=3;offsets.startInstance=55;
    check(wReader.unitPositionW(context,args),"per-vertex W proof handles instanced draws without scanning repeated vertices");
    std::vector<uint16_t> wIndices16(884,0);
    std::vector<uint32_t> wIndices32(884,0);
    for(unsigned i=0;i<882;++i){wIndices16[i+2]=uint16_t(i+4);wIndices32[i+2]=885-i;}
    auto wIb16=buffer(wIndices16.data(),UINT(wIndices16.size()*2),D3D11_BIND_INDEX_BUFFER);
    auto wIb32=buffer(wIndices32.data(),UINT(wIndices32.size()*4),D3D11_BIND_INDEX_BUFFER);
    args.kind='X';offsets={1,-2,55};context->IASetIndexBuffer(wIb16.Get(),DXGI_FORMAT_R16_UINT,2);
    check(wReader.unitPositionW(context,args),"882 R16 indexed W values use IB offset, start and signed base");
    args.kind='I';args.instances=1;context->IASetIndexBuffer(wIb32.Get(),DXGI_FORMAT_R32_UINT,4);
    check(wReader.unitPositionW(context,args),"882 reordered R32 indices use only referenced W values");
    offsets.base=-5;context->IASetIndexBuffer(wIb16.Get(),DXGI_FORMAT_R16_UINT,2);
    check(!wReader.unitPositionW(context,args),"negative resulting vertex cannot certify explicit W");offsets.base=-2;
    offsets.start=UINT32_MAX;check(!wReader.unitPositionW(context,args),"overflowing W index window refuses");offsets.start=1;
    context->IASetIndexBuffer(nullptr,DXGI_FORMAT_R16_UINT,0);
    check(!wReader.unitPositionW(context,args),"missing W index buffer refuses");
    context->IASetInputLayout(rgb.Get());
    check(!wReader.unitPositionW(context,args),"implicit W still requires an indexed draw's IB binding");

    // The draw window starts after both the binding offset and StartIndexLocation.
    // The cut separates two strips of four vertices each.
    const uint16_t strip16[]={0,0,4,5,6,7,UINT16_MAX,8,9,10,11};
    const uint32_t strip32[]={0,0,4,5,6,7,UINT32_MAX,8,9,10,11};
    context->IASetInputLayout(rgba.Get());
    auto stripCases=[&](const auto& indices,DXGI_FORMAT format,char kind,UINT instances,
                        const char* stripCase,const char* listCase) {
        const UINT width=sizeof(indices[0]);
        auto ib=buffer(indices,sizeof(indices),D3D11_BIND_INDEX_BUFFER);
        context->IASetIndexBuffer(ib.Get(),format,width);
        offsets={1,-2,3};
        args={kind,9,instances,&offsets};
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        check(wReader.unitPositionW(context,args),stripCase);
        wVertices[9].p[3]=2.f;
        context->UpdateSubresource(wBuffer.Get(),0,nullptr,wVertices.data(),0,0);
        check(!wReader.unitPositionW(context,args),"strip cut still checks W in the following strip");
        wVertices[9].p[3]=1.f;
        context->UpdateSubresource(wBuffer.Get(),0,nullptr,wVertices.data(),0,0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        check(!wReader.unitPositionW(context,args),listCase);
    };
    stripCases(strip16,DXGI_FORMAT_R16_UINT,'I',1,
        "R16 indexed triangle strip skips its cut for W proof",
        "R16 triangle list treats 0xffff as an index");
    stripCases(strip32,DXGI_FORMAT_R32_UINT,'X',2,
        "R32 indexed-instanced triangle strip skips its cut for W proof",
        "R32 triangle list treats 0xffffffff as an index");
    const uint32_t stripR32WithR16Cut[]={4,5,6,UINT16_MAX,7,8,9};
    auto r32WithR16Cut=buffer(stripR32WithR16Cut,sizeof(stripR32WithR16Cut),D3D11_BIND_INDEX_BUFFER);
    context->IASetIndexBuffer(r32WithR16Cut.Get(),DXGI_FORMAT_R32_UINT,0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    offsets={0,-2,0};
    args={'I',7,1,&offsets};
    check(!wReader.unitPositionW(context,args),"R32 triangle strip treats 0xffff as an index");

    context->IASetInputLayout(rgba.Get());args.kind='D';offsets={0,2,0};
    args.count=input::kMaxUnitPositionVertices+1;
    check(!wReader.unitPositionW(context,args),"explicit W keeps its dedicated 1024-vertex bound");args.count=882;
    auto wInstance=wLayout(DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_INPUT_PER_INSTANCE_DATA,2);
    context->IASetInputLayout(wInstance.Get());args={'X',882,4,&offsets};offsets={UINT32_MAX,INT32_MIN,3};
    check(wReader.unitPositionW(context,args),"per-instance W honors nonzero start and step two without unrelated IB reads");
    wVertices[4].p[3]=2.f;context->UpdateSubresource(wBuffer.Get(),0,nullptr,wVertices.data(),0,0);
    check(!wReader.unitPositionW(context,args),"nonunit W in second instance step group refuses");
    wVertices[4].p[3]=1.f;context->UpdateSubresource(wBuffer.Get(),0,nullptr,wVertices.data(),0,0);
    wOffset=sizeof(WVertex);context->IASetVertexBuffers(2,1,&raw,&wStride,&wOffset);
    check(wReader.unitPositionW(context,args),"per-instance W includes VB binding byte offset");
    bool foreignW=true;std::thread wThread([&]{foreignW=wReader.unitPositionW(context,args);});wThread.join();
    check(!foreignW && !wReader.unitPositionW(deferred.Get(),args),"unit W refuses wrong thread and deferred context");
    context->IASetInputLayout(nullptr);check(!wReader.unitPositionW(context,args),"unit W needs original layout evidence");
    context->ClearState();
}
