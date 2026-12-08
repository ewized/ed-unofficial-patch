#pragma once
#include "native_hud_projection.h"
#include "native_hud_constants.h"
#include "flat_compute_readback.h"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>
#include <cstring>

namespace edvr::native_hud_projection {
// Read-only immediate-context snapshot. GPU copies are queued at the original
// draw, then Map completes those copies before the values can qualify replay.
// No writable-buffer contents are reused on a later draw or source sequence.
class Reader {
    template<class T>using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11Buffer> staging_;
    uint64_t gpuReads_=0;
    struct Binding {
        Ptr<ID3D11Buffer> buffer;
        UINT first=0,count=0,bytes=0;
    };
    static bool binding(ID3D11DeviceContext* context,ID3D11DeviceContext1* context1,
                        UINT slot,Binding& out) {
        if(context1)context1->VSGetConstantBuffers1(slot,1,&out.buffer,&out.first,&out.count);
        else context->VSGetConstantBuffers(slot,1,&out.buffer);
        if(!out.buffer)return false;
        D3D11_BUFFER_DESC desc{};out.buffer->GetDesc(&desc);out.bytes=desc.ByteWidth;
        if(!(desc.BindFlags&D3D11_BIND_CONSTANT_BUFFER) || out.bytes%16 || out.first>=out.bytes/16)return false;
        if(!context1)out.count=out.bytes/16;
        return out.count!=0;
    }
    static bool range(const Binding& source,UINT row,UINT rows) noexcept {
        return row<=source.count && rows<=source.count-row &&
            uint64_t(source.first)+row+rows<=source.bytes/16;
    }
    static void copy(ID3D11DeviceContext* context,ID3D11Buffer* destination,UINT offset,
                     const Binding& source,UINT row,UINT rows) {
        D3D11_BOX box{};box.left=(source.first+row)*16;box.right=box.left+rows*16;
        box.bottom=box.back=1;
        context->CopySubresourceRegion(destination,0,offset,0,0,source.buffer.Get(),0,&box);
    }
public:
    struct Snapshot {
        Scene scene;
        float draw[16]{};
        float rebase[4]{}; // original CB1[275], when requested
        float scenePosition[4]{}; // original CB1[241], captured with rebase
        bool hasRebase=false;
        // Exact COM objects/ranges remain retained through qualification.
        Ptr<ID3D11Buffer> sceneBuffer,drawBuffer;
        UINT sceneFirst=0,sceneCount=0,drawFirst=0,drawCount=0;
        bool cpuMirror=false;
    };
    void reset() noexcept {staging_.Reset();device_.Reset();}
    uint64_t gpuReads() const noexcept {return gpuReads_;}
    // includeRebase captures both origin candidates, rows 241 and 275, in the
    // same bound CB1 snapshot. Missing ranges leave every output unchanged.
    bool read(ID3D11DeviceContext* context,UINT drawSlot,UINT drawRow,Snapshot& out,bool includeRebase=false) {
        if(!context || context->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE || drawSlot>=14)return false;
        Ptr<ID3D11DeviceContext1> context1;
        const HRESULT qi=context->QueryInterface(IID_PPV_ARGS(&context1));
        if(FAILED(qi) && qi!=E_NOINTERFACE)return false;
        Binding scene,draw;
        if(!binding(context,context1.Get(),1,scene) || !binding(context,context1.Get(),drawSlot,draw) ||
           !range(scene,233,3) || !range(scene,270,4) || !range(draw,drawRow,4) ||
           (includeRebase && (!range(scene,241,1) || !range(scene,275,1))))return false;
        Snapshot candidate;candidate.hasRebase=includeRebase;
        const native_hud_constants::Range ranges[]={
            {scene.buffer.Get(),(scene.first+233)*16,sizeof(candidate.scene.view),candidate.scene.view},
            {scene.buffer.Get(),(scene.first+270)*16,sizeof(candidate.scene.clip),candidate.scene.clip},
            {draw.buffer.Get(),(draw.first+drawRow)*16,sizeof(candidate.draw),candidate.draw},
            {scene.buffer.Get(),(scene.first+275)*16,sizeof(candidate.rebase),candidate.rebase},
            {scene.buffer.Get(),(scene.first+241)*16,sizeof(candidate.scenePosition),candidate.scenePosition}};
        if(native_hud_constants::copyRanges(context,ranges,includeRebase?5:3)){
            candidate.sceneBuffer=scene.buffer;candidate.drawBuffer=draw.buffer;
            candidate.sceneFirst=scene.first;candidate.sceneCount=scene.count;
            candidate.drawFirst=draw.first;candidate.drawCount=draw.count;candidate.cpuMirror=true;
            out=std::move(candidate);return true;
        }
        Ptr<ID3D11Device> device;context->GetDevice(&device);
        if(!device)return false;
        if(device_!=device){reset();device_=device;}
        if(!staging_){
            D3D11_BUFFER_DESC desc{};desc.ByteWidth=sizeof(Scene)+sizeof(out.draw)+sizeof(out.rebase)+sizeof(out.scenePosition);
            desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(device_->CreateBuffer(&desc,nullptr,&staging_)))return false;
        }
        {
            FlatComputeInternalScope internal;
            copy(context,staging_.Get(),0,scene,233,3);
            copy(context,staging_.Get(),sizeof(candidate.scene.view),scene,270,4);
            copy(context,staging_.Get(),sizeof(Scene),draw,drawRow,4);
            if(includeRebase)copy(context,staging_.Get(),sizeof(Scene)+sizeof(candidate.draw),scene,275,1);
            if(includeRebase)copy(context,staging_.Get(),sizeof(Scene)+sizeof(candidate.draw)+sizeof(candidate.rebase),scene,241,1);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if(FAILED(context->Map(staging_.Get(),0,D3D11_MAP_READ,0,&mapped)))return false;
            if(!mapped.pData){context->Unmap(staging_.Get(),0);return false;}
            std::memcpy(&candidate.scene,mapped.pData,sizeof(candidate.scene));
            std::memcpy(candidate.draw,static_cast<const unsigned char*>(mapped.pData)+sizeof(Scene),sizeof(candidate.draw));
            if(includeRebase)std::memcpy(candidate.rebase,
                static_cast<const unsigned char*>(mapped.pData)+sizeof(Scene)+sizeof(candidate.draw),sizeof(candidate.rebase));
            if(includeRebase)std::memcpy(candidate.scenePosition,
                static_cast<const unsigned char*>(mapped.pData)+sizeof(Scene)+sizeof(candidate.draw)+sizeof(candidate.rebase),
                sizeof(candidate.scenePosition));
            context->Unmap(staging_.Get(),0);
            ++gpuReads_;
        }
        candidate.sceneBuffer=scene.buffer;candidate.drawBuffer=draw.buffer;
        candidate.sceneFirst=scene.first;candidate.sceneCount=scene.count;
        candidate.drawFirst=draw.first;candidate.drawCount=draw.count;
        out=std::move(candidate);return true;
    }
};
} // namespace edvr::native_hud_projection
