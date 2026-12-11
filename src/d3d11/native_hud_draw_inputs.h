#pragma once
// Synchronous evidence from the original IA bindings. This proves input bytes,
// not object ownership, attachment, metric units or a connected HUD provider.
#include "eye_draw_snapshot.h"
#include "holo_families.h"
#include "holo_material.h"
#include "draw_census.h"
#include "ui_layer.h"
#include "../common/guard.h"
#include <array>

namespace edvr { namespace native_hud_inputs {
using Microsoft::WRL::ComPtr;
constexpr uint32_t kMaxBytes=4096,kMaxVertices=256,kMaxInstances=64,kCacheEntries=16;
// Explicit POSITION.w proof has its own bounded budget: 1024 R32 indices and
// 1024 W words. Other readers retain their original 4 KiB / 256-vertex bounds.
constexpr uint32_t kMaxUnitPositionVertices=1024,kMaxUnitPositionBytes=8192;
enum class Refusal { None,Arguments,Thread,Context,Shader,Layout,Format,Binding,Bounds,Budget,Read,RecordInput };

// Only uncompressed IA formats with known byte widths are admitted. The reader
// preserves raw values; conversion of packed/normalized geometry is the caller's job.
inline uint32_t formatBytes(uint32_t f) noexcept {
    switch(static_cast<DXGI_FORMAT>(f)) {
    case DXGI_FORMAT_R32G32B32A32_FLOAT:case DXGI_FORMAT_R32G32B32A32_UINT:case DXGI_FORMAT_R32G32B32A32_SINT:return 16;
    case DXGI_FORMAT_R32G32B32_FLOAT:case DXGI_FORMAT_R32G32B32_UINT:case DXGI_FORMAT_R32G32B32_SINT:return 12;
    case DXGI_FORMAT_R32G32_FLOAT:case DXGI_FORMAT_R32G32_UINT:case DXGI_FORMAT_R32G32_SINT:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:case DXGI_FORMAT_R16G16B16A16_UNORM:case DXGI_FORMAT_R16G16B16A16_SNORM:
    case DXGI_FORMAT_R16G16B16A16_UINT:case DXGI_FORMAT_R16G16B16A16_SINT:return 8;
    case DXGI_FORMAT_R32_FLOAT:case DXGI_FORMAT_R32_UINT:case DXGI_FORMAT_R32_SINT:
    case DXGI_FORMAT_R16G16_FLOAT:case DXGI_FORMAT_R16G16_UNORM:case DXGI_FORMAT_R16G16_SNORM:
    case DXGI_FORMAT_R16G16_UINT:case DXGI_FORMAT_R16G16_SINT:
    case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_SNORM:
    case DXGI_FORMAT_R8G8B8A8_UINT:case DXGI_FORMAT_R8G8B8A8_SINT:
    case DXGI_FORMAT_R10G10B10A2_UNORM:case DXGI_FORMAT_R10G10B10A2_UINT:case DXGI_FORMAT_R11G11B10_FLOAT:return 4;
    case DXGI_FORMAT_R16_FLOAT:case DXGI_FORMAT_R16_UNORM:case DXGI_FORMAT_R16_SNORM:
    case DXGI_FORMAT_R16_UINT:case DXGI_FORMAT_R16_SINT:case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R8G8_SNORM:case DXGI_FORMAT_R8G8_UINT:case DXGI_FORMAT_R8G8_SINT:return 2;
    case DXGI_FORMAT_R8_UNORM:case DXGI_FORMAT_R8_SNORM:case DXGI_FORMAT_R8_UINT:case DXGI_FORMAT_R8_SINT:return 1;
    default:return 0;
    }
}
inline uint32_t formatAlignment(uint32_t f) noexcept {
    if(f>=DXGI_FORMAT_R16G16B16A16_FLOAT && f<=DXGI_FORMAT_R16G16B16A16_SINT)return 2;
    if(f>=DXGI_FORMAT_R16G16_FLOAT && f<=DXGI_FORMAT_R16G16_SINT)return 2;
    if(f>=DXGI_FORMAT_R16_FLOAT && f<=DXGI_FORMAT_R16_SINT)return 2;
    if((f>=DXGI_FORMAT_R8G8B8A8_UNORM && f<=DXGI_FORMAT_R8G8B8A8_SINT) ||
       (f>=DXGI_FORMAT_R8G8_UNORM && f<=DXGI_FORMAT_R8G8_SINT) ||
       (f>=DXGI_FORMAT_R8_UNORM && f<=DXGI_FORMAT_R8_SINT))return 1;
    return 4;
}
struct Stream {
    uint32_t stride=0,bindingOffset=0,firstByte=0;
    uint32_t packedElementBytes=0; // narrow reads store only the selected semantic
    std::vector<uint8_t> bytes;
};
struct Evidence {
    EyeDrawSnapshot::Layout layout[32]{}; // original metadata, including APPEND markers
    uint32_t offsets[32]{},layoutCount=0,instances=0,startInstance=0,readBytes=0;
    uint32_t instanceInput=UINT32_MAX; // narrow mode; every other semantic remains unavailable
    std::array<Stream,32> streams;
    std::vector<uint32_t> vertices,recordIndices;
    bool vs94DenominatorConstantPerPrimitive=false;
    Refusal refusal=Refusal::None;

