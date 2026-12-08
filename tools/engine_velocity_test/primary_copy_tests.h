#pragma once
#include "../../src/d3d11/engine_velocity_primary_copy.h"
#include "../../src/d3d11/engine_velocity.h"
#include <cstring>
#include <condition_variable>
#include <thread>

namespace primary_copy_tests {
namespace copy=edvr::engine_velocity_primary_copy;
namespace emit=edvr::engine_velocity_emit;
using Microsoft::WRL::ComPtr;
using Record=std::array<uint32_t,84>;
// Forward the real device factory and count/inject failure only for the
// private pool under test. The production apply() path remains intact.
struct UavCreationSpy {
    using CreateFn=HRESULT (STDMETHODCALLTYPE*)(ID3D11Device*,ID3D11Resource*,const D3D11_UNORDERED_ACCESS_VIEW_DESC*,ID3D11UnorderedAccessView**);
    inline static UavCreationSpy* active=nullptr;
    ID3D11Device* device;void** original;void* slots[43];
    unsigned calls=0;bool failNext=false;
    static HRESULT STDMETHODCALLTYPE create(ID3D11Device* d,ID3D11Resource* resource,const D3D11_UNORDERED_ACCESS_VIEW_DESC* desc,ID3D11UnorderedAccessView** out) {
        ++active->calls;
        if(active->failNext){active->failNext=false;if(out)*out=nullptr;return E_OUTOFMEMORY;}
        return reinterpret_cast<CreateFn>(active->original[8])(d,resource,desc,out);
    }
    void setTable(void** table) {
        DWORD old=0,ignored=0;
        if(!VirtualProtect(device,sizeof(void*),PAGE_READWRITE,&old))std::abort();
        *reinterpret_cast<void***>(device)=table;
        if(!VirtualProtect(device,sizeof(void*),old,&ignored))std::abort();
    }
    explicit UavCreationSpy(ID3D11Device* d):device(d),original(*reinterpret_cast<void***>(d)) {
        if(active)std::abort();std::memcpy(slots,original,sizeof(slots));slots[8]=reinterpret_cast<void*>(&create);
        active=this;setTable(slots);
    }
    ~UavCreationSpy(){setTable(original);active=nullptr;}
};
inline Record record(float x) {
    Record r{};r.fill(0x12345678u);r[0]=0;r[1]=r[77]=0x3F800000u;
    r[2]=r[78]=0x7FFF7FFFu;r[3]=r[79]=0xFFFE7FFFu;r[72]=0;
    const float p[3]={x,2,3};std::memcpy(&r[4],p,12);std::memcpy(&r[73],p,12);return r;
}
inline emit::Pose previous(const Record& r) {auto p=copy::current(r.data());float x=0;std::memcpy(&x,&p.w[0],4);x-=1;std::memcpy(&p.w[0],&x,4);return p;}
inline bool claim(Record& r,uint32_t frame) {const auto p=previous(r);return copy::recordEmission(reinterpret_cast<uintptr_t>(r.data()),r.data(),p,emit::kJoined^emit::markerHash(copy::current(r.data()),p,frame),frame);}
struct Node { alignas(16) unsigned char data[32+8*336+64]{};
    uintptr_t ptr(){return reinterpret_cast<uintptr_t>(data);}
    Record& item(unsigned i){return *reinterpret_cast<Record*>(data+32+i*336);}
    void links(uintptr_t anchor,uint64_t n){uint64_t h[4]={anchor,anchor,0,n};std::memcpy(data,h,32);}
};
struct Dictionary {
    alignas(16) unsigned char data[48]{},entry[56]{};uintptr_t bucket=0;
    uintptr_t ptr(){return reinterpret_cast<uintptr_t>(data);}
    uintptr_t anchor(){return reinterpret_cast<uintptr_t>(entry)+0x28;}
    void set(Node* node){
        const uintptr_t bp=reinterpret_cast<uintptr_t>(&bucket);const uint64_t count=1;
        std::memcpy(data+0x10,&bp,8);std::memcpy(data+0x18,&count,8);
        bucket=reinterpret_cast<uintptr_t>(entry);std::memcpy(entry,&bp,8);
        const uintptr_t p=node?node->ptr():anchor();std::memcpy(entry+0x28,&p,8);std::memcpy(entry+0x30,&p,8);
        if(node)node->links(anchor(),1);
    }
};
inline void runObservers(ID3D11Device* device,void (*check)(bool,const char*)) {
    constexpr uint32_t frame=42;constexpr unsigned repeats=256;
    Node node;Dictionary dictionary;dictionary.set(&node);node.item(0)=record(80);
    uintptr_t destination[2]={reinterpret_cast<uintptr_t>(destination),reinterpret_cast<uintptr_t>(destination)};
    copy::reset();rig_allocations::start();
    for(unsigned i=0;i<repeats;++i)copy::invalidateDictionaryImpl<false>(dictionary.ptr());
    const auto clearWalk=rig_allocations::stop();const auto clearOld=copy::stats();
    copy::reset();rig_allocations::start();
    for(unsigned i=0;i<repeats;++i)copy::invalidateDictionary(dictionary.ptr());
    const auto clearAfter=rig_allocations::stop();const auto clearNew=copy::stats();
    // The full walk of a one-node dictionary no longer allocates either (small-buffer address sets); what the
    // no-claim exit still saves is the traversal and the mutex.
    check(clearWalk==0 && clearAfter==0 && clearOld.clearNodes==repeats && clearNew.clearNodes==0 &&
          clearNew.clearCalls==repeats && clearNew.clearNoClaims==repeats,
          "primary observer: no-claim clear bypass avoids the native traversal; neither it nor the full one-node walk allocates");
    copy::reset();rig_allocations::start();
    for(unsigned i=0;i<repeats;++i)copy::endMergeOpaque(copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(destination),dictionary.anchor(),frame),true);
    const auto mergeAfter=rig_allocations::stop();const auto mergeNew=copy::stats();
    check(mergeAfter==0 && mergeNew.mergeNodes==0 && mergeNew.mergePlans==0 && copy::g_mergePlans.empty() &&
          mergeNew.mergeCalls==repeats && mergeNew.mergeWithoutClaims==repeats,
          "primary observer: no-claim native merge gets the fixed token: no allocation, no traversal, no plan (unwind safety is the token's)");
    std::printf("primary observer no-claim production work / %u calls: clear full-walk allocations %llu, bypass allocations %llu, nodes %llu -> %llu; merge allocations %llu, nodes %llu, plans %llu\n",
                repeats,static_cast<unsigned long long>(clearWalk),static_cast<unsigned long long>(clearAfter),
                static_cast<unsigned long long>(clearOld.clearNodes),static_cast<unsigned long long>(clearNew.clearNodes),
                static_cast<unsigned long long>(mergeAfter),static_cast<unsigned long long>(mergeNew.mergeNodes),
                static_cast<unsigned long long>(mergeNew.mergePlans));
    D3D11_BUFFER_DESC d{};d.ByteWidth=672;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.StructureByteStride=336;d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    ComPtr<ID3D11Buffer> buffer;check(SUCCEEDED(device->CreateBuffer(&d,nullptr,&buffer)),"primary observer: retained pool fixture");
    auto exercise=[&](bool bypass){
        copy::reset();const auto epoch=copy::g_emissionEpoch;
        Node source;Dictionary dict;dict.set(&source);source.item(0)=record(80);Record other=record(90),mapped[2]={source.item(0),other};
        auto clear=[&](){if(bypass)copy::invalidateDictionary(dict.ptr());else copy::invalidateDictionaryImpl<false>(dict.ptr());};
        uintptr_t dst[2]={reinterpret_cast<uintptr_t>(dst),reinterpret_cast<uintptr_t>(dst)};
        auto begin=[&](){return copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(dst),dict.anchor(),frame);};
        clear();check(claim(source.item(0),frame) && claim(other,frame),"primary observer: fresh and unmapped unrelated claims after empty clear");clear();
        check(!copy::g_emissions.count(reinterpret_cast<uintptr_t>(&source.item(0))) && copy::g_emissions.count(reinterpret_cast<uintptr_t>(&other)),"primary observer: owned clear preserves unrelated unmapped source");
        copy::beginMap(buffer.Get(),mapped,sizeof(mapped),336,D3D11_MAP_WRITE_DISCARD,1,frame);
        copy::copier(reinterpret_cast<uintptr_t>(mapped),336,reinterpret_cast<uintptr_t>(&source.item(0)),0,1,frame);copy::endMap(buffer.Get(),1);
        check(copy::patches(buffer.Get(),frame).empty(),"primary observer: freed same-address identical bytes cannot inherit a certificate");
        claim(source.item(0),frame);copy::beginMap(buffer.Get(),mapped,sizeof(mapped),336,D3D11_MAP_WRITE_DISCARD,2,frame);
        copy::copier(reinterpret_cast<uintptr_t>(mapped),336,reinterpret_cast<uintptr_t>(&source.item(0)),0,1,frame);copy::endMap(buffer.Get(),2);clear();
        check(copy::patches(buffer.Get(),frame).size()==1,"primary observer: native clear preserves independent copied GPU certificate");
        copy::invalidateEmission(reinterpret_cast<uintptr_t>(&other));claim(source.item(0),frame);
        void* pending=begin();check(pending && copy::g_emissions.empty() && copy::stats().activePlans==1,"primary observer: detached claim blocks no-owner shortcut");
        const auto skips=copy::stats().clearNoClaims;clear();check(copy::stats().clearNoClaims==skips,"primary observer: active plan clear performs native ownership walk");copy::endMergeOpaque(pending,true);
        check(copy::g_emissions.empty() && copy::stats().activePlans==0,"primary observer: clear revokes detached plan before end");
        // Snapshot semantics: a plan opened with no claims cannot pick up a
        // later emission. Native merge/clear may reenter between begin/end.
        void* emptyPlan=begin();check(emptyPlan!=nullptr,"primary observer: empty merge retains its native relay plan token");
        claim(source.item(0),frame);check(copy::stats().activeClaims==1,"primary observer: emission may arrive inside native merge");
        void* nested=begin();check(nested!=nullptr,"primary observer: reentrant merge sees late claim and cannot bypass");
        clear();copy::endMergeOpaque(nested,true);copy::endMergeOpaque(emptyPlan,true);
        check(copy::g_emissions.empty() && copy::stats().activePlans==0,"primary observer: nested clear/end cannot resurrect late claims");
        // Also cover late arrival without a nested clear: original empty
        // plan has no transfers and must preserve the newly arrived claim.
        emptyPlan=begin();claim(source.item(0),frame);copy::endMergeOpaque(emptyPlan,true);
        check(copy::g_emissions.count(reinterpret_cast<uintptr_t>(&source.item(0)))==1,"primary observer: late claim survives empty-plan end unchanged");
        copy::invalidateEmission(reinterpret_cast<uintptr_t>(&source.item(0)));
        emptyPlan=begin();claim(source.item(0),frame);const auto beforeUnwind=copy::g_emissionEpoch;copy::endMergeOpaque(emptyPlan,false);
        check(copy::g_emissions.empty() && copy::g_emissionEpoch!=beforeUnwind,"primary observer: unsuccessful empty-plan unwind revokes late claims");
        // CHANGED with the fixed no-claim token: it keeps no plan for a clear to mark invalid and no epoch to find
        // stale, so its unwind always revokes what was registered since (the safe direction). The full-plan
        // counterparts of both cases, which keep their precision, are in primary_copy_observer_tests.h.
        emptyPlan=begin();claim(source.item(0),frame);clear();claim(other,frame);
        const auto clearedEpoch=copy::g_emissionEpoch;copy::endMergeOpaque(emptyPlan,false);
        check(copy::g_emissions.empty() && copy::g_emissionEpoch!=clearedEpoch,
              "primary observer: unwind of a no-claim merge token revokes every later owner, even after an intervening clear");
        copy::invalidateEmission(reinterpret_cast<uintptr_t>(&other));emptyPlan=begin();claim(other,frame+1);
        const auto futureEpoch=copy::g_emissionEpoch;copy::endMergeOpaque(emptyPlan,false);
        check(copy::g_emissions.empty() && copy::g_emissionEpoch!=futureEpoch,
              "primary observer: unwind of a no-claim merge token revokes owners registered in a newer epoch too");
        copy::invalidateEmission(reinterpret_cast<uintptr_t>(&other));
        claim(source.item(0),frame+1);
        const auto retained=copy::patches(buffer.Get(),frame);
        check(retained.size()==1 && copy::patches(buffer.Get(),frame+1).empty(),"primary observer: retained output freshness remains frame-specific");
        const auto& current=copy::g_emissions.at(reinterpret_cast<uintptr_t>(&source.item(0)));
        std::vector<uint32_t> result={uint32_t(copy::g_emissions.size()),copy::g_emissionFrame,copy::g_overflowFrame,uint32_t(copy::g_emissionEpoch-epoch),current.marker};
        result.insert(result.end(),current.native.begin(),current.native.end());result.insert(result.end(),current.previous.w,current.previous.w+5);
        result.insert(result.end(),retained[0].native.begin(),retained[0].native.end());result.push_back(retained[0].marker);result.push_back(retained[0].slot);
        copy::reset();return result;
    };
    const auto before=exercise(false),after=exercise(true);
    check(before==after,"primary observer: original/bypassed ownership, generation and exact output certificate bytes match");
    // Skip means uninspected, never a synthetic successful native validation.
    copy::reset();const auto epoch=copy::g_emissionEpoch;copy::invalidateDictionary(0);
    check(copy::stats().clearCalls==1 && copy::stats().clearNoClaims==1 && copy::stats().clearFailed==0 && copy::g_emissionEpoch==epoch,
          "primary observer: no-owner malformed dictionary is explicitly skipped without changing future epoch");
    copy::reset();
}
// Exercises the existing owner with HUD-only claims and byte-identical identities.
inline void runNativeHud(ID3D11Device* device,ID3D11DeviceContext* ctx,void (*check)(bool,const char*)) {
    namespace hud=edvr::native_hud_placement;
    using Token=hud::NativeHudPlacementToken;
    constexpr uint32_t frame=42;
    Token a{101,201,301,401,501,601,frame,hud::Attachment::ReferenceSpace,0};
    Token b{102,202,302,402,502,602,frame,hud::Attachment::HeadLocked,0};
    auto same=[](const Token& x,const Token& y){return x.instance==y.instance && x.submitSerial==y.submitSerial &&
        x.placementSerial==y.placementSerial && x.sourceSequence==y.sourceSequence &&
        x.sourceGeneration==y.sourceGeneration && x.referenceGeneration==y.referenceGeneration &&
        x.renderFrame==y.renderFrame && x.attachment==y.attachment && x.ownerGeneration==y.ownerGeneration;};
    Record src[3]={record(10),record(10),record(30)},mapped[3]={src[0],src[1],src[2]};
    D3D11_BUFFER_DESC d{};d.ByteWidth=sizeof(mapped);d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    d.StructureByteStride=copy::kBytes;d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    ComPtr<ID3D11Buffer> pool,other;
    check(SUCCEEDED(device->CreateBuffer(&d,nullptr,&pool)) && SUCCEEDED(device->CreateBuffer(&d,nullptr,&other)),"native HUD: retained pools");
    if(!pool || !other)return;
    uint64_t seq=0;Token out{};
    edvr::engineVelocityShutdown();
    check(!hud::claimNativeHud(reinterpret_cast<uintptr_t>(src),src[0],a) &&
          !hud::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: unregistered bridge fails closed");
    edvr::engineVelocityConfigure(true);
    edvr::engineVelocityNotePresentFrame(frame);
    check(hud::currentFrame()==frame,"native HUD: producer and copier share engine frame clock");
    check(hud::captureClaimContext(a) && hud::captureClaimContext(b) && a.ownerGeneration &&
          a.ownerGeneration==b.ownerGeneration && a.renderFrame==frame,"native HUD: receipt context captures lifecycle and frame");
    check(hud::g_claimNativeHud.load() && hud::g_lookupNativeHud.load(),"native HUD: normal initialization registers bridge");
    Token missingCapability=a;missingCapability.ownerGeneration=0;
    check(!hud::claimNativeHud(reinterpret_cast<uintptr_t>(src),src[0],missingCapability),
          "native HUD: uncaptured lifecycle capability refuses");
    Token wrongFrame=a;wrongFrame.renderFrame=frame+1;
    check(!hud::claimNativeHud(reinterpret_cast<uintptr_t>(src),src[0],wrongFrame),"native HUD: claim bridge rejects another frame domain");
    auto claimHud=[&](Record& rec,const Token& token){return hud::claimNativeHud(reinterpret_cast<uintptr_t>(&rec),rec,token);};
    auto begin=[&](D3D11_MAP type=D3D11_MAP_WRITE_DISCARD,uint32_t tick=42){
        return copy::beginMap(pool.Get(),mapped,sizeof(mapped),copy::kBytes,type,++seq,tick);};
    auto forward=[&](Record* source,uint32_t slot,uint32_t count=1,uint32_t stride=copy::kBytes,uint32_t tick=42){
        copy::copier(reinterpret_cast<uintptr_t>(mapped),stride,reinterpret_cast<uintptr_t>(source),slot,count,tick);};
    auto lookup=[&](uint32_t slot,const Token& expected){return hud::lookupNativeHud(pool.Get(),slot,frame,out) && same(out,expected);};
    copy::reset();check(claimHud(src[0],a),"native HUD: direct claim without motion");
    check(copy::g_emissions.size()==1 && copy::g_emissionsLive.load() && copy::g_claimsLive.load(),"native HUD: existing source owner and fast-exit flags");
    check(begin(),"native HUD: map begins");forward(src,0);
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: active map refuses lookup");
    copy::endMap(pool.Get(),seq);
    uint64_t generation=0,sequence=0;
    check(copy::lookupNativeHud(pool.Get(),0,frame,out,&generation,&sequence) && same(out,a) && generation && sequence==seq,
          "native HUD: completed exact lease carries every identity field");
    check(copy::g_emissions.empty() && copy::patches(pool.Get(),frame).empty(),"native HUD: claim consumed without fake motion patch");
    copy::OutputCache cache;const auto batches=copy::stats().scatterBatches;
    check(copy::apply(ctx,other.Get(),pool.Get(),frame,cache) && copy::stats().scatterBatches==batches && !cache.view,
          "native HUD: HUD-only copy never scatters");
    check(!copy::lookupNativeHud(pool.Get(),0,frame+1,out) && !copy::lookupNativeHud(other.Get(),0,frame,out) &&
          !copy::lookupNativeHud(pool.Get(),3,frame,out),"native HUD: wrong frame resource and index refuse");
    // Identical bytes at another source address are not an identity.
    check(begin(D3D11_MAP_WRITE_NO_OVERWRITE),"native HUD: no-overwrite retains generation");forward(src+1,1);copy::endMap(pool.Get(),seq);
    check(lookup(0,a) && !copy::lookupNativeHud(pool.Get(),1,frame,out),"native HUD: source alias never infers claim");
    uint64_t retained=0;copy::lookupNativeHud(pool.Get(),0,frame,out,&retained);
    check(retained==generation,"native HUD: no-overwrite generation unchanged");
    // This write must take the locked path even though no motion patch exists.
    check(begin(D3D11_MAP_WRITE_NO_OVERWRITE),"native HUD: overwrite map");forward(src+1,0);copy::endMap(pool.Get(),seq);
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: unclaimed identical overwrite revokes HUD token");
    check(claimHud(src[0],a) && claimHud(src[1],b),"native HUD: identical records get distinct explicit claims");
    begin();forward(src,0,2);copy::endMap(pool.Get(),seq);
    check(lookup(0,a) && lookup(1,b),"native HUD: identical bytes preserve distinct identities");
    begin();copy::endMap(pool.Get(),seq);check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: discard clears retained token");
    // Source reuse and conflicting identity revoke, and never replace implicitly.
    check(claimHud(src[0],a),"native HUD: claim for reuse");copy::invalidateEmission(reinterpret_cast<uintptr_t>(src));
    begin();forward(src,0);copy::endMap(pool.Get(),seq);check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: same bytes after source reuse refuse");
    check(claimHud(src[0],a) && claimHud(src[0],a) && !claimHud(src[0],b),"native HUD: idempotent same claim conflicting claim revoked");
    begin();forward(src,0);copy::endMap(pool.Get(),seq);check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: conflict leaves no inheritable identity");
    for(bool motionFirst:{false,true}) {
        if(motionFirst)check(claim(src[0],frame),"native HUD: motion precedes HUD");
        check(claimHud(src[0],a),"native HUD: coexist claim");
        if(!motionFirst)check(claim(src[0],frame),"native HUD: HUD precedes motion");
        begin();forward(src,0);copy::endMap(pool.Get(),seq);
        check(lookup(0,a) && copy::patches(pool.Get(),frame).size()==1,"native HUD: both claims survive either registration order");
    }
    check(claimHud(src[0],a),"native HUD: changed-source claim");src[0][10]^=1;begin();forward(src,0);copy::endMap(pool.Get(),seq);
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out) && copy::g_emissions.empty(),"native HUD: changed source refuses and consumes");src[0][10]^=1;
    check(claimHud(src[0],a),"native HUD: changed-destination claim");mapped[0][11]^=1;begin();forward(src,0);copy::endMap(pool.Get(),seq);
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: changed destination refuses");mapped[0]=src[0];
    for(unsigned failure=0;failure<5;++failure) {
        check(claimHud(src[0],a),"native HUD: invalid copy claim");begin();
        if(failure==0)forward(src,0,1,copy::kBytes+4);
        if(failure==1)forward(src,3);
        if(failure==2)forward(src,0,1,copy::kBytes,frame+1);
        if(failure==3){copy::beginMap(other.Get(),mapped,sizeof(mapped),copy::kBytes,D3D11_MAP_WRITE_DISCARD,seq,frame);forward(src,0);copy::endMap(other.Get(),seq);}
        if(failure==4){copy::endMap(pool.Get(),seq);forward(src,0);}
        copy::endMap(pool.Get(),seq);
        check(!copy::lookupNativeHud(pool.Get(),0,frame,out) && copy::g_emissions.empty(),"native HUD: invalid copy consumes claim without receipt");
    }
    check(claimHud(src[0],a),"native HUD: end-map mismatch claim");begin();forward(src,0);copy::endMap(pool.Get(),seq+1);
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: end-map mismatch revokes");
    check(claimHud(src[0],a),"native HUD: mapped invalidation claim");begin();forward(src,0);copy::invalidateMapped(reinterpret_cast<uintptr_t>(mapped));copy::endMap(pool.Get(),seq);
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: mapped write invalidation revokes");
    check(claimHud(src[0],a),"native HUD: forget claim");begin();forward(src,0);copy::endMap(pool.Get(),seq);copy::forget(pool.Get());
    check(!copy::lookupNativeHud(pool.Get(),0,frame,out),"native HUD: forget removes retained identity");
    // Partial relocation puts one record in the destination tail and shifts the rest.
    copy::reset();seq=0;Node destination,source;uintptr_t da[2]={destination.ptr(),destination.ptr()},sa[2]={source.ptr(),source.ptr()};
    destination.links(reinterpret_cast<uintptr_t>(da),7);source.links(reinterpret_cast<uintptr_t>(sa),3);
    for(unsigned i=0;i<3;++i)source.item(i)=src[i];
    check(claimHud(source.item(0),a) && claimHud(source.item(1),b),"native HUD: partial merge claims");
    void* plan=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(da),reinterpret_cast<uintptr_t>(sa),frame);
    check(plan && copy::g_emissions.empty(),"native HUD: partial merge detaches existing owner");
    destination.item(7)=source.item(0);std::memmove(&source.item(0),&source.item(1),2*copy::kBytes);copy::endMergeOpaque(plan,true);
    mapped[0]=destination.item(7);mapped[1]=source.item(0);begin();forward(&destination.item(7),0);forward(&source.item(0),1);copy::endMap(pool.Get(),seq);
    check(lookup(0,a) && lookup(1,b),"native HUD: partial merge relocates distinct tokens");
    // A full node splice keeps its payload address, including a trimmed source span.
    copy::reset();seq=0;source.links(reinterpret_cast<uintptr_t>(sa),8);
    uintptr_t empty[2];empty[0]=empty[1]=reinterpret_cast<uintptr_t>(empty);
    source.item(1)=src[0];source.item(2)=src[1];
    check(claimHud(source.item(1),a) && claimHud(source.item(2),b),"native HUD: full merge claims");
    plan=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(empty),reinterpret_cast<uintptr_t>(sa),frame);copy::endMergeOpaque(plan,true);
    mapped[1]=src[0];mapped[2]=src[1];begin();forward(&source.item(1),1,2);copy::endMap(pool.Get(),seq);
    check(lookup(1,a) && lookup(2,b),"native HUD: full splice and trimmed span preserve record-to-slot identity");
    Dictionary dictionary;dictionary.set(&source);
    check(claimHud(source.item(0),a),"native HUD: typed clear claim");copy::invalidateDictionary(dictionary.ptr());
    check(copy::g_emissions.empty() && lookup(1,a),"native HUD: typed clear revokes source but retains completed GPU lease");
    check(claimHud(source.item(0),a),"native HUD: detached clear claim");
    plan=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(empty),dictionary.anchor(),frame);
    copy::invalidateDictionary(dictionary.ptr());copy::endMergeOpaque(plan,true);
    check(copy::g_emissions.empty(),"native HUD: typed clear revokes detached merge token");
    // An address write while its claim is staged revokes that plan even if
    // the native payload bytes are unchanged when the merge completes.
    check(claimHud(source.item(0),a),"native HUD: staged write claim");
    plan=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(empty),dictionary.anchor(),frame);
    copy::invalidateEmission(reinterpret_cast<uintptr_t>(&source.item(0)));copy::endMergeOpaque(plan,true);
    check(copy::g_emissions.empty(),"native HUD: staged source write cannot resurrect token");
    Token unknown=a;unknown.attachment=hud::Attachment::Unknown;
    check(!claimHud(src[0],unknown),"native HUD: unknown attachment refuses");
    for(unsigned field=0;field<6;++field) {
        Token incomplete=a;
        switch(field) {
        case 0: incomplete.instance=0;break;
        case 1: incomplete.submitSerial=0;break;
        case 2: incomplete.placementSerial=0;break;
        case 3: incomplete.sourceSequence=0;break;
        case 4: incomplete.sourceGeneration=0;break;
        default: incomplete.referenceGeneration=0;break;
        }
        check(!claimHud(src[0],incomplete),"native HUD: incomplete identity refuses");
    }
    check(claimHud(src[0],a) && !copy::recordEmission(reinterpret_cast<uintptr_t>(src),src[0].data(),previous(src[0]),0,frame),
          "native HUD: motion rejection is independent of HUD claim");
    mapped[0]=src[0];begin();forward(src,0);copy::endMap(pool.Get(),seq);
    check(lookup(0,a) && copy::patches(pool.Get(),frame).empty(),"native HUD: rejected motion leaves valid HUD-only claim");
    check(claim(src[0],frame) && !claimHud(src[0],unknown),"native HUD: HUD rejection is independent of motion claim");
    begin();forward(src,0);copy::endMap(pool.Get(),seq);
    check(!lookup(0,a) && copy::patches(pool.Get(),frame).size()==1,"native HUD: rejected HUD leaves valid motion-only claim");
    check(claimHud(src[0],a),"native HUD: reset claim");copy::reset();
    check(!copy::lookupNativeHud(pool.Get(),1,frame,out) && copy::g_emissions.empty(),"native HUD: reset removes all identity");
    edvr::engineVelocityShutdown();
    check(!hud::g_claimNativeHud.load() && !hud::g_lookupNativeHud.load() && hud::currentFrame()==0 && !hud::g_captureClaimContext.load(),"native HUD: shutdown unregisters bridge");
}
// A condition variable, rather than a delay, orders the callback's admission
// attempt before a frame advance or a full shutdown/reenable cycle.
struct NativeHudClaimPause {
    std::mutex mutex;std::condition_variable cv;bool entered=false,released=false;
    inline static thread_local NativeHudClaimPause* pending=nullptr;
    static void beforeLock() noexcept {
        auto* pause=pending;if(!pause)return;pending=nullptr;
        std::unique_lock<std::mutex> lock(pause->mutex);
        pause->entered=true;pause->cv.notify_all();
        pause->cv.wait(lock,[&]{return pause->released;});
    }
    void wait(){std::unique_lock<std::mutex> lock(mutex);cv.wait(lock,[&]{return entered;});}
    void release(){std::lock_guard<std::mutex> lock(mutex);released=true;cv.notify_all();}
};
// scenario 0: F callback delayed past F+1; 1: saved callback invoked while off;
// 2: an in-flight same-frame callback delayed across shutdown and reenable.
// 3: the saved callback is FIRST invoked only after shutdown and reenable.
inline void runNativeHudAdmission(ID3D11Device* device,void (*check)(bool,const char*),unsigned scenario) {
    namespace hud=edvr::native_hud_placement;
    using Token=hud::NativeHudPlacementToken;
    constexpr uint32_t frame=100;
    Record records[2]={record(10),record(20)};
    Token old{1,2,3,4,5,6,frame,hud::Attachment::ReferenceSpace,0};
    Token newer=old;newer.instance=2;newer.submitSerial=3;
    edvr::engineVelocityShutdown();edvr::engineVelocityNotePresentFrame(frame);edvr::engineVelocityConfigure(true);
    check(hud::captureClaimContext(old),"native HUD admission: capture context before any claim invocation");
    newer=old;newer.instance=2;newer.submitSerial=3;
    const auto callback=hud::g_claimNativeHud.load();
    const auto lookupCallback=hud::g_lookupNativeHud.load();
    check(callback && lookupCallback,"native HUD admission: registered callbacks");
    if(scenario==3) {
        const auto oldGeneration=old.ownerGeneration;
        edvr::engineVelocityShutdown();edvr::engineVelocityConfigure(true);
        check(hud::currentFrame()==frame && hud::captureClaimContext(newer) && newer.ownerGeneration!=oldGeneration,
              "native HUD admission: reenable issues a new capability in the same frame");
        check(claim(records[1],frame) && hud::claimNativeHud(reinterpret_cast<uintptr_t>(&records[1]),records[1],newer),
              "native HUD admission: new lifecycle motion and HUD claim");
        const auto epoch=copy::g_emissionEpoch;
        // This is deliberately the FIRST invocation of the saved callback.
        check(!callback(reinterpret_cast<uintptr_t>(&records[0]),records[0],old),
              "native HUD admission: first invocation after reenable rejects old receipt capability");
        check(copy::g_emissionEpoch==epoch && copy::g_emissions.size()==1 &&
              copy::g_emissions.count(reinterpret_cast<uintptr_t>(&records[1]))==1,
              "native HUD admission: old capability preserves new lifecycle claims");
        check(!copy::claimNativeHud(reinterpret_cast<uintptr_t>(&records[0]),records[0],old),
              "native HUD admission: direct owner cannot bypass capability validation");
        check(callback(reinterpret_cast<uintptr_t>(&records[1]),records[1],newer),
              "native HUD admission: saved callback accepts explicitly fresh receipt capability");
    } else if(scenario==1) {
        edvr::engineVelocityShutdown();
        check(!callback(reinterpret_cast<uintptr_t>(&records[0]),records[0],old),
              "native HUD admission: acquired callback after shutdown refuses before mutation");
        check(copy::g_emissions.empty(),"native HUD admission: shutdown remains empty after saved callback");
        edvr::engineVelocityConfigure(true);
        check(copy::g_emissions.empty(),"native HUD admission: same-frame reenable inherits no stale claims");
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=copy::kBytes;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;desc.StructureByteStride=copy::kBytes;
        ComPtr<ID3D11Buffer> pool;check(SUCCEEDED(device->CreateBuffer(&desc,nullptr,&pool)),"native HUD admission: pool");
        Record mapped=records[0];check(copy::beginMap(pool.Get(),&mapped,copy::kBytes,copy::kBytes,D3D11_MAP_WRITE_DISCARD,1,frame),
                                      "native HUD admission: new lifecycle map");
        copy::copier(reinterpret_cast<uintptr_t>(&mapped),copy::kBytes,reinterpret_cast<uintptr_t>(&records[0]),0,1,frame);
        copy::endMap(pool.Get(),1);Token out{};
        check(!lookupCallback(pool.Get(),0,frame,out,nullptr,nullptr),"native HUD admission: no stale receipt after same-frame reenable");
    } else {
        NativeHudClaimPause pause;bool accepted=true;
        copy::g_nativeHudBeforeLock=&NativeHudClaimPause::beforeLock;
        std::thread delayed([&]{NativeHudClaimPause::pending=&pause;
            accepted=callback(reinterpret_cast<uintptr_t>(&records[0]),records[0],old);});
        pause.wait();
        if(scenario==0) {newer.renderFrame=frame+1;edvr::engineVelocityNotePresentFrame(frame+1);}
        else {edvr::engineVelocityShutdown();edvr::engineVelocityConfigure(true);}
        check(hud::captureClaimContext(newer),"native HUD admission: fresh capability for newer work");
        check(claim(records[1],newer.renderFrame),"native HUD admission: newer motion claim");
        check(hud::claimNativeHud(reinterpret_cast<uintptr_t>(&records[1]),records[1],newer),"native HUD admission: newer HUD claim");
        const auto epoch=copy::g_emissionEpoch;
        pause.release();delayed.join();copy::g_nativeHudBeforeLock=nullptr;
        check(!accepted,scenario==0?"native HUD admission: delayed frame callback refused under owner lock":
                                   "native HUD admission: callback from prior lifecycle refused under owner lock");
        check(copy::g_emissionEpoch==epoch && copy::g_emissionFrame==newer.renderFrame && copy::g_emissions.size()==1 &&
              copy::g_emissions.count(reinterpret_cast<uintptr_t>(&records[1]))==1,
              "native HUD admission: rejected callback preserves newer frame epoch and claims");
        const auto& retained=copy::g_emissions.at(reinterpret_cast<uintptr_t>(&records[1]));
        check(retained.hasMotion && retained.hasNativeHud && retained.native==records[1] && retained.nativeHud.instance==newer.instance,
              "native HUD admission: rejected callback preserves independent motion and HUD identity");
        if(scenario==0) {
            edvr::engineVelocityNotePresentFrame(frame);
            check(!callback(reinterpret_cast<uintptr_t>(&records[0]),records[0],old) && copy::g_emissionEpoch==epoch,
                  "native HUD admission: stale epoch never rewinds even if clock regresses");
        }
    }
    edvr::engineVelocityShutdown();
}
inline void run(ID3D11Device* device,ID3D11DeviceContext* ctx,void (*check)(bool,const char*)) {
    copy::reset();copy::OutputCache output;const uint32_t frame=42;
    Record src[2]={record(10),record(20)},mapped[2]={src[0],src[1]};
    D3D11_BUFFER_DESC d{};d.ByteWidth=sizeof(src);d.StructureByteStride=336;
    d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initial{src,0,0};ComPtr<ID3D11Buffer> native,privatePool;
    check(SUCCEEDED(device->CreateBuffer(&d,&initial,&native)),"primary copy: native pool fixture");
    d.BindFlags|=D3D11_BIND_UNORDERED_ACCESS;
    check(SUCCEEDED(device->CreateBuffer(&d,&initial,&privatePool)),"primary copy: private pool fixture");
    if(!native || !privatePool)return;
    auto begin=[&](uint64_t seq,D3D11_MAP type=D3D11_MAP_WRITE_DISCARD,uint32_t tick=42){
        return copy::beginMap(native.Get(),mapped,sizeof(mapped),336,type,seq,tick);
    };
    auto forward=[&](Record* source,uint32_t first,uint32_t count,uint32_t tick=42){
        copy::copier(reinterpret_cast<uintptr_t>(mapped),336,reinterpret_cast<uintptr_t>(source),first,count,tick);
    };
    check(claim(src[0],frame) && claim(src[1],frame),"primary copy: two independently certified source addresses");
    check(begin(1),"primary copy: discard opens exact mapped resource lease");forward(src,0,2);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: active mapped GPU source never scattered");
    copy::endMap(native.Get(),1);check(copy::patches(native.Get(),frame).size()==2,"primary copy: authoritative source/destination copy joins both slots");
    ctx->CopyResource(privatePool.Get(),native.Get());
    {
        UavCreationSpy spy(device);
        for(unsigned i=0;i<4;++i){ctx->CopyResource(privatePool.Get(),native.Get());check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary copy: repeated scatter on same private clone");}
        std::printf("  primary copy UAV factory: %u creates for 4 same-pool scatters\n",spy.calls);
        check(spy.calls==1,"primary copy cache: four repeated scatters create one UAV");
    }
    auto read=[&](ID3D11Buffer* buffer){
        D3D11_BUFFER_DESC bd{};buffer->GetDesc(&bd);bd.Usage=D3D11_USAGE_STAGING;bd.BindFlags=0;bd.MiscFlags=0;bd.StructureByteStride=0;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> staging;device->CreateBuffer(&bd,nullptr,&staging);ctx->CopyResource(staging.Get(),buffer);
        D3D11_MAPPED_SUBRESOURCE m{};Record out[2]{};if(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m))){std::memcpy(out,m.pData,sizeof(out));ctx->Unmap(staging.Get(),0);}return std::array<Record,2>{out[0],out[1]};
    };
    const auto patched=read(privatePool.Get()),unchanged=read(native.Get());
    check(unchanged[0]==src[0] && unchanged[1]==src[1],"primary copy: native GPU bytes remain bit-identical");
    for(unsigned n=0;n<2;++n){auto expected=src[n];const auto p=previous(src[n]);expected[72]=emit::kJoined^emit::markerHash(copy::current(src[n].data()),p,frame);expected[73]=p.w[0];expected[74]=p.w[1];expected[75]=p.w[2];expected[78]=p.w[3];expected[79]=p.w[4];check(patched[n]==expected,"primary copy: only private marker and previous pose bytes change");}
    // Separate eye owners must reuse both views while alternating. A shared
    // last-pool cache would recreate on every switch and fail this count.
    ComPtr<ID3D11Buffer> rightPool;check(SUCCEEDED(device->CreateBuffer(&d,&initial,&rightPool)),"primary cache: second eye pool");
    copy::OutputCache rightOutput;output={};
    {
        UavCreationSpy spy(device);
        for(unsigned i=0;i<4;++i) {
            ctx->CopyResource(privatePool.Get(),native.Get());ctx->CopyResource(rightPool.Get(),native.Get());
            check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary cache: left eye scatter");
            check(copy::apply(ctx,rightPool.Get(),native.Get(),frame,rightOutput),"primary cache: right eye scatter");
        }
        check(spy.calls==2,"primary cache: eight alternating eye scatters create two UAVs");
        std::printf("  primary copy alternating UAV factory: %u creates for 8 stereo scatters\n",spy.calls);
    }
    check(read(privatePool.Get())==patched && read(rightPool.Get())==patched,"primary cache: both eye row outputs exact");
    {
        UavCreationSpy spy(device);
        check(copy::apply(ctx,rightPool.Get(),native.Get(),frame,output),"primary cache: replacement allocation scatters");
        check(spy.calls==1 && output.pool.Get()==rightPool.Get(),"primary cache: replacement cannot inherit old pool view");
        ComPtr<ID3D11Resource> resource;output.view->GetResource(&resource);
        check(resource.Get()==rightPool.Get(),"primary cache: cached UAV owns replacement pool identity");
    }
    check(read(rightPool.Get())==patched,"primary cache: replacement row output exact");
    // A failed factory call cannot leave the previous allocation's view in
    // the cache or silently treat zero work as success. Retry creates it.
    {
        UavCreationSpy spy(device);spy.failNext=true;
        check(!copy::apply(ctx,privatePool.Get(),native.Get(),frame,output) &&
              copy::stats().lastScatterFailure==copy::ScatterFailure::View,"primary cache: factory failure remains counted refusal");
        check(!output.view && !output.pool && !output.device,"primary cache: failed replacement leaves no stale view identity");
        check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary cache: factory failure retries successfully");
        check(spy.calls==2,"primary cache: failure plus retry each call factory once");
    }
    check(read(privatePool.Get())==patched,"primary cache: retry row output exact");
    // Descriptor failures still decline before UAV use, even with a warm
    // cache. Cache reuse must not bypass the existing safety checks.
    ComPtr<ID3D11Buffer> noUav;D3D11_BUFFER_DESC invalid=d;invalid.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    check(SUCCEEDED(device->CreateBuffer(&invalid,&initial,&noUav)),"primary cache: invalid descriptor fixture");
    {
        UavCreationSpy spy(device);
        check(!copy::apply(ctx,noUav.Get(),native.Get(),frame,output) &&
              copy::stats().lastScatterFailure==copy::ScatterFailure::Descriptor,"primary cache: invalid pool descriptor still refused");
        check(spy.calls==0,"primary cache: descriptor failure creates nothing");
    }
    check(read(noUav.Get())==std::array<Record,2>{src[0],src[1]},"primary cache: invalid pool remains unchanged");
    {
        output={};check(!output.view && !output.pool && !output.device,"primary cache: owner reset releases all cached references");
        UavCreationSpy spy(device);
        check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary cache: owner reset recreates view");
        check(spy.calls==1,"primary cache: reset does not reuse old view");
    }
    // Use another real WARP device. Reuse across devices must build that
    // device's resources. Inject the foreign-pool factory refusal rather
    // than ask WARP to use an invalid cross-device resource (which removes
    // the device); the command observer proves the old view is not reused.
    {
        ComPtr<ID3D11Device> otherDevice;ComPtr<ID3D11DeviceContext> otherCtx;D3D_FEATURE_LEVEL level;
        check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
              &otherDevice,&level,&otherCtx)),"primary cache: second WARP device");
        ComPtr<ID3D11Buffer> otherNative,otherPrivate;D3D11_BUFFER_DESC nd=d;nd.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        check(SUCCEEDED(otherDevice->CreateBuffer(&nd,&initial,&otherNative)) &&
              SUCCEEDED(otherDevice->CreateBuffer(&d,&initial,&otherPrivate)),"primary cache: second device pools");
        check(claim(src[0],frame) && claim(src[1],frame),"primary cache: second device row claims");
        check(copy::beginMap(otherNative.Get(),mapped,sizeof(mapped),336,D3D11_MAP_WRITE_DISCARD,1,frame),"primary cache: second device lease");
        forward(src,0,2);copy::endMap(otherNative.Get(),1);
        {
            UavCreationSpy spy(otherDevice.Get());
            check(copy::apply(otherCtx.Get(),otherPrivate.Get(),otherNative.Get(),frame,output),"primary cache: device replacement scatters");
            check(spy.calls==1 && output.device.Get()==otherDevice.Get() && output.pool.Get()==otherPrivate.Get(),
                  "primary cache: replacement device owns cache identity");
        }
        {
            UavCreationSpy spy(device);spy.failNext=true;
            check(!copy::apply(ctx,otherPrivate.Get(),otherNative.Get(),frame,output) &&
                  copy::stats().lastScatterFailure==copy::ScatterFailure::View,"primary cache: device-change factory refusal counted");
            check(spy.calls==1 && !output.view,"primary cache: foreign context clears old cache and attempts validated factory");
        }
        D3D11_BUFFER_DESC stage=d;stage.Usage=D3D11_USAGE_STAGING;stage.BindFlags=stage.MiscFlags=stage.StructureByteStride=0;stage.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> staging;check(SUCCEEDED(otherDevice->CreateBuffer(&stage,nullptr,&staging)),"primary cache: other device readback");
        otherCtx->CopyResource(staging.Get(),otherPrivate.Get());D3D11_MAPPED_SUBRESOURCE m{};
        check(SUCCEEDED(otherCtx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"primary cache: other device read Map");
        check(std::memcmp(m.pData,patched.data(),sizeof(src))==0,"primary cache: device replacement and refusal preserve exact rows");
        otherCtx->Unmap(staging.Get(),0);copy::forget(otherNative.Get());
    }
    check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary cache: original device cache restored for subsequent tests");
    // GPU guard sees the post-CopyResource bytes, not the earlier CPU lease.
    auto mismatched=src[0];mismatched[30]^=1;Record guarded[2]={mismatched,src[1]};
    ctx->UpdateSubresource(privatePool.Get(),0,nullptr,guarded,0,0);
    check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary copy: guarded batch dispatched");
    check(read(privatePool.Get())[0]==mismatched,"primary copy: GPU full-record guard rejects late material overwrite");
    ComPtr<ID3D11ShaderResourceView> cloneSrv;device->CreateShaderResourceView(privatePool.Get(),nullptr,&cloneSrv);
    ctx->PSSetShaderResources(7,1,cloneSrv.GetAddressOf());
    check(!copy::apply(ctx,privatePool.Get(),native.Get(),frame,output) && copy::stats().lastScatterFailure==copy::ScatterFailure::Bound,
          "primary copy: active clone SRV refuses UAV scatter with counted failure");
    ID3D11ShaderResourceView* nullSrv=nullptr;ctx->PSSetShaderResources(7,1,&nullSrv);
    ComPtr<ID3D11UnorderedAccessView> cloneUav;device->CreateUnorderedAccessView(privatePool.Get(),nullptr,&cloneUav);
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,1,cloneUav.GetAddressOf(),nullptr);
    check(!copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary copy: OM UAV alias refuses scatter");
    ID3D11UnorderedAccessView* nullUav=nullptr;ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,1,&nullUav,nullptr);
    ComPtr<ID3D11Buffer> other,oldCount;device->CreateBuffer(&d,&initial,&other);
    ComPtr<ID3D11ShaderResourceView> oldSrv;device->CreateShaderResourceView(native.Get(),nullptr,&oldSrv);
    ComPtr<ID3D11UnorderedAccessView> oldUav;device->CreateUnorderedAccessView(other.Get(),nullptr,&oldUav);
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=16;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;device->CreateBuffer(&cb,nullptr,&oldCount);
    ctx->CSSetShader(copy::g_gpu.shader.Get(),nullptr,0);ctx->CSSetShaderResources(0,1,oldSrv.GetAddressOf());
    ctx->CSSetUnorderedAccessViews(0,1,oldUav.GetAddressOf(),nullptr);ctx->CSSetConstantBuffers(0,1,oldCount.GetAddressOf());
    check(copy::apply(ctx,privatePool.Get(),native.Get(),frame,output),"primary copy: scatter with prior compute bindings");
    ComPtr<ID3D11ComputeShader> restoredShader;ComPtr<ID3D11ShaderResourceView> restoredSrv;
    ComPtr<ID3D11UnorderedAccessView> restoredUav;ComPtr<ID3D11Buffer> restoredCount;
    ctx->CSGetShader(&restoredShader,nullptr,nullptr);ctx->CSGetShaderResources(0,1,&restoredSrv);
    ctx->CSGetUnorderedAccessViews(0,1,&restoredUav);ctx->CSGetConstantBuffers(0,1,&restoredCount);
    check(restoredShader.Get()==copy::g_gpu.shader.Get() && restoredSrv.Get()==oldSrv.Get() && restoredUav.Get()==oldUav.Get() && restoredCount.Get()==oldCount.Get(),
          "primary copy: compute shader/SRV/UAV/constants restored exactly");
    ctx->CSSetShader(nullptr,nullptr,0);ctx->CSSetShaderResources(0,1,&nullSrv);ctx->CSSetUnorderedAccessViews(0,1,&nullUav,nullptr);
    ID3D11Buffer* nullBuffer=nullptr;ctx->CSSetConstantBuffers(0,1,&nullBuffer);
    check(begin(2,D3D11_MAP_WRITE_NO_OVERWRITE),"primary copy: append lease opens");forward(src,0,1);copy::endMap(native.Get(),2);
    check(copy::patches(native.Get(),frame).size()==1,"primary copy: consumed source cannot recertify overwritten slot; disjoint append retained");
    ctx->CopyResource(privatePool.Get(),native.Get());copy::apply(ctx,privatePool.Get(),native.Get(),frame,output);
    check(read(privatePool.Get())[0]==src[0] && read(privatePool.Get())[1]==patched[1],
          "primary copy: partial dispatch uses current row count; cached extra rows cannot repatch revoked slots");
    check(begin(3),"primary copy: discard resets all certificates");copy::endMap(native.Get(),3);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: discard does not carry prior slot ownership");
    claim(src[0],frame);mapped[0][8]^=1;begin(4);forward(src,0,1);copy::endMap(native.Get(),4);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: full destination mismatch refuses same-pose material aliases");mapped[0]=src[0];
    claim(src[0],frame);begin(5);src[0][9]^=1;forward(src,0,1);copy::endMap(native.Get(),5);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: source mutation/reuse invalidates pending exact emission");src[0]=mapped[0];
    claim(src[0],frame);begin(6,D3D11_MAP_WRITE_NO_OVERWRITE,frame+1);forward(src,0,1,frame+1);copy::endMap(native.Get(),6);
    check(copy::patches(native.Get(),frame+1).empty(),"primary copy: older emission cannot become current map history");
    claim(src[0],frame);begin(7);forward(src,0,1);copy::invalidateMapped(reinterpret_cast<uintptr_t>(mapped));copy::endMap(native.Get(),7);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: uncertain copier metadata invalidates entire mapped lease");
    claim(src[0],frame);check(!begin(8,D3D11_MAP_WRITE),"primary copy: arbitrary whole-buffer writes refuse ownership");forward(src,0,1);copy::endMap(native.Get(),8);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: unknown map writes cannot leak previous certificates");
    check(!begin(8),"primary copy: replayed map sequence refused");
    claim(src[0],frame);begin(9);forward(src,0,1);forward(src,0,0);
    check(copy::g_pools.at(native.Get()).patches.size()==1,"primary copy: zero-count copy does not revoke a valid range");
    copy::invalidateMapped(0);copy::endMap(native.Get(),9);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: unknown mapped-base fault revokes every active lease");
    claim(src[0],frame);begin(10);forward(src,0,1);
    copy::invalidateMapped(reinterpret_cast<uintptr_t>(src));copy::endMap(native.Get(),10);
    check(copy::patches(native.Get(),frame).size()==1,"primary copy: foreign non336 mapped resource preserves disjoint pool lease");
    ComPtr<ID3D11Buffer> secondNative;D3D11_BUFFER_DESC nd{};native->GetDesc(&nd);device->CreateBuffer(&nd,&initial,&secondNative);
    claim(src[0],frame);begin(11);copy::beginMap(secondNative.Get(),mapped,sizeof(mapped),336,D3D11_MAP_WRITE_DISCARD,1,frame);
    forward(src,0,1);copy::endMap(native.Get(),11);copy::endMap(secondNative.Get(),1);
    check(copy::patches(native.Get(),frame).empty() && copy::patches(secondNative.Get(),frame).empty(),"primary copy: ambiguous active mapped-base aliases refuse and invalidate both pools");
    copy::forget(secondNative.Get());
    // Destination clear must not erase the queued source of the next merge.
    copy::reset();Node cleared;Dictionary dictionary;dictionary.set(&cleared);cleared.item(0)=record(80);
    claim(cleared.item(0),frame);claim(src[0],frame);begin(1);forward(src,0,1);copy::endMap(native.Get(),1);
    claim(src[1],frame);const auto clearEpoch=copy::g_emissionEpoch;copy::invalidateDictionary(dictionary.ptr());
    check(!copy::g_emissions.count(reinterpret_cast<uintptr_t>(&cleared.item(0))) &&
          copy::g_emissions.count(reinterpret_cast<uintptr_t>(&src[1])) && copy::g_emissionEpoch==clearEpoch,
          "primary copy: destination dictionary clear preserves disjoint queued source owners");
    check(copy::patches(native.Get(),frame).size()==1,"primary copy: CPU node free preserves already-copied GPU certificates");
    mapped[0]=cleared.item(0);begin(2);forward(&cleared.item(0),0,1);copy::endMap(native.Get(),2);
    check(copy::patches(native.Get(),frame).empty(),"primary copy: same-address identical-payload reuse after free cannot inherit source identity");
    dictionary.set(nullptr);const auto calls=copy::stats().clearCalls;copy::invalidateDictionary(dictionary.ptr());
    check(copy::stats().clearCalls==calls+1 && copy::stats().clearFailed==0 && copy::g_emissions.count(reinterpret_cast<uintptr_t>(&src[1])),
          "primary copy: normal empty dictionary clear is witnessed without poisoning unrelated claims");
    dictionary.set(&cleared);uintptr_t cycle=cleared.ptr();std::memcpy(cleared.data,&cycle,8);copy::invalidateDictionary(dictionary.ptr());
    check(copy::g_emissions.empty() && copy::stats().clearFailed==1,"primary copy: malformed dictionary cycle invalidates whole pending source epoch");

    // Native partial-node merge: one prefix goes to the destination's last
    // free slot; two items shift left. Identical payloads cannot merge owners.
    copy::reset();Node destination,source;uintptr_t da[2]={destination.ptr(),destination.ptr()},sa[2]={source.ptr(),source.ptr()};
    destination.links(reinterpret_cast<uintptr_t>(da),7);source.links(reinterpret_cast<uintptr_t>(sa),3);
    for(unsigned i=0;i<3;++i){source.item(i)=record(float(30+i));claim(source.item(i),frame);}
    const auto s0=source.item(0),s1=source.item(1),s2=source.item(2);
    void* plan=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(da),reinterpret_cast<uintptr_t>(sa),frame);
    check(plan!=nullptr && copy::g_emissions.empty(),"primary copy: pre-merge stages claims then clears every original source address");
    destination.item(7)=s0;std::memmove(&source.item(0),&source.item(1),2*336);
    copy::endMergeOpaque(plan,true);
    check(copy::g_emissions.size()==3 && copy::g_emissions.at(reinterpret_cast<uintptr_t>(&source.item(0))).native==s1 &&
          copy::g_emissions.at(reinterpret_cast<uintptr_t>(&source.item(1))).native==s2,
          "primary copy: authoritative partial merge preserves distinct shifted identities");
    mapped[0]=source.item(0);mapped[1]=source.item(1);begin(1);forward(&source.item(0),0,2);copy::endMap(native.Get(),1);
    check(copy::patches(native.Get(),frame).size()==2,"primary copy: relocated merge claims join native copier destination");
    check(copy::g_emissions.count(reinterpret_cast<uintptr_t>(&source.item(2)))==0,"primary copy: shifted old source address cannot alias later reuse");
    source.links(reinterpret_cast<uintptr_t>(sa),9);
    check(copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(da),reinterpret_cast<uintptr_t>(sa),frame)==nullptr && copy::g_emissions.empty(),
          "primary copy: invalid merge count invalidates whole pending-emission epoch");
    // Full nodes insert at HEAD. A later partial node must still fill the
    // preexisting partial TAIL, including the exhausted/freed-node case.
    copy::reset();Node tail,full,partial;uintptr_t d2[2]={tail.ptr(),tail.ptr()},s2a[2]={full.ptr(),partial.ptr()};
    tail.links(reinterpret_cast<uintptr_t>(d2),3);full.links(reinterpret_cast<uintptr_t>(s2a),8);partial.links(reinterpret_cast<uintptr_t>(s2a),2);
    uintptr_t next=partial.ptr(),prev=full.ptr();std::memcpy(full.data,&next,8);std::memcpy(partial.data+8,&prev,8);
    for(unsigned i=0;i<8;++i){full.item(i)=record(float(100+i));claim(full.item(i),frame);}
    for(unsigned i=0;i<2;++i){partial.item(i)=record(float(200+i));claim(partial.item(i),frame);}
    void* mixed=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(d2),reinterpret_cast<uintptr_t>(s2a),frame);
    check(mixed!=nullptr,"primary copy: partial-tail/full-head/partial-source merge planned");
    tail.item(3)=partial.item(0);tail.item(4)=partial.item(1);copy::endMergeOpaque(mixed,true);
    check(copy::g_emissions.size()==10 && copy::g_emissions.count(reinterpret_cast<uintptr_t>(&tail.item(3))) &&
          copy::g_emissions.count(reinterpret_cast<uintptr_t>(&tail.item(4))) && !copy::g_emissions.count(reinterpret_cast<uintptr_t>(&partial.item(0))),
          "primary copy: full head preserves old tail and exhausted partial claims relocate exactly");
    copy::reset();Node planned;Dictionary plannedDictionary;plannedDictionary.set(&planned);planned.item(0)=record(400);claim(planned.item(0),frame);
    uintptr_t emptyDestination[2];emptyDestination[0]=emptyDestination[1]=reinterpret_cast<uintptr_t>(emptyDestination);
    void* pending=copy::beginMergeOpaque(reinterpret_cast<uintptr_t>(emptyDestination),plannedDictionary.anchor(),frame);
    claim(src[1],frame);copy::invalidateDictionary(plannedDictionary.ptr());copy::endMergeOpaque(pending,true);
    check(!copy::g_emissions.count(reinterpret_cast<uintptr_t>(&planned.item(0))) && copy::g_emissions.count(reinterpret_cast<uintptr_t>(&src[1])),
          "primary copy: node free revokes detached overlapping merge plan without erasing unrelated source owners");
    claim(src[0],frame);const auto epoch=copy::g_emissionEpoch;copy::invalidateEmission(0);
    check(copy::g_emissions.empty() && copy::g_emissionEpoch!=epoch,"primary copy: unknown append invalidates source epoch before allocator reuse");
    copy::reset();std::vector<Record> many(copy::kMaxEmissions+1,record(300));
    for(auto& r:many)claim(r,frame);
    check(copy::g_emissions.empty() && copy::stats().overflows==1 && !claim(src[0],frame),"primary copy: capacity overflow poisons all same-frame claims");
    copy::forget(native.Get());copy::reset();runObservers(device,check);
}
}
