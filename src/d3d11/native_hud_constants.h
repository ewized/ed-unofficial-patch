#pragma once
// Original CPU constant-buffer bytes only. Reuse the projection shadow bank's
// publication/generation rules without enabling flat rendering or GPU reads.
#include "flat_projection_bindings.h"
#include "native_hud_phase_bridge.h"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>

namespace edvr::native_hud_constants {
using Microsoft::WRL::ComPtr;
constexpr uint32_t kBuffers=64,kMaxBytes=65536;
namespace detail {
struct Entry {
    ComPtr<ID3D11Buffer> buffer;
    uint64_t generation=0,touch=0;
    uint32_t width=0;
    int slot=-1;
    const void* mapped=nullptr;
    DWORD mapThread=0;
};
struct Store {
    FlatProjectionShadowBank<kBuffers,kMaxBytes> bank;
    std::array<Entry,kBuffers> entries;
    // Misses only suppress optional capture; they never certify bytes. A new
    // buffer creation removes its address so allocator reuse can be observed.
    std::array<ID3D11Resource*,128> misses{};
    uint32_t nextMiss=0;
    uint64_t clock=0;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    DWORD copyThread=0; // adopted by the first draw-time query, not CreateBuffer

    explicit Store(ID3D11Device* d):device(d) {if(d)d->GetImmediateContext(&context);}
    Entry* find(ID3D11Resource* resource) noexcept {
        for(auto& e:entries)if(e.buffer.Get()==resource && resource)return &e;
        return nullptr;
    }
    void invalidate(Entry& e) noexcept {
        bank.invalidate(e.buffer.Get(),e.generation,e.slot);e.mapped=nullptr;e.mapThread=0;
    }
    void invalidateAll() noexcept {for(auto& e:entries)if(e.buffer)invalidate(e);}
    bool owner(ID3D11DeviceContext* ctx) const noexcept {
        return ctx && ctx==context.Get() && (!copyThread || copyThread==GetCurrentThreadId());
    }
};
inline std::mutex mutex;
inline std::unique_ptr<Store> store;
inline std::atomic<bool> live{false};
inline uint64_t nextGeneration=1; // not recycled by reset or device changes

inline bool enabledLocked() noexcept {
    if(native_hud_phase::enabled.load(std::memory_order_acquire))return true;
    store.reset();live.store(false,std::memory_order_release);return false;
}
inline Store* forDevice(ID3D11Device* device) {
    if(!device)return nullptr;
    if(!store) {
        auto candidate=std::make_unique<Store>(device);
        if(!candidate->context || !candidate->bank.ready())return nullptr;
        store=std::move(candidate);live.store(true,std::memory_order_release);
    }
    return store->device.Get()==device?store.get():nullptr;
}
inline Entry* track(Store& s,ID3D11Resource* resource,const D3D11_BUFFER_DESC* known=nullptr,bool demand=false) {
    if(!resource)return nullptr;
    if(auto* e=s.find(resource))return e;
    if(!demand)for(auto* miss:s.misses)if(miss==resource)return nullptr;
    ComPtr<ID3D11Buffer> buffer;
    if(FAILED(resource->QueryInterface(IID_PPV_ARGS(&buffer)))) {
        s.misses[s.nextMiss++%s.misses.size()]=resource;return nullptr;
    }
    ComPtr<ID3D11Device> device;buffer->GetDevice(&device);
    if(device!=s.device)return nullptr;
    D3D11_BUFFER_DESC d{};if(known)d=*known;else buffer->GetDesc(&d);
    if(d.BindFlags!=D3D11_BIND_CONSTANT_BUFFER || !d.ByteWidth || d.ByteWidth>kMaxBytes || d.ByteWidth%16 ||
       (d.Usage!=D3D11_USAGE_DEFAULT && d.Usage!=D3D11_USAGE_DYNAMIC && d.Usage!=D3D11_USAGE_IMMUTABLE)) {
        s.misses[s.nextMiss++%s.misses.size()]=resource;return nullptr;
    }
    Entry* chosen=nullptr;
    for(auto& e:s.entries)if(!e.buffer){chosen=&e;break;}
    if(!chosen)for(auto& e:s.entries)if(!e.mapped && (!chosen || e.touch<chosen->touch))chosen=&e;
    if(!chosen || !nextGeneration || nextGeneration==UINT64_MAX)return nullptr;
    if(chosen->buffer)s.bank.releaseBuffer(chosen->buffer.Get(),chosen->generation,chosen->slot);
    *chosen={};chosen->generation=nextGeneration++;
    if(!s.bank.registerBuffer(buffer.Get(),chosen->generation,d.ByteWidth,&chosen->slot))return nullptr;
    chosen->buffer=buffer;chosen->width=d.ByteWidth;chosen->touch=++s.clock;return chosen;
}
// The caller's pointer is valid only inside Create/Update or before Unmap.
// Keep SEH outside C++ scopes with destructors so a bad publication declines
// without retaining a half-copied shadow or bypassing the store lock's release.
inline bool capture(Store* s,Entry* e,const void* bytes,bool mapped) noexcept {
    __try {
        return mapped?s->bank.finishMapFull(e->buffer.Get(),e->generation,bytes,e->width,e->slot):
            s->bank.captureFullWrite(e->buffer.Get(),e->generation,bytes,e->width,e->slot);
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
} // namespace detail

// One cheap gate at each hook. If disabled with retained state, the next hook
// clears it before a later enable can reuse bytes across unobserved mutations.
inline bool observing() noexcept {
    return native_hud_phase::enabled.load(std::memory_order_acquire) || detail::live.load(std::memory_order_acquire);
}
inline void reset() noexcept {
    std::lock_guard<std::mutex> lock(detail::mutex);
    detail::store.reset();detail::live.store(false,std::memory_order_release);
}
// May run on a creation thread. All bank access is serialized, and COM retains
// identities independently of pointer-address reuse. Internal private buffers
// are deliberately not published as original game constants.
inline void observeCreateBuffer(ID3D11Buffer* buffer,const D3D11_BUFFER_DESC* desc,const void* initial,bool original=true) noexcept {
    if(!observing())return;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !buffer || !desc)return;
    if(detail::store)for(auto& miss:detail::store->misses)if(miss==buffer)miss=nullptr;
    if(!original) {
        if(detail::store)if(auto* e=detail::store->find(buffer))detail::store->invalidate(*e);
        return;
    }
    if(desc->BindFlags!=D3D11_BIND_CONSTANT_BUFFER)return;
    try {
        ComPtr<ID3D11Device> device;buffer->GetDevice(&device);
        auto* s=detail::forDevice(device.Get());if(!s)return;
        if(auto* e=detail::track(*s,buffer,desc,true)) {
            s->invalidate(*e);
            if(initial && !detail::capture(s,e,initial,false))s->invalidate(*e);
        }
    } catch(...) {if(detail::store)detail::store->invalidateAll();}
}
struct Range {
    ID3D11Buffer* buffer=nullptr;
    uint32_t offset=0,count=0;
    void* out=nullptr;
};
constexpr uint32_t kMaxRanges=8;
// Validate all original publications under one lock, then copy all ranges.
// A miss leaves every output unchanged. Tracking a missing buffer only demands
// its next full CPU write; it never reads the GPU or invents initial bytes.
// This also keeps two ranges of the same CB on one coherent write generation.
inline bool copyRanges(ID3D11DeviceContext* ctx,const Range* ranges,uint32_t count) noexcept {
    if(!observing())return false;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !ctx || !ranges || !count || count>kMaxRanges)return false;
    uint64_t total=0;
    for(uint32_t i=0;i<count;++i) {
        const auto& r=ranges[i];total+=r.count;
        if(!r.buffer || !r.out || !r.count || r.count>kMaxBytes || total>kMaxBytes)return false;
    }
    try {
        if(!detail::store) {
            if(ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
            ComPtr<ID3D11Device> device;ctx->GetDevice(&device);
            if(!detail::forDevice(device.Get()))return false;
        }
        auto& s=*detail::store;
        if(!s.owner(ctx))return false;
        if(!s.copyThread)s.copyThread=GetCurrentThreadId();
        // Demand before taking views: eviction while validating later ranges
        // must never leave an earlier view pointing at a recycled bank slot.
        for(uint32_t i=0;i<count;++i) {
            auto* e=detail::track(s,ranges[i].buffer,nullptr,true);if(!e)return false;
            e->touch=++s.clock;
        }
        FlatProjectionShadowView views[kMaxRanges]{};
        for(uint32_t i=0;i<count;++i) {
            const auto& r=ranges[i];auto* e=s.find(r.buffer);
            if(!e || !s.bank.lookup(r.buffer,e->generation,views[i],e->slot) ||
               r.offset>views[i].width || r.count>views[i].width-r.offset)return false;
        }
        for(uint32_t i=0;i<count;++i)
            std::memcpy(ranges[i].out,views[i].bytes+ranges[i].offset,ranges[i].count);
        return true;
    } catch(...) {return false;}
}
inline bool copy(ID3D11DeviceContext* ctx,ID3D11Buffer* buffer,uint32_t offset,uint32_t count,void* out) noexcept {
    const Range range{buffer,offset,count,out};return copyRanges(ctx,&range,1);
}
using Revision = FlatProjectionShadowRevision;
// Demand registration of the original scene CB under the same lock and
// owner-thread rules as copyRanges. Invalid/mapped bytes still have a revision;
// only copyRanges can certify bytes. Compare all three fields around a read.
// Querying an existing entry does not change its revision. A miss preserves out.
inline bool revision(ID3D11DeviceContext* ctx,ID3D11Buffer* buffer,Revision& out) noexcept {
    if(!observing())return false;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !ctx || !buffer)return false;
    try {
        if(!detail::store) {
            if(ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
            ComPtr<ID3D11Device> device;ctx->GetDevice(&device);
            if(!detail::forDevice(device.Get()))return false;
        }
        auto& s=*detail::store;
        if(!s.owner(ctx))return false;
        if(!s.copyThread)s.copyThread=GetCurrentThreadId();
        auto* e=detail::track(s,buffer,nullptr,true);if(!e)return false;
        e->touch=++s.clock;
        return s.bank.revision(buffer,e->generation,out,e->slot);
    } catch(...) {return false;}
}
// After the real Map, using the pointer that will be returned to the game
// (including an existing owner's bounce buffer). Failed Maps preserve bytes;
// successful deferred/foreign/internal writes invalidate rather than publish.
inline void observeMap(ID3D11DeviceContext* ctx,ID3D11Resource* resource,UINT sub,D3D11_MAP type,
                       HRESULT result,const D3D11_MAPPED_SUBRESOURCE* mapped,bool original=true) noexcept {
    if(type==D3D11_MAP_READ || !observing())return;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !detail::store || !resource || FAILED(result))return;
    auto& s=*detail::store;
    if(!original || !s.owner(ctx) || sub || !mapped || !mapped->pData) {
        if(auto* e=s.find(resource))s.invalidate(*e);return;
    }
    try {
        auto* e=detail::track(s,resource);if(!e)return;
        if(e->mapped || !s.bank.beginMap(resource,e->generation,e->slot)){s.invalidate(*e);return;}
        e->mapped=mapped->pData;e->mapThread=GetCurrentThreadId();e->touch=++s.clock;
    } catch(...) {s.invalidateAll();}
}
// Before the real Unmap, while the complete mapped storage is still valid.
// NO_OVERWRITE publishes that storage too, preserving all unchanged bytes.
inline void observeUnmap(ID3D11DeviceContext* ctx,ID3D11Resource* resource,UINT sub,bool original=true) noexcept {
    if(!observing())return;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !detail::store)return;
    auto& s=*detail::store;auto* e=s.find(resource);if(!e)return;
    if(!original || !s.owner(ctx) || sub || !e->mapped || e->mapThread!=GetCurrentThreadId()) {s.invalidate(*e);return;}
    if(!detail::capture(&s,e,e->mapped,true))s.invalidate(*e);
    e->mapped=nullptr;e->mapThread=0;e->touch=++s.clock;
}
// Known full UpdateSubresource/UpdateSubresource1 bytes can publish immediately.
// Partial/discarded or malformed ranges cannot certify the untouched bytes and
// invalidate. The original GPU fallback handles these optional-cache misses.
inline void observeUpdate(ID3D11DeviceContext* ctx,ID3D11Resource* resource,UINT sub,const D3D11_BOX* box,
                          const void* bytes,UINT flags=0,bool original=true) noexcept {
    if(!observing())return;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !detail::store || !resource)return;
    auto& s=*detail::store;
    if(!original || !s.owner(ctx) || sub || box || !bytes || (flags && flags!=D3D11_COPY_DISCARD && flags!=D3D11_COPY_NO_OVERWRITE)) {
        if(auto* e=s.find(resource))s.invalidate(*e);return;
    }
    try {
        auto* e=detail::track(s,resource);if(!e)return;
        if(e->mapped || !detail::capture(&s,e,bytes,false))s.invalidate(*e);
        e->touch=++s.clock;
    } catch(...) {s.invalidateAll();}
}
// Copies, discards, unobserved/internal writes, and command-list execution do
// not supply authoritative CPU bytes. Null invalidates every retained buffer,
// including open mappings; it is safe on foreign threads and deferred routes.
inline void invalidate(ID3D11Resource* resource=nullptr) noexcept {
    if(!observing())return;
    std::lock_guard<std::mutex> lock(detail::mutex);
    if(!detail::enabledLocked() || !detail::store)return;
    if(!resource)detail::store->invalidateAll();
    else if(auto* e=detail::store->find(resource))detail::store->invalidate(*e);
}
} // namespace edvr::native_hud_constants