    int find(const char* semantic,uint32_t index=0) const noexcept {
        if(!semantic)return -1;
        for(uint32_t i=0;i<layoutCount;++i)
            if(layout[i].index==index && _stricmp(layout[i].semantic,semantic)==0)return static_cast<int>(i);
        return -1;
    }
    // Ordinals refer to this draw, not buffer indices. Returned bytes are owned
    // by this evidence and remain valid until it is cleared or replaced.
    const uint8_t* element(uint32_t input,uint32_t vertex,uint32_t instance,uint32_t bytes) const noexcept {
        if(input>=layoutCount || instance>=instances || !bytes ||
           bytes>formatBytes(layout[input].format))return nullptr;
        if(instanceInput!=UINT32_MAX && input!=instanceInput)return nullptr;
        const auto& e=layout[input];
        if(e.classification==D3D11_INPUT_PER_VERTEX_DATA ? vertex>=vertices.size() : vertex!=0 && vertex>=vertices.size())return nullptr;
        if(e.slot>=streams.size())return nullptr;
        const auto& s=streams[e.slot];
        // D3D11 functional spec 8.4.1: start at StartInstanceLocation, then
        // advance after each step-rate group (the start is not divided by step).
        const uint64_t index=e.classification==D3D11_INPUT_PER_INSTANCE_DATA?
            uint64_t(startInstance)+(e.step?instance/e.step:0):vertices[vertex];
        if(s.packedElementBytes) {
            const uint64_t at=(index-startInstance)*s.packedElementBytes;
            if(bytes>s.packedElementBytes || at>s.bytes.size() || bytes>s.bytes.size()-at)return nullptr;
            return s.bytes.data()+static_cast<size_t>(at);
        }
        const uint64_t at=uint64_t(s.bindingOffset)+index*s.stride+offsets[input];
        if(at<s.firstByte || at-s.firstByte>s.bytes.size() || bytes>s.bytes.size()-(at-s.firstByte))return nullptr;
        return s.bytes.data()+static_cast<size_t>(at-s.firstByte);
    }
};

// Optional existing CPU-shadow owner. True attests that every requested byte
// belongs to this exact buffer's current content on the owner thread; partial,
// stale or unsupported ranges return false. No second CPU shadow is created.
using ShadowRead=bool (*)(void*,ID3D11Buffer*,uint32_t,uint32_t,void*) noexcept;
class Reader {
    struct Cache {
        ComPtr<ID3D11Buffer> buffer;
        uint32_t first=0,stride=0,width=0;
        std::vector<uint8_t> bytes;
    };
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11Device> device_;
    DWORD thread_=0;
    ShadowRead shadow_=nullptr;void* shadowCookie_=nullptr;
    std::array<Cache,kCacheEntries> cache_;
    uint32_t nextCache_=0;

    struct ReadSlice {UINT source, destination;};
    // The immediate context can fault even after Map succeeds. Keep the
    // staging owner outside SEH and explicitly unwind the map and hook flag.
    bool readStaged(ID3D11Buffer* buffer,ID3D11Buffer* stage,const ReadSlice* slices,
                    size_t count,UINT width,uint8_t* target) {
        const bool wasWorldInternal=g_vrWorldInternal,wasComputeInternal=g_flatComputeInternal;
        bool mapped=false,ready=false;
        __try {
            g_vrWorldInternal=true;
            g_flatComputeInternal=true;
            for(size_t i=0;i<count;++i) {
                const auto& slice=slices[i];
                const D3D11_BOX box{slice.source,0,0,slice.source+width,1,1};
                context_->CopySubresourceRegion(stage,0,slice.destination,0,0,buffer,0,&box);
            }
            D3D11_MAPPED_SUBRESOURCE view{};
            if(FAILED(context_->Map(stage,0,D3D11_MAP_READ,0,&view)))__leave;
            mapped=true;
#ifdef EDVR_NATIVE_HUD_PHASE_TEST
            if(afterMapForTest)afterMapForTest();
#endif
            if(!view.pData)__leave;
            for(size_t i=0;i<count;++i) {
                const UINT offset=slices[i].destination;
                std::memcpy(target+offset,static_cast<const uint8_t*>(view.pData)+offset,width);
            }
            ready=true;
        } __finally {
            __try {
                if(mapped) {
                    context_->Unmap(stage,0);
#ifdef EDVR_NATIVE_HUD_PHASE_TEST
                    if(afterUnmapForTest)afterUnmapForTest();
#endif
                }
            } __finally {
                g_flatComputeInternal=wasComputeInternal;
                g_vrWorldInternal=wasWorldInternal;
            }
        }
        return ready;
    }

    bool sameDevice(ID3D11DeviceChild* child) const noexcept {
        ComPtr<ID3D11Device> device;if(child)child->GetDevice(&device);
        return device && device.Get()==device_.Get();
    }
    bool cachedBytes(ID3D11Buffer* buffer,uint32_t at,uint32_t count,void* target) const noexcept {
        for(const auto& cached:cache_) {
            if(cached.buffer.Get()!=buffer || at<cached.first)continue;
            const uint64_t delta=at-cached.first;
            const uint64_t packed=cached.stride?(delta/cached.stride)*cached.width+delta%cached.stride:delta;
            if(cached.stride && (delta%cached.stride>=cached.width || count>cached.width-delta%cached.stride))continue;
            if(packed>cached.bytes.size() || count>cached.bytes.size()-packed)continue;
            std::memcpy(target,cached.bytes.data()+size_t(packed),count);return true;
        }
        return false;
    }
    // Gather at most 64 semantic slices into one staging allocation and one
    // Map. Full geometry uses one contiguous slice. Stride gaps are never
    // copied in narrow mode, even when the instance stream has large records.
    bool bytes(ID3D11Buffer* buffer,uint64_t first,uint64_t count,UINT bind,
               Evidence& out,std::vector<uint8_t>& result,uint32_t stride=0,uint32_t elements=1) {
        if(!buffer || !sameDevice(buffer)){out.refusal=Refusal::Binding;return false;}
        D3D11_BUFFER_DESC d{};buffer->GetDesc(&d);
        if(!(d.BindFlags&bind)){out.refusal=Refusal::Binding;return false;}
        if(!count || !elements || elements>kMaxInstances || first>d.ByteWidth ||
           uint64_t(elements-1)*stride>d.ByteWidth-first || count>d.ByteWidth-first-uint64_t(elements-1)*stride) {
            out.refusal=Refusal::Bounds;return false;
        }
        const uint64_t total=count*elements;
        if(total>kMaxBytes-out.readBytes){out.refusal=Refusal::Budget;return false;}
        out.readBytes+=static_cast<uint32_t>(total);result.resize(static_cast<size_t>(total));
        ReadSlice slices[kMaxInstances];
        size_t sliceCount=0;
        for(uint32_t i=0;i<elements;++i) {
            const auto at=static_cast<uint32_t>(first+uint64_t(i)*stride);
            auto* target=result.data()+size_t(i)*size_t(count);
            if(shadow_ && shadow_(shadowCookie_,buffer,at,static_cast<uint32_t>(count),target))continue;
            const bool found=d.Usage==D3D11_USAGE_IMMUTABLE && cachedBytes(buffer,at,static_cast<uint32_t>(count),target);
            if(!found)slices[sliceCount++]={at,static_cast<UINT>(i*count)};
        }
        if(!sliceCount)return true;
        D3D11_BUFFER_DESC stageDesc{};stageDesc.ByteWidth=static_cast<UINT>(total);
        stageDesc.Usage=D3D11_USAGE_STAGING;stageDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> stage;
        if(FAILED(device_->CreateBuffer(&stageDesc,nullptr,&stage))){out.refusal=Refusal::Read;return false;}
        // Map synchronizes this bounded copy with the current immediate draw.
        bool read=false;
        if(!guarded("nativeHudInputs.readStaged",[&]{
            read=readStaged(buffer,stage.Get(),slices,sliceCount,static_cast<UINT>(count),result.data());
        }) || !read){out.refusal=Refusal::Read;return false;}
        // Writable buffers are never retained: next draw must see fresh bytes.
        if(d.Usage==D3D11_USAGE_IMMUTABLE) {
            auto& cached=cache_[nextCache_++%kCacheEntries];cached.buffer=buffer;
            cached.first=static_cast<uint32_t>(first);cached.stride=elements>1?stride:0;
            cached.width=static_cast<uint32_t>(count);cached.bytes=result;
        }
        return true;
    }
    // W addresses can be sparse/nonmonotonic in an indexed draw. Copy only
    // distinct W words into one staging buffer, then synchronize once.
    bool unitWords(ID3D11Buffer* buffer,std::vector<uint32_t>& addresses) {
        if(!buffer || !sameDevice(buffer) || addresses.empty() || addresses.size()>kMaxUnitPositionVertices)return false;
        D3D11_BUFFER_DESC desc{};buffer->GetDesc(&desc);
        if(!(desc.BindFlags&D3D11_BIND_VERTEX_BUFFER))return false;
        std::sort(addresses.begin(),addresses.end());
        addresses.erase(std::unique(addresses.begin(),addresses.end()),addresses.end());
        for(uint32_t at:addresses)if(at>desc.ByteWidth || desc.ByteWidth-at<4)return false;
        std::vector<uint32_t> words(addresses.size());
        std::vector<ReadSlice> slices;
        slices.reserve(addresses.size());
        for(size_t i=0;i<addresses.size();++i) {
            const bool copied=(shadow_ && shadow_(shadowCookie_,buffer,addresses[i],4,&words[i])) ||
                (desc.Usage==D3D11_USAGE_IMMUTABLE && cachedBytes(buffer,addresses[i],4,&words[i]));
            if(!copied)slices.push_back({addresses[i],static_cast<UINT>(i*4)});
        }
        if(!slices.empty()) {
            D3D11_BUFFER_DESC d{};d.ByteWidth=static_cast<UINT>(words.size()*4);
            d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Buffer> staging;if(FAILED(device_->CreateBuffer(&d,nullptr,&staging)))return false;
            bool read=false;
            if(!guarded("nativeHudInputs.readStaged",[&]{
                read=readStaged(buffer,staging.Get(),slices.data(),slices.size(),4,
                                reinterpret_cast<uint8_t*>(words.data()));
            }) || !read)return false;
            // Reuse the immutable cache when this set forms one strided range.
            const uint32_t stride=addresses.size()>1?addresses[1]-addresses[0]:0;
            bool regular=true;
            for(size_t i=1;i<addresses.size();++i)if(addresses[i]-addresses[i-1]!=stride)regular=false;
            if(desc.Usage==D3D11_USAGE_IMMUTABLE && regular) {
                auto& cache=cache_[nextCache_++%kCacheEntries];cache.buffer=buffer;cache.first=addresses[0];cache.stride=stride;cache.width=4;
                const auto* raw=reinterpret_cast<const uint8_t*>(words.data());cache.bytes.assign(raw,raw+words.size()*4);
            }
        }
        return std::all_of(words.begin(),words.end(),[](uint32_t word){return word==0x3f800000u;});
    }
    bool unitPositionWImpl(const UiLayerNativeHudDrawArguments& args) {
        if(!args.valid() || args.instances>kMaxInstances)return false;
        ComPtr<ID3D11InputLayout> layout;context_->IAGetInputLayout(&layout);
        Evidence input;
        if(!sameDevice(layout.Get()) || !EyeDrawSnapshot::readLayout(layout.Get(),input.layout,input.layoutCount))return false;
        const int position=input.find("POSITION");if(position<0)return false;
        const auto& e=input.layout[position];
        if(e.slot>=32 || (e.classification!=D3D11_INPUT_PER_VERTEX_DATA && e.classification!=D3D11_INPUT_PER_INSTANCE_DATA) ||
           (e.classification==D3D11_INPUT_PER_VERTEX_DATA && e.step))return false;
        const bool implicit=e.format==DXGI_FORMAT_R32G32_FLOAT || e.format==DXGI_FORMAT_R32G32B32_FLOAT;
        if(!implicit && e.format!=DXGI_FORMAT_R32G32B32A32_FLOAT)return false;
        uint32_t end=0,positionOffset=0;
        for(uint32_t i=0;i<input.layoutCount;++i) {
            const auto& item=input.layout[i];
            if(i!=static_cast<uint32_t>(position) && item.index==0 && _stricmp(item.semantic,"POSITION")==0)return false;
            if(item.slot!=e.slot)continue;
            const uint32_t width=formatBytes(item.format),align=formatAlignment(item.format);
            if(!width || item.classification!=e.classification || item.step!=e.step)return false;
            const uint64_t offset=item.offset==D3D11_APPEND_ALIGNED_ELEMENT?(uint64_t(end)+align-1)/align*align:item.offset;
            if(offset%align || offset+width>UINT32_MAX)return false;
            end=static_cast<uint32_t>(offset+width);if(i==static_cast<uint32_t>(position))positionOffset=static_cast<uint32_t>(offset);
        }
        ComPtr<ID3D11Buffer> vb;UINT stride=0,binding=0;
        context_->IAGetVertexBuffers(e.slot,1,&vb,&stride,&binding);
        if(!vb || !sameDevice(vb.Get()) || !stride || stride%4 || binding%4 ||
           uint64_t(positionOffset)+formatBytes(e.format)>stride)return false;
        D3D11_BUFFER_DESC vbDesc{};vb->GetDesc(&vbDesc);
        const uint64_t firstByte=uint64_t(binding)+positionOffset;
        if(!(vbDesc.BindFlags&D3D11_BIND_VERTEX_BUFFER) || firstByte>vbDesc.ByteWidth ||
           formatBytes(e.format)>vbDesc.ByteWidth-firstByte)return false;
        const bool instanced=args.kind=='N' || args.kind=='X';
        const bool indexed=args.kind=='I' || args.kind=='X';
        // D3D11 spec 19.1.3.3 supplies missing A/W=1.0f, including bound
        // out-of-range data (8.19.2). An unbound VB instead returns all zeros
        // (8.20), so the actual binding above is essential to this proof.
        if(implicit) {
            if(e.classification==D3D11_INPUT_PER_INSTANCE_DATA || !indexed) {
                const uint64_t first=e.classification==D3D11_INPUT_PER_INSTANCE_DATA?
                    (instanced?args.offsets->startInstance:0):static_cast<uint32_t>(args.offsets->base);
                const uint64_t last=first+(e.classification==D3D11_INPUT_PER_INSTANCE_DATA?
                    (e.step?(args.instances-1)/e.step:0):args.count-1);
                if(last>UINT32_MAX || last*stride>vbDesc.ByteWidth-firstByte ||
                   formatBytes(e.format)>vbDesc.ByteWidth-firstByte-last*stride)return false;
            } else {
                ComPtr<ID3D11Buffer> ib;DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;UINT offset=0;
                context_->IAGetIndexBuffer(&ib,&format,&offset);
                const uint32_t width=format==DXGI_FORMAT_R16_UINT?2:format==DXGI_FORMAT_R32_UINT?4:0;
                if(!ib || !sameDevice(ib.Get()) || !width || offset%width)return false;
                D3D11_BUFFER_DESC desc{};ib->GetDesc(&desc);
                const uint64_t first=uint64_t(offset)+uint64_t(args.offsets->start)*width;
                if(!(desc.BindFlags&D3D11_BIND_INDEX_BUFFER) || first>desc.ByteWidth ||
                   uint64_t(args.count)*width>desc.ByteWidth-first)return false;
            }
            return true;
        }
        std::vector<uint32_t> indices;
        if(e.classification==D3D11_INPUT_PER_INSTANCE_DATA) {
            const uint64_t first=instanced?args.offsets->startInstance:0;
            for(uint32_t i=0;i<args.instances;++i) {
                const uint64_t index=first+(e.step?i/e.step:0);if(index>UINT32_MAX)return false;
                indices.push_back(static_cast<uint32_t>(index));
            }
        } else {
            if(args.count>kMaxUnitPositionVertices)return false;
            if(indexed) {
                ComPtr<ID3D11Buffer> ib;DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;UINT offset=0;
                context_->IAGetIndexBuffer(&ib,&format,&offset);
                const uint32_t width=format==DXGI_FORMAT_R16_UINT?2:format==DXGI_FORMAT_R32_UINT?4:0;
                if(!width || offset%width)return false;
                std::vector<uint8_t> raw;
                if(!bytes(ib.Get(),uint64_t(offset)+uint64_t(args.offsets->start)*width,
                          uint64_t(args.count)*width,D3D11_BIND_INDEX_BUFFER,input,raw))return false;
                D3D11_PRIMITIVE_TOPOLOGY topology{};
                context_->IAGetPrimitiveTopology(&topology);
                const uint32_t cut=format==DXGI_FORMAT_R16_UINT?D3D11_16BIT_INDEX_STRIP_CUT_VALUE:
                                                               D3D11_32BIT_INDEX_STRIP_CUT_VALUE;
                for(uint32_t i=0;i<args.count;++i) {
                    uint32_t value=0;std::memcpy(&value,raw.data()+size_t(i)*width,width);
                    // The IA cuts on the raw index before adding BaseVertexLocation.
                    // Skip it only in the W proof; the re-issue uses the original IB.
                    if(topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP && value==cut)continue;
                    const int64_t index=int64_t(value)+args.offsets->base;
                    if(index<0 || index>UINT32_MAX)return false;
                    indices.push_back(static_cast<uint32_t>(index));
                }
            } else {
                const uint64_t first=static_cast<uint32_t>(args.offsets->base);
                if(first+args.count-1>UINT32_MAX)return false;
                for(uint32_t i=0;i<args.count;++i)indices.push_back(static_cast<uint32_t>(first+i));
            }
        }
        if(uint64_t(input.readBytes)+indices.size()*4>kMaxUnitPositionBytes)return false;
        std::vector<uint32_t> addresses;addresses.reserve(indices.size());
        for(uint32_t index:indices) {
            const uint64_t at=uint64_t(binding)+uint64_t(index)*stride+positionOffset+12;
            if(at>UINT32_MAX-4)return false;addresses.push_back(static_cast<uint32_t>(at));
        }
        return unitWords(vb.Get(),addresses);
    }
    bool collect(uint64_t vs,const UiLayerNativeHudDrawArguments& args,Evidence& out,bool instanceOnly) {
        if(!args.valid() || (!instanceOnly && args.count>kMaxVertices) || args.instances>kMaxInstances) {
            out.refusal=Refusal::Arguments;return false;
        }
        const bool indexed=args.kind=='I' || args.kind=='X',instanced=args.kind=='N' || args.kind=='X';
        const bool record=vs==kHoloPanel || holoIsGuiFxOffVs(vs) || vs==kHoloNoShadowVs || vs==kHoloNoShadowVs334925 ||
                          vs==EyeDrawSnapshot::kOnFootHudA || vs==EyeDrawSnapshot::kOnFootHudB;
        if(!record && vs!=EyeDrawSnapshot::kHud && vs!=kHoloContactE){out.refusal=Refusal::Shader;return false;}
        if(instanceOnly && !record && vs!=kHoloContactE){out.refusal=Refusal::Shader;return false;}
        out.instances=args.instances;out.startInstance=instanced?args.offsets->startInstance:0;
        ComPtr<ID3D11InputLayout> layout;context_->IAGetInputLayout(&layout);
        if(!sameDevice(layout.Get()) || !EyeDrawSnapshot::readLayout(layout.Get(),out.layout,out.layoutCount)) {
            out.refusal=Refusal::Layout;return false;
        }
        const int recordInput=out.find("INSTANCEANDMODELDATAINDEX");
        if(record && (recordInput<0 || out.layout[recordInput].classification!=D3D11_INPUT_PER_INSTANCE_DATA ||
           !out.layout[recordInput].step || (out.layout[recordInput].format!=DXGI_FORMAT_R32_UINT &&
           out.layout[recordInput].format!=DXGI_FORMAT_R32G32_UINT &&
           out.layout[recordInput].format!=DXGI_FORMAT_R32G32B32_UINT &&
           out.layout[recordInput].format!=DXGI_FORMAT_R32G32B32A32_UINT))) {
            out.refusal=Refusal::RecordInput;return false;
        }
        const int position=out.find("POSITION");
        if(vs==kHoloContactE && (position<0 || out.layout[position].classification!=D3D11_INPUT_PER_INSTANCE_DATA ||
           !out.layout[position].step || (out.layout[position].format!=DXGI_FORMAT_R32G32B32_FLOAT &&
           out.layout[position].format!=DXGI_FORMAT_R32G32B32A32_FLOAT))) {
            out.refusal=Refusal::Layout;return false;
        }
        const int selectedInput=record?recordInput:position;
        const uint32_t selectedSlot=instanceOnly?out.layout[selectedInput].slot:UINT32_MAX;
        if(instanceOnly)out.instanceInput=static_cast<uint32_t>(selectedInput);
        if(!instanceOnly)out.vertices.resize(args.count);
        if(!instanceOnly && indexed) {
            ComPtr<ID3D11Buffer> index;DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;UINT offset=0;
            context_->IAGetIndexBuffer(&index,&format,&offset);
            const UINT width=format==DXGI_FORMAT_R16_UINT?2:format==DXGI_FORMAT_R32_UINT?4:0;
            if(!width || offset%width){out.refusal=Refusal::Format;return false;}
            std::vector<uint8_t> raw;
            if(!bytes(index.Get(),uint64_t(offset)+uint64_t(args.offsets->start)*width,
                      uint64_t(args.count)*width,D3D11_BIND_INDEX_BUFFER,out,raw))return false;
            for(uint32_t i=0;i<args.count;++i) {
                uint32_t value=0;std::memcpy(&value,raw.data()+size_t(i)*width,width);
                const int64_t vertex=int64_t(value)+args.offsets->base;
                if(vertex<0 || vertex>UINT32_MAX){out.refusal=Refusal::Bounds;return false;}
                out.vertices[i]=static_cast<uint32_t>(vertex);
            }
        } else if(!instanceOnly) {
            // DrawArgs stores the unsigned StartVertexLocation in its signed
            // base field; restore the bit pattern before widening arithmetic.
            const uint64_t first=static_cast<uint32_t>(args.offsets->base);
            if(first+args.count-1>UINT32_MAX){out.refusal=Refusal::Bounds;return false;}
            for(uint32_t i=0;i<args.count;++i)out.vertices[i]=static_cast<uint32_t>(first+i);
        }
        uint32_t ends[32]{},classes[32]{},steps[32]{};bool used[32]{};
        for(uint32_t i=0;i<out.layoutCount;++i) {
            const auto& e=out.layout[i];
            if(instanceOnly && e.slot!=selectedSlot)continue;
            const uint32_t width=formatBytes(e.format),alignment=formatAlignment(e.format);
            if(!width){out.refusal=Refusal::Format;return false;}
            if(e.slot>=32 || (e.classification!=D3D11_INPUT_PER_VERTEX_DATA && e.classification!=D3D11_INPUT_PER_INSTANCE_DATA) ||
               (e.classification==D3D11_INPUT_PER_VERTEX_DATA && e.step)) {out.refusal=Refusal::Layout;return false;}
            if(used[e.slot] && (classes[e.slot]!=e.classification || steps[e.slot]!=e.step)) {
                out.refusal=Refusal::Layout;return false;
            }
            for(uint32_t j=0;j<i;++j)if(out.layout[j].index==e.index && _stricmp(out.layout[j].semantic,e.semantic)==0) {
                out.refusal=Refusal::Layout;return false;
            }
            used[e.slot]=true;classes[e.slot]=e.classification;steps[e.slot]=e.step;
            const uint64_t offset=e.offset==D3D11_APPEND_ALIGNED_ELEMENT?
                (uint64_t(ends[e.slot])+alignment-1)/alignment*alignment:e.offset;
            if(offset%alignment || offset+width>UINT32_MAX){out.refusal=Refusal::Layout;return false;}
            out.offsets[i]=static_cast<uint32_t>(offset);ends[e.slot]=static_cast<uint32_t>(offset+width);
        }
        const auto limits=std::minmax_element(out.vertices.begin(),out.vertices.end());
        for(uint32_t slot=0;slot<32;++slot)if(used[slot]) {
            ComPtr<ID3D11Buffer> buffer;auto& s=out.streams[slot];
            context_->IAGetVertexBuffers(slot,1,&buffer,&s.stride,&s.bindingOffset);
            uint32_t begin=UINT32_MAX,end=0;
            for(uint32_t i=0;i<out.layoutCount;++i)if(out.layout[i].slot==slot &&
                (!instanceOnly || i==static_cast<uint32_t>(selectedInput))) {
                const auto format=out.layout[i].format;
                if(s.bindingOffset%formatAlignment(format) || s.stride%formatAlignment(format)) {
                    out.refusal=Refusal::Binding;return false;
                }
                begin=std::min(begin,out.offsets[i]);
                end=std::max(end,out.offsets[i]+(instanceOnly?(record?4:12):formatBytes(format)));
            }
            if(!s.stride || end>s.stride){out.refusal=Refusal::Binding;return false;}
            const bool perInstance=classes[slot]==D3D11_INPUT_PER_INSTANCE_DATA;
            const uint64_t first=perInstance?out.startInstance:*limits.first;
            const uint64_t last=perInstance?uint64_t(out.startInstance)+(steps[slot]?(args.instances-1)/steps[slot]:0):*limits.second;
            const uint64_t firstByte=uint64_t(s.bindingOffset)+first*s.stride+(instanceOnly?begin:0);
            const uint64_t lastByte=uint64_t(s.bindingOffset)+last*s.stride+end;
            if(last>UINT32_MAX || firstByte>UINT32_MAX){out.refusal=Refusal::Bounds;return false;}
            s.firstByte=static_cast<uint32_t>(firstByte);
            if(instanceOnly) {
                s.packedElementBytes=end-begin;
                if(!bytes(buffer.Get(),firstByte,s.packedElementBytes,D3D11_BIND_VERTEX_BUFFER,out,s.bytes,
                          s.stride,static_cast<uint32_t>(last-first+1)))return false;
            } else if(!bytes(buffer.Get(),firstByte,lastByte-firstByte,D3D11_BIND_VERTEX_BUFFER,out,s.bytes))return false;
        }
        if(record)for(uint32_t i=0;i<args.instances;++i) {
            const auto* raw=out.element(static_cast<uint32_t>(recordInput),0,i,sizeof(uint32_t));
            if(!raw){out.refusal=Refusal::RecordInput;return false;}
            uint32_t value=0;std::memcpy(&value,raw,sizeof(value));out.recordIndices.push_back(value);
        }
        out.vs94DenominatorConstantPerPrimitive=vs==kHoloContactE;return true;
    }
public:
#ifdef EDVR_NATIVE_HUD_PHASE_TEST
    void (*afterMapForTest)()=nullptr;
    void (*afterUnmapForTest)()=nullptr;
#endif
    // Construct on the owner thread with its established render-thread ID.
    // One reader per device owner; destroying it releases all retained buffers.
    Reader(ID3D11DeviceContext* context,DWORD ownerThread,ShadowRead shadow=nullptr,void* cookie=nullptr)
        :context_(context),thread_(ownerThread),shadow_(shadow),shadowCookie_(cookie) {
        if(context)context->GetDevice(&device_);
    }
    Reader(const Reader&)=delete;
    Reader& operator=(const Reader&)=delete;
    // Failure clears partial evidence. Calls from other contexts or threads
    // never touch D3D state or cached bytes. Only immediate draw-time use is valid.
    bool read(ID3D11DeviceContext* context,uint64_t vs,const UiLayerNativeHudDrawArguments& args,Evidence& out) noexcept {
        return readMode(context,vs,args,out,false);
    }
    // Pool families: only INSTANCEANDMODELDATAINDEX0.x is required. VS94:
    // only its per-instance POSITION0 binding window is required. The IB and
    // unrelated vertex streams are not read or bounded by the vertex count.
    // vertices stays empty; element(input,0,instance,bytes) accesses the selected
    // per-instance semantic. This is not evidence for any per-vertex geometry.
    bool readInstances(ID3D11DeviceContext* context,uint64_t vs,const UiLayerNativeHudDrawArguments& args,Evidence& out) noexcept {
        return readMode(context,vs,args,out,true);
    }
    // Certifies POSITION0.w == 1 for this draw. FLOAT2/FLOAT3 use the IA's
    // implicit 1 without any GPU read; FLOAT4 checks only the used W words.
    // Explicit per-vertex data is capped at 1024 vertices/indices (8 KiB total
    // index+W payload); per-instance data retains the 64-instance limit.
    bool unitPositionW(ID3D11DeviceContext* context,const UiLayerNativeHudDrawArguments& args) noexcept {
        if(!thread_ || GetCurrentThreadId()!=thread_ || !context || context!=context_.Get() ||
           !device_ || context->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
        try {return unitPositionWImpl(args);}catch(...) {return false;}
    }
private:
    bool readMode(ID3D11DeviceContext* context,uint64_t vs,const UiLayerNativeHudDrawArguments& args,Evidence& out,bool instanceOnly) noexcept {
        out=Evidence{};
        if(!thread_ || GetCurrentThreadId()!=thread_){out.refusal=Refusal::Thread;return false;}
        if(!context || context!=context_.Get() || !device_ || context->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) {
            out.refusal=Refusal::Context;return false;
        }
        Evidence candidate;
        try {
            if(collect(vs,args,candidate,instanceOnly)){out=std::move(candidate);return true;}
        } catch(...) {candidate.refusal=Refusal::Read;}
        out.refusal=candidate.refusal;return false;
    }
};
} } // namespace edvr::native_hud_inputs
