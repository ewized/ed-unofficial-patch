#include "../../src/d3d11/frame_generation_ngx.h"
#include "../../src/d3d11/frame_generation_ngx_policy.h"
#include "../../src/d3d11/frame_generation_interop.h"
#include "../../src/common/native_frame_generation.h"
#ifdef EDVR_HAVE_NGX
#include "nvsdk_ngx_defs_dlssg.h"
#endif
#include <cstdio>
#include <atomic>
#include <cstdlib>
#include <map>
#include <string>
#include <limits>
#include <cstring>
#include <climits>

namespace {
unsigned checks=0,failures=0;
void check(bool pass,const char* name){++checks;if(!pass){++failures;std::printf("FAIL %s\n",name);}}
#ifdef EDVR_HAVE_NGX
constexpr auto fail=NVSDK_NGX_Result_FAIL_FeatureNotSupported;
unsigned pathCalls=0;bool pathFixture=false;
NVSDK_NGX_Result pathResult=NVSDK_NGX_Result_Success;
const wchar_t* retainedPath=nullptr;
unsigned evaluations=0;NVSDK_NGX_Result evaluationResult=NVSDK_NGX_Result_Success;
bool initFixture=false;NVSDK_NGX_Parameter* fixtureParameters=nullptr;unsigned allocationCalls=0;
NVSDK_NGX_Result scratchResult=NVSDK_NGX_Result_Success,createResult=NVSDK_NGX_Result_Success;
size_t scratchSize=0;unsigned scratchCalls=0,createCalls=0;
bool capabilityFixture=false,returnCapabilityParameters=true;
NVSDK_NGX_Parameter* capabilityParameters=nullptr;
NVSDK_NGX_Result capabilityResult=NVSDK_NGX_Result_Success;
unsigned capabilityCalls=0,capabilityDestroys=0;
struct Parameters:NVSDK_NGX_Parameter {
    std::map<std::string,unsigned long long> ui;std::map<std::string,float> floats;std::map<std::string,void*> pointers;
    void Set(const char* n,unsigned long long v)override{ui[n]=v;}
    void Set(const char* n,float v)override{floats[n]=v;}
    void Set(const char* n,double v)override{floats[n]=float(v);}
    void Set(const char* n,unsigned v)override{ui[n]=v;}
    void Set(const char* n,int v)override{ui[n]=static_cast<unsigned>(v);}
    void Set(const char* n,ID3D11Resource* v)override{pointers[n]=v;}
    void Set(const char* n,ID3D12Resource* v)override{pointers[n]=v;}
    void Set(const char* n,void* v)override{pointers[n]=v;}
    NVSDK_NGX_Result Get(const char*,unsigned long long*)const override{return fail;}
    NVSDK_NGX_Result Get(const char*,float*)const override{return fail;}
    NVSDK_NGX_Result Get(const char*,double*)const override{return fail;}
    NVSDK_NGX_Result Get(const char* name,unsigned* out)const override{
        const auto it=ui.find(name);if(it==ui.end())return fail;
        *out=static_cast<unsigned>(it->second);return NVSDK_NGX_Result_Success;
    }
    NVSDK_NGX_Result Get(const char* name,int* out)const override{
        unsigned value=0;const auto result=Get(name,&value);*out=static_cast<int>(value);return result;
    }
    NVSDK_NGX_Result Get(const char*,ID3D11Resource**)const override{return fail;}
    NVSDK_NGX_Result Get(const char*,ID3D12Resource**)const override{return fail;}
    NVSDK_NGX_Result Get(const char*,void**)const override{return fail;}
    void Reset()override{ui.clear();floats.clear();pointers.clear();}
};
class ObservedFence final : public ID3D12Fence {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override {return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef() override {return 2;}
    ULONG STDMETHODCALLTYPE Release() override {return 1;}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void**) override {return E_NOTIMPL;}
    UINT64 STDMETHODCALLTYPE GetCompletedValue() override {return value_.load();}
    HRESULT STDMETHODCALLTYPE SetEventOnCompletion(UINT64, HANDLE) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Signal(UINT64 value) override {value_.store(value);return S_OK;}
private:
    std::atomic<UINT64> value_{0};
};
void contextPathLifetime() {
    using namespace edvr;
    FrameGenerationNgxInit init;init.privateNgxDevice=false;init.ngxAlreadyInitialized=true;
    init.featureDirectory=L"feature";init.dataDirectory=L"retained-data";
    NVSDK_NGX_Result result{};pathFixture=true;
    check(frameGenerationNgxTestContextPaths(init,result)==0&&!pathCalls,"borrowed NGX context allocates no retained descriptor");
    init.privateNgxDevice=true;init.ngxAlreadyInitialized=false;pathResult=fail;
    check(frameGenerationNgxTestContextPaths(init,result)==0&&result==fail&&pathCalls==1,"failed private NGX init releases its descriptor");
    pathResult=NVSDK_NGX_Result_Success;
    check(frameGenerationNgxTestContextPaths(init,result)==1&&result==pathResult&&pathCalls==2,"successful private context retains its one descriptor");
    init.privateNgxDevice=false;init.ngxAlreadyInitialized=true;
    check(frameGenerationNgxTestContextPaths(init,result)==1&&pathCalls==2&&retainedPath&&std::wstring(retainedPath)==L"retained-data",
        "borrowed reinitialization leaves the original NGX context paths valid with no extra owner");
    pathFixture=false;
}
void capabilityProbe() {
    using namespace edvr;
    Parameters params;
    params.Set(NVSDK_NGX_Parameter_FrameGeneration_Available,1u);
    params.Set(NVSDK_NGX_Parameter_FrameGeneration_NeedsUpdatedDriver,0u);
    params.Set(NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax,5u);
    FrameGenerationNgxInit init;
    init.device=reinterpret_cast<ID3D12Device*>(uintptr_t(1));
    init.featureDirectory=init.dataDirectory=L"probe";
    init.ngxAlreadyInitialized=true;
    capabilityFixture=true;capabilityParameters=&params;pathFixture=true;
    const auto priorPaths=pathCalls,priorAllocations=allocationCalls,priorScratch=scratchCalls;
    const auto priorCreate=createCalls,priorEvaluations=evaluations;
    auto probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&probe.knownMaximumMultiplier==6&&probe.lastNgxResult==uint32_t(NVSDK_NGX_Result_Success)&&pathCalls==priorPaths,
        "borrowed capability probe reports max5 as 6x without initializing another context");
    params.ui.erase(NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax);
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&probe.knownMaximumMultiplier==2,
        "actual capability reader permits only 2x when the legacy maximum is absent");
    params.Set(NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax,UINT_MAX);
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.knownMaximumMultiplier==kNativeFgMaxMultiplier,
        "actual SDK maximum clamps before addition can overflow");
    params.Set(NVSDK_NGX_Parameter_FrameGeneration_Available,0u);
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&probe.knownMaximumMultiplier==1,"unavailable hardware reports known unsupported");
    params.Set(NVSDK_NGX_Parameter_FrameGeneration_Available,1u);
    params.Set(NVSDK_NGX_Parameter_FrameGeneration_NeedsUpdatedDriver,1u);
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&probe.knownMaximumMultiplier==1,"required driver update reports known unsupported");
    params.ui.erase(NVSDK_NGX_Parameter_FrameGeneration_NeedsUpdatedDriver);
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&!probe.knownMaximumMultiplier&&probe.lastNgxResult==uint32_t(fail),
        "failed required driver query leaves capability unknown");
    params.ui.erase(NVSDK_NGX_Parameter_FrameGeneration_Available);
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&!probe.knownMaximumMultiplier&&probe.lastNgxResult==uint32_t(fail),
        "failed availability query retains context ownership and leaves maximum unknown");
    capabilityResult=fail;
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&!probe.knownMaximumMultiplier&&probe.lastNgxResult==uint32_t(fail),
        "failed capability fetch retains borrowed context and destroys a returned parameter object");
    capabilityResult=NVSDK_NGX_Result_Success;returnCapabilityParameters=false;
    const auto destroysBefore=capabilityDestroys;
    init.ngxAlreadyInitialized=false;init.privateNgxDevice=true;
    probe=frameGenerationNgxQueryCapability(init);
    check(probe.contextInitialized&&!probe.knownMaximumMultiplier&&pathCalls==priorPaths+1&&capabilityDestroys==destroysBefore,
        "private init success is retained even when successful caps fetch returns null");
    pathResult=fail;
    const auto queriesBefore=capabilityCalls;
    probe=frameGenerationNgxQueryCapability(init);
    check(!probe.contextInitialized&&!probe.knownMaximumMultiplier&&probe.lastNgxResult==uint32_t(fail)&&capabilityCalls==queriesBefore,
        "private init failure reports unknown and never reads capabilities");
    pathResult=NVSDK_NGX_Result_Success;
    init.ngxAlreadyInitialized=true;
    probe=frameGenerationNgxQueryCapability(init);
    check(!probe.contextInitialized&&!probe.knownMaximumMultiplier&&capabilityCalls==queriesBefore&&pathCalls==priorPaths+2,
        "ambiguous context ownership is refused before NGX initialization");
    check(capabilityCalls==capabilityDestroys+1,
        "every returned capability parameter object is destroyed exactly once including failed queries");
    check(allocationCalls==priorAllocations&&scratchCalls==priorScratch&&createCalls==priorCreate&&evaluations==priorEvaluations,
        "capability probe performs no feature parameter allocation, scratch query, creation or evaluation");
    // The sentinel device would fault if the probe touched queues or textures.
    capabilityFixture=false;capabilityParameters=nullptr;returnCapabilityParameters=true;pathFixture=false;
}
void lateObservation() {
    using namespace edvr;
    ObservedFence fence;
    fence.Signal(1);
    auto complete=frameGenerationNgxTestTimedTicket(&fence);
    check(complete.poll()==FrameGenerationNgxCompletion::Stale&&complete.poll()==FrameGenerationNgxCompletion::Stale,
        "late CPU observer retires a fenced stale ticket without latching a timeout");
    fence.Signal(0);
    auto pending=frameGenerationNgxTestTimedTicket(&fence);
    check(pending.poll()==FrameGenerationNgxCompletion::Expired,"an expired and still pending fence remains terminal");
    fence.Signal(1);
    check(pending.poll()==FrameGenerationNgxCompletion::Expired,"later completion cannot erase a previously observed pending timeout");
    fence.Signal(UINT64_MAX);
    check(complete.poll()==FrameGenerationNgxCompletion::DeviceRemoved,"a removed device cannot masquerade as stale pixels");
}
void coupledInputRing(){
    using namespace edvr;
    // Producer ring ownership, NGX input pins and output's independent original
    // source pins. All three NGX slots can be retained by output tickets even
    // after their GPU work has completed.
    std::shared_ptr<void> producer[3],ngx[3],output[3];
    const uint64_t values[3]={11,12,13};
    for(unsigned i=0;i<3;++i){producer[i]=std::make_shared<unsigned>(i);ngx[i]=producer[i];output[i]=producer[i];}
    const auto reusable=[&](unsigned i,uint64_t outputDone){
        return fg_interop::reusable(unsigned(producer[i].use_count()),1,1,false,true,outputDone,20+i);
    };
    for(unsigned i=0;i<3;++i)check(!reusable(i,23),"three-slot ring blocks while NGX and output both pin original source");
    check(FrameGenerationNgx::testCollectInputs(13,values,0,ngx),"actual completed slot collector runs without another source submit");
    for(unsigned i=0;i<3;++i){
        check(!ngx[i]&&output[i]==producer[i]&&producer[i].use_count()==2,
            "NGX completion releases its pin but output independently retains exact original source");
        check(!reusable(i,19),"unfinished final HUD fence still prevents producer reuse");
    }
    const auto collectOutput=[&](uint64_t done){
        for(unsigned i=0;i<3;++i)if(fg_interop::complete(done,20+i))output[i].reset();
    };
    collectOutput(19);
    for(unsigned i=0;i<3;++i)check(output[i]==producer[i]&&!reusable(i,19),
        "output collector retains original source while final HUD fence is pending");
    collectOutput(23);
    for(unsigned i=0;i<3;++i)check(!output[i]&&reusable(i,23),
        "final HUD completion and independent pin release restore all three producer slots");
    // A partial completion releases only completed inputs. Device removal,
    // expiration and zero/unfenced values must preserve all ownership.
    for(unsigned i=0;i<3;++i)ngx[i]=producer[i];
    check(FrameGenerationNgx::testCollectInputs(11,values,0,ngx)&&!ngx[0]&&ngx[1]&&ngx[2],
        "partial fence completion retains later NGX source inputs");
    for(unsigned i=0;i<3;++i)ngx[i]=producer[i];
    check(!FrameGenerationNgx::testCollectInputs(UINT64_MAX,values,0,ngx)&&ngx[0]&&ngx[1]&&ngx[2],
        "device-removed fence sentinel quarantines every input pin");
    check(!FrameGenerationNgx::testCollectInputs(13,values,2,ngx)&&ngx[0]&&ngx[1]&&ngx[2],
        "expired slot leaves quarantine and every original pin intact");
    const uint64_t unfenced[3]{};
    check(FrameGenerationNgx::testCollectInputs(13,unfenced,0,ngx)&&ngx[0]&&ngx[1]&&ngx[2],
        "unfenced accepted inputs cannot be released by completed-slot collector");
}
void terminalInputRetirement() {
    using namespace edvr;
    ObservedFence completion;
    const auto preparation = std::make_shared<unsigned>(1);
    std::shared_ptr<void> input = preparation;

    completion.Signal(1);
    check(!FrameGenerationNgx::testDrainInput(&completion, 2, false, true, input) && input == preparation,
        "expired NGX input remains pinned while the required terminal fence is pending");
    completion.Signal(2);
    check(FrameGenerationNgx::testDrainInput(&completion, 2, false, true, input) && !input,
        "fenced terminal cleanup releases prep even while an expired output ticket survives");

    input = preparation;
    check(!FrameGenerationNgx::testDrainInput(nullptr, 2, false, false, input) && input == preparation,
        "a required but missing completion fence retains preparation inputs");
    check(!FrameGenerationNgx::testDrainInput(&completion, 2, true, false, input) && input == preparation,
        "earlier fence completion cannot retire accepted unfenced work");
    completion.Signal(UINT64_MAX);
    check(!FrameGenerationNgx::testDrainInput(&completion, 2, false, false, input) && input == preparation,
        "the device-removal fence sentinel retains preparation inputs");
}
void qualificationRetirement() {
    using namespace edvr;
    using Fault = FrameGenerationNgxQualificationFixture::Fault;
    ObservedFence evaluation, readback;
    const auto observe = [&](Fault fault = Fault::None) {
        return FrameGenerationNgx::testQualificationReset(&evaluation, &readback, {fault});
    };
    const auto refused = [](const FrameGenerationNgxQualificationObservation& result) {
        return !result.reset && result.sequence == 12 && result.history == 8 &&
            result.preservedSlots && !result.retiredInputs && result.completed == 0;
    };
    evaluation.Signal(6);
    readback.Signal(4);
    check(refused(observe()), "a complete readback cannot replace the terminal NGX evaluation fence");
    evaluation.Signal(7);
    readback.Signal(3);
    check(refused(observe()), "terminal NGX completion still waits for the registered pixel readback");
    readback.Signal(UINT64_MAX);
    check(refused(observe()), "readback removal sentinel cannot reset native history");
    readback.Signal(4);
    evaluation.Signal(UINT64_MAX);
    check(refused(observe()), "evaluation removal sentinel cannot reset native history");
    evaluation.Signal(7);

    check(refused(observe(Fault::WrongOwner)), "another thread cannot reset the owning NGX backend");
    check(refused(observe(Fault::WrongEvaluation)), "another evaluation fence cannot authorize reset");
    check(refused(observe(Fault::WrongSequence)) && refused(observe(Fault::WrongGeneration)),
        "a receipt for an old synthetic source or history cannot reset a live backend");
    check(refused(observe(Fault::ReusedSlot)), "a stale receipt cannot match a reused evaluation slot");
    check(refused(observe(Fault::Expired)), "an expired slot cannot authorize live reuse");
    check(refused(observe(Fault::PinnedLatest)) && refused(observe(Fault::PinnedEarlier)),
        "every synthetic ticket and downstream owner must release its slot pin before reset");
    check(refused(observe(Fault::Unsafe)), "accepted unfenced work blocks same-handle restart");
    check(refused(observe(Fault::MissingReadback)), "an unbound proof readback cannot restart a backend");

    const auto ready = observe();
    check(ready.reset && ready.repeatRefused && ready.sequence == 0 && ready.history == 0 &&
        ready.preservedSlots && ready.retiredInputs && ready.completed == 2,
        "fenced sole-owner reset retires the original input pins once while preserving queue and slot counters");
    const uint32_t expected = fg_ngx::kResetFirstSource | fg_ngx::kResetCaller | fg_ngx::kResetGenerationChanged;
    check(ready.firstLiveResetReasons == expected,
        "the next real sequence may start below the synthetic sequence and receives native reset flags");
}
struct FlagTrace {unsigned initializations[2]{};uintptr_t pointer[2][edvr::fg_ngx::kMaxGenerated]{};bool allAllowed=true;};
FlagTrace recordFlags(bool shared,bool reused,int leftWrite,int rightWrite,bool laterTrue=false,unsigned multiplier=4){
    using namespace edvr;using namespace edvr::fg_ngx;FlagTrace trace;
    for(unsigned eye=0;eye<2;++eye){
        uint8_t flags[kMaxGenerated][4]{};SuppressionState states[kMaxGenerated];
        for(auto& state:states)state=reused?SuppressionState::CopySource:SuppressionState::CopyDestination;
        Parameters params;NVSDK_NGX_DLSSG_Opt_Eval_Params options[kMaxGenerated]{};
        for(unsigned i=0;i<generatedCount(multiplier);++i){
            const unsigned owner=suppressionOwner(shared,i);
            prepareSuppressionFlag(shared,i,reused,
                [&](SuppressionState a,SuppressionState b){check(states[owner]==a,"production flag command plan has correct before-state");states[owner]=b;},
                [&]{++trace.initializations[eye];for(auto& byte:flags[owner])byte=255;});
            check(states[owner]==SuppressionState::UnorderedAccess,"flag reaches UAV before evaluation");
            trace.pointer[eye][i]=uintptr_t(0x1000+eye*0x10000+owner*0x100);
            auto* resource=reinterpret_cast<ID3D12Resource*>(trace.pointer[eye][i]);
            check(frameGenerationNgxTestEvaluation(multiplier,i+1,&params,&options[i],resource)&&
                params.pointers[NVSDK_NGX_DLSSG_Parameter_OutputDisableInterpolation]==resource,
                "actual official evaluation adapter binds planned flag identity");
            const int driverWrite=eye==0?leftWrite:rightWrite;
            if(i==0&&driverWrite>=0){for(auto& byte:flags[owner])byte=0;flags[owner][0]=uint8_t(driverWrite);}
            if(laterTrue&&eye==0&&i==1)flags[owner][0]=1;
            trace.allAllowed=trace.allAllowed&&suppressionAllows(flags[owner]);
            states[owner]=SuppressionState::CopySource; // production fenced readback's final state
        }
    }
    return trace;
}
#endif
}
#ifdef EDVR_HAVE_NGX
// Link-time CPU substitutes. Bootstrap/resource allocation functions abort if
// any fixture accidentally attempts real NGX setup. No NGX library is linked.
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_Init_with_ProjectID(const char*,NVSDK_NGX_EngineType,const char*,const wchar_t* data,ID3D12Device*,const NVSDK_NGX_FeatureCommonInfo*,NVSDK_NGX_Version){
    if(!pathFixture)std::abort();++pathCalls;if(pathResult==NVSDK_NGX_Result_Success)retainedPath=data;return pathResult;
}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_GetCapabilityParameters(NVSDK_NGX_Parameter** out){
    if(!capabilityFixture)std::abort();++capabilityCalls;
    *out=returnCapabilityParameters?capabilityParameters:nullptr;return capabilityResult;
}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_AllocateParameters(NVSDK_NGX_Parameter** out){
    if(!initFixture)std::abort();++allocationCalls;*out=fixtureParameters;return NVSDK_NGX_Result_Success;
}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_DestroyParameters(NVSDK_NGX_Parameter* params){
    if(!capabilityFixture||params!=capabilityParameters)std::abort();
    ++capabilityDestroys;return NVSDK_NGX_Result_Success;
}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_GetScratchBufferSize(NVSDK_NGX_Feature feature,const NVSDK_NGX_Parameter* p,size_t* out){
    if(!initFixture||feature!=NVSDK_NGX_Feature_FrameGeneration||p!=fixtureParameters)std::abort();
    ++scratchCalls;*out=scratchSize;return scratchResult;
}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_CreateFeature(ID3D12GraphicsCommandList*,NVSDK_NGX_Feature feature,NVSDK_NGX_Parameter* p,NVSDK_NGX_Handle** out){
    if(!initFixture||feature!=NVSDK_NGX_Feature_FrameGeneration||p!=fixtureParameters)std::abort();
    ++createCalls;*out=NVSDK_NGX_SUCCEED(createResult)?reinterpret_cast<NVSDK_NGX_Handle*>(1):nullptr;return createResult;
}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_ReleaseFeature(NVSDK_NGX_Handle*){std::abort();}
NVSDK_NGX_Result NVSDK_CONV NVSDK_NGX_D3D12_EvaluateFeature_C(ID3D12GraphicsCommandList*,const NVSDK_NGX_Handle*,const NVSDK_NGX_Parameter*,PFN_NVSDK_NGX_ProgressCallback_C){++evaluations;return evaluationResult;}
void NVSDK_CONV NVSDK_NGX_Parameter_SetUI(NVSDK_NGX_Parameter* p,const char* n,unsigned v){p->Set(n,v);}
void NVSDK_CONV NVSDK_NGX_Parameter_SetF(NVSDK_NGX_Parameter* p,const char* n,float v){p->Set(n,v);}
void NVSDK_CONV NVSDK_NGX_Parameter_SetVoidPointer(NVSDK_NGX_Parameter* p,const char* n,void* v){p->Set(n,v);}
void NVSDK_CONV NVSDK_NGX_Parameter_SetD3d12Resource(NVSDK_NGX_Parameter* p,const char* n,ID3D12Resource* v){p->Set(n,v);}
#endif

int main(){
    using namespace edvr;using namespace edvr::fg_ngx;
    FrameGenerationNgx untouched;check(!untouched.status().initialized,"default backend creates no device");
    check(untouched.collect(),"cold OFF collection creates no backend");
    const auto coldProbe=frameGenerationNgxQueryCapability({});
    check(!coldProbe.contextInitialized&&!coldProbe.knownMaximumMultiplier,
        "capability probe without a device or context ownership stays unknown");
#ifdef EDVR_HAVE_NGX
    contextPathLifetime();capabilityProbe();lateObservation();coupledInputRing();terminalInputRetirement();qualificationRetirement();
    for (const auto mode : {FrameGenerationNgxCreationMode::GenericScratchQuery,
                           FrameGenerationNgxCreationMode::OfficialFgHelper}) {
        FrameGenerationNgx backend;
        FrameGenerationNgxInit init;
        init.device = reinterpret_cast<ID3D12Device*>(uintptr_t(1));
        init.width = init.guideWidth = 1280; init.height = init.guideHeight = 720;
        init.featureDirectory = init.dataDirectory = L".";
        init.ngxAlreadyInitialized = true; init.creationMode = mode; init.uiRecomposition = true;
        const auto priorAllocations = allocationCalls, priorPaths = pathCalls;
        check(!backend.initialize(init) && backend.status().failure == FrameGenerationNgxFailure::InvalidConfiguration &&
            allocationCalls == priorAllocations && pathCalls == priorPaths && backend.drain(0),
            "public initialization rejects UI recomposition before touching a device or NGX context");
    }
#endif
    check(generatedCount(2)==1&&generatedCount(3)==2&&generatedCount(4)==3&&generatedCount(5)==4&&generatedCount(6)==5&&
        generatedCount(kNativeFgMaxMultiplier)==kNativeFgMaxMultiplier-1&&
        !generatedCount(0)&&!generatedCount(1)&&!generatedCount(kNativeFgMaxMultiplier+1)&&!generatedCount(UINT_MAX),
        "fixed multipliers accept 2x through the phase mask ceiling");
    check(nativeFgSelection("5x").multiplier==5&&nativeFgSelection("6X").multiplier==6&&
        nativeFgSelection("32x").multiplier==kNativeFgMaxMultiplier&&nativeFgSelection("aUtO").automatic,
        "generic decimal multipliers and case-insensitive suffix preserve setting interpretation");
    for(const auto invalid:{"", "x", "0x", "1x", "33x", "-2x", "+2x", "2.5x", " 5x", "5x ", "5xx",
        "4294967296x", "18446744073709551616x"})
        check(!nativeFgSelection(invalid).enabled(),"malformed or overflowing multiplier stays disabled");
    const std::string saved="06X";
    check(nativeFgSelection(saved).multiplier==6&&saved=="06X","selection parses decimal without rewriting saved case or digits");
    for(unsigned maximum:{0u,1u})
        check(nativeFgOptionEnabled("oFf",maximum)&&!nativeFgOptionEnabled("Auto",maximum)&&
            !nativeFgOptionEnabled("2x",maximum)&&!nativeFgOptionEnabled("5x",maximum),
            "unknown and unavailable capability enable only Off");
    check(nativeFgOptionEnabled("Auto",2)&&nativeFgOptionEnabled("5x",5)&&!nativeFgOptionEnabled("6x",5)&&
        nativeFgOptionEnabled("6X",6)&&nativeFgOptionEnabled("32x",UINT_MAX)&&!nativeFgOptionEnabled("33x",UINT_MAX),
        "option eligibility respects reported capacity and the common ceiling");
    check(kNativeFgMaxMultiplier==std::numeric_limits<uint32_t>::digits&&
        edvrFgFullPhaseMask(kNativeFgMaxMultiplier)==UINT32_MAX&&
        edvrFgFullPhaseMask(kNativeFgMaxMultiplier-1)==(UINT32_MAX>>1)&&
        !edvrFgFullPhaseMask(kNativeFgMaxMultiplier+1)&&!edvrFgFullPhaseMask(UINT_MAX),
        "production phase mask handles the uint32 ceiling and adjacent invalid counts without overflow");
    check(edvrFgBatchPhases(kNativeFgMaxMultiplier,kMaxGenerated,UINT32_MAX)&&
        !edvrFgBatchPhases(kNativeFgMaxMultiplier,kMaxGenerated,UINT32_MAX>>1)&&
        !edvrFgBatchPhases(kNativeFgMaxMultiplier+1,kNativeFgMaxMultiplier,UINT32_MAX),
        "maximum generated count requires every production phase bit and rejects a count beyond the ceiling");
    check(supported(2,true,false,1)&&!supported(4,true,false,1)&&supported(4,true,false,3),"capability limits have no silent downgrade");
    check(!supported(3,true,false,1)&&supported(3,true,false,2)&&!supported(4,true,false,2),
        "3x requires capacity for two generated frames and never degrades to 2x");
    check(capability(false,false,false,false,0).maximumMultiplier==0,"unqueried capability remains unknown");
    check(capability(true,false,false,false,0).maximumMultiplier==1&&capability(true,true,true,true,3).maximumMultiplier==1,
        "unsupported device or required driver update disables selectable multipliers");
    check(capability(true,true,false,false,0).maximumGenerated==1&&capability(true,true,false,false,0).maximumMultiplier==2,
        "missing legacy multi-frame capability permits precisely 2x");
    check(capability(true,true,false,true,0).maximumMultiplier==1&&capability(true,true,false,true,2).maximumMultiplier==3&&
        capability(true,true,false,true,5).maximumMultiplier==6&&
        capability(true,true,false,true,kMaxGenerated).maximumMultiplier==kNativeFgMaxMultiplier&&
        capability(true,true,false,true,kMaxGenerated+1).maximumMultiplier==kNativeFgMaxMultiplier&&
        capability(true,true,false,true,99).maximumMultiplier==kNativeFgMaxMultiplier&&
        capability(true,true,false,true,UINT_MAX).maximumMultiplier==kNativeFgMaxMultiplier,
        "known maximum clamps to the common ceiling before overflow");
    check(supported(5,true,false,4)&&!supported(6,true,false,4)&&supported(6,true,false,5)&&
        supported(kNativeFgMaxMultiplier,true,false,kMaxGenerated)&&
        !supported(kNativeFgMaxMultiplier+1,true,false,UINT_MAX),"extended capacity never silently downgrades a fixed multiplier");
    check(!supported(2,false,false,3)&&!supported(4,true,true,3),"unavailable and old driver refuse");
    check(!completed(UINT64_MAX,1)&&!completed(0,1)&&completed(7,7),"device-removed sentinel is not completion");
    check(!reusable(6,7,1)&&!reusable(7,7,2)&&reusable(7,7,1),"GPU and consumer leases both gate reuse");
    check(timedOut(2100,100,2000)&&!timedOut(2099,100,2000),"bounded timeout boundary");
    check(resetHistory(0,1,0,1,false)&&resetHistory(1,3,1,1,false)&&resetHistory(1,2,1,2,false),"first gap and generation reset");
    check(!resetHistory(1,2,1,1,false)&&resetHistory(1,2,1,1,true),"continuous history and caller reset");
    check(resetHistoryReasons(0,1,0,1,true)==(kResetFirstSource|kResetGenerationChanged|kResetCaller)&&resetHistoryReasons(1,2,1,1,false)==0,"reset reason metadata distinguishes first source from continuous history");
    const uint8_t sentinelBytes[4]={255,255,255,255},disabled[4]={1,0,0,0},allowed[4]={0,255,255,255};
    check(!suppressionAllows(sentinelBytes)&&!suppressionAllows(disabled)&&suppressionAllows(allowed)&&!suppressionAllows(nullptr),"raw diagnostics never turn sentinel or nonzero suppression into permission");
    float identity[4][4]{};for(unsigned i=0;i<4;++i)identity[i][i]=1;
    check(inversePair(identity,identity),"matrix inverse identity");identity[0][0]=std::numeric_limits<float>::quiet_NaN();
    check(!inversePair(identity,identity),"nonfinite camera refuses");
    FrameGenerationNgxTicket empty;check(empty.poll()==FrameGenerationNgxCompletion::Empty,"empty ticket is not output");
    FrameGenerationNgxSuppressionSnapshot raw;raw.fenced=true;check(!empty.suppressionSnapshot(raw)&&!raw.fenced,"raw snapshot cannot claim an absent completion fence");
#ifdef EDVR_HAVE_NGX
    Parameters p;NVSDK_NGX_DLSSG_Opt_Eval_Params storage{};storage.jitterOffset[0]=.125f;storage.mvecScale[0]=-2.f;
    check(frameGenerationNgxTestEvaluation(2,1,&p,&storage),"2x calls actual official SDK evaluation adapter");
    check(p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameCount]==1&&p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameIndex]==1,"actual SDK adapter count1 index1");
    check(p.pointers[NVSDK_NGX_DLSSG_Parameter_CameraViewToClip]==storage.cameraViewToClip&&p.pointers[NVSDK_NGX_DLSSG_Parameter_PrevClipToClip]==storage.prevClipToClip,"matrix pointers refer to persistent owner storage");
    check(p.floats[NVSDK_NGX_DLSSG_Parameter_JitterOffsetX]==.125f&&p.floats[NVSDK_NGX_DLSSG_Parameter_MvecScaleX]==-2.f,"jitter and signed motion scale preserved");
    check(p.pointers[NVSDK_NGX_DLSSG_Parameter_Backbuffer]==reinterpret_cast<void*>(1)&&p.pointers[NVSDK_NGX_DLSSG_Parameter_Depth]==reinterpret_cast<void*>(2)&&p.pointers[NVSDK_NGX_DLSSG_Parameter_MVecs]==reinterpret_cast<void*>(3),"paired color depth motion bound");
    check(p.pointers[NVSDK_NGX_DLSSG_Parameter_OutputInterpolated]==reinterpret_cast<void*>(4)&&p.pointers[NVSDK_NGX_DLSSG_Parameter_OutputDisableInterpolation]==reinterpret_cast<void*>(5),"output and suppression buffer both bound");
    FrameGenerationNgxEye worldEye;
    check(frameGenerationNgxTestEvaluation(2,1,&p,&storage,nullptr,nullptr,&worldEye),
        "HUD-free world eye evaluates without auxiliary recomposition planes");
    FrameGenerationNgxEye recompositionEye;
    recompositionEye.hudless=reinterpret_cast<ID3D12Resource*>(6);
    auto beforeRecomposition=evaluations;
    check(!frameGenerationNgxTestEvaluation(2,1,&p,&storage,nullptr,nullptr,&recompositionEye)&&evaluations==beforeRecomposition,
        "HUD-less recomposition input is refused before NGX evaluation");
    recompositionEye.hudless=nullptr;recompositionEye.ui=reinterpret_cast<ID3D12Resource*>(7);
    beforeRecomposition=evaluations;
    check(!frameGenerationNgxTestEvaluation(2,1,&p,&storage,nullptr,nullptr,&recompositionEye)&&evaluations==beforeRecomposition,
        "UI recomposition input is refused before NGX evaluation");
    recompositionEye.hudless=reinterpret_cast<ID3D12Resource*>(6);
    beforeRecomposition=evaluations;
    check(!frameGenerationNgxTestEvaluation(2,1,&p,&storage,nullptr,nullptr,&recompositionEye)&&evaluations==beforeRecomposition,
        "paired HUD-less and UI inputs are refused before NGX evaluation");
    // Rejected inputs cannot seed SDK state; exercise reuse of stale bindings explicitly.
    p.pointers[NVSDK_NGX_DLSSG_Parameter_HUDLess]=recompositionEye.hudless;
    p.pointers[NVSDK_NGX_DLSSG_Parameter_UI]=recompositionEye.ui;
    p.pointers[NVSDK_NGX_DLSSG_Parameter_UIAlpha]=reinterpret_cast<void*>(8);
    p.ui[NVSDK_NGX_DLSSG_Parameter_HUDLessSubrectWidth]=p.ui[NVSDK_NGX_DLSSG_Parameter_UISubrectWidth]=1280;
    p.ui[NVSDK_NGX_DLSSG_Parameter_HUDLessSubrectHeight]=p.ui[NVSDK_NGX_DLSSG_Parameter_UISubrectHeight]=720;
    storage.hudLessSubrectSize={1280,720};storage.uiSubrectSize={1280,720};
    check(frameGenerationNgxTestEvaluation(2,1,&p,&storage)&&
        p.pointers[NVSDK_NGX_DLSSG_Parameter_HUDLess]==nullptr&&p.pointers[NVSDK_NGX_DLSSG_Parameter_UI]==nullptr&&
        p.pointers[NVSDK_NGX_DLSSG_Parameter_UIAlpha]==nullptr&&
        p.ui[NVSDK_NGX_DLSSG_Parameter_HUDLessSubrectWidth]==0&&p.ui[NVSDK_NGX_DLSSG_Parameter_HUDLessSubrectHeight]==0&&
        p.ui[NVSDK_NGX_DLSSG_Parameter_UISubrectWidth]==0&&p.ui[NVSDK_NGX_DLSSG_Parameter_UISubrectHeight]==0,
        "world-only evaluation clears optional UI resources and extents");
    for(unsigned index=1;index<=2;++index){
        check(frameGenerationNgxTestEvaluation(3,index,&p,&storage),"3x indexed evaluation succeeds");
        check(p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameCount]==2&&p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameIndex]==index,
            "3x writes two generated frames and the exact SDK phase index");
    }
    for(unsigned index=1;index<=3;++index){
        check(frameGenerationNgxTestEvaluation(4,index,&p,&storage),"4x indexed evaluation succeeds");
        check(p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameCount]==3&&p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameIndex]==index,"actual SDK adapter count3 indexed1..3");
    }
    for(unsigned multiplier:{5u,6u,kNativeFgMaxMultiplier}){
        const unsigned count=multiplier-1;
        for(unsigned index=1;index<=count;++index){
            check(frameGenerationNgxTestEvaluation(multiplier,index,&p,&storage),
                "extended multiplier evaluates every SDK index including the last");
            check(p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameCount]==count&&
                p.ui[NVSDK_NGX_DLSSG_Parameter_MultiFrameIndex]==index,
                "actual SDK adapter writes the full extended count and exact phase index");
        }
    }
    check(p.ui.count(NVSDK_NGX_DLSSG_Parameter_BackbufferFrameID)==0,
        "all supported evaluations leave the optional backbuffer frame ID unset");
    const auto before=evaluations;check(!frameGenerationNgxTestEvaluation(4,0,&p,&storage)&&!frameGenerationNgxTestEvaluation(4,4,&p,&storage)&&
        !frameGenerationNgxTestEvaluation(3,3,&p,&storage)&&!frameGenerationNgxTestEvaluation(5,5,&p,&storage)&&
        !frameGenerationNgxTestEvaluation(6,6,&p,&storage)&&!frameGenerationNgxTestEvaluation(kNativeFgMaxMultiplier,kNativeFgMaxMultiplier,&p,&storage)&&
        !frameGenerationNgxTestEvaluation(kNativeFgMaxMultiplier+1,1,&p,&storage)&&!frameGenerationNgxTestEvaluation(UINT_MAX,1,&p,&storage)&&
        evaluations==before,"malformed modes and indices never evaluate");
    evaluationResult=fail;check(!frameGenerationNgxTestEvaluation(2,1,&p,&storage),"NGX failure never reports evaluation success");
    check(uint32_t(NVSDK_NGX_Result_FAIL_PlatformError)==0xbad00002&&uint32_t(NVSDK_NGX_Result_FAIL_FeatureNotSupported)==0xbad00001,"PlatformError is distinct from unsupported hardware");
    initFixture=true;fixtureParameters=&p;scratchResult=NVSDK_NGX_Result_FAIL_PlatformError;scratchSize=0;scratchCalls=createCalls=0;
    auto trace=FrameGenerationNgx::testFeaturePreparation();
    check(trace.failed&&trace.failedInitStage==FrameGenerationNgxInitStage::ScratchQuery&&trace.failedInitEye==0,"actual preparation latches scratch-query failure stage");
    check(scratchCalls==1&&createCalls==0&&trace.creation[0].scratchCalled&&!trace.creation[0].createCalled&&trace.creation[0].scratchResult==0xbad00002,"failed scratch query is recorded and never silently ignored");
    scratchResult=NVSDK_NGX_Result_Success;createResult=NVSDK_NGX_Result_FAIL_PlatformError;scratchCalls=createCalls=0;
    trace=FrameGenerationNgx::testFeaturePreparation(1);
    check(trace.failed&&trace.failedInitStage==FrameGenerationNgxInitStage::FeatureCreate&&trace.failedInitEye==1,"actual preparation distinguishes feature-create failure");
    check(scratchCalls==1&&createCalls==1&&trace.creation[1].scratchResult==1&&trace.creation[1].scratchBytes==0&&trace.creation[1].createCalled&&trace.creation[1].createResult==0xbad00002&&!trace.creation[1].handleReturned,"successful zero scratch reaches create and preserves its result");
    createResult=NVSDK_NGX_Result_Success;scratchCalls=createCalls=0;
    p.ui[NVSDK_NGX_DLSSG_Parameter_UserInterfaceRecompositionEnabled]=1;
    trace=FrameGenerationNgx::testFeaturePreparation();
    check(!trace.failed&&trace.creation[0].createCalled&&trace.creation[0].handleReturned&&trace.creation[0].createResult==1,"actual feature helper success records a returned handle");
    check(p.ui.count(NVSDK_NGX_DLSSG_Parameter_UserInterfaceRecompositionEnabled)==1&&
        p.ui[NVSDK_NGX_DLSSG_Parameter_UserInterfaceRecompositionEnabled]==0,
        "generic feature creation explicitly disables UI recomposition");
    scratchSize=64;scratchCalls=createCalls=0;trace=FrameGenerationNgx::testFeaturePreparation();
    check(trace.failed&&trace.failedInitStage==FrameGenerationNgxInitStage::ScratchAllocate&&trace.creation[0].scratchBytes==64&&createCalls==0,"nonzero required scratch cannot be skipped without an allocation");
    scratchResult=NVSDK_NGX_Result_FAIL_PlatformError;createResult=NVSDK_NGX_Result_FAIL_PlatformError;scratchCalls=createCalls=0;
    trace=FrameGenerationNgx::testFeaturePreparation(0,FrameGenerationNgxCreationMode::OfficialFgHelper);
    check(trace.failed&&trace.failedInitStage==FrameGenerationNgxInitStage::FeatureCreate&&scratchCalls==0&&createCalls==1&&!trace.creation[0].scratchCalled&&trace.creation[0].createResult==0xbad00002,"explicit official-helper route never queries scratch and create failure remains fatal");
    createResult=NVSDK_NGX_Result_Success;scratchCalls=createCalls=0;
    p.ui[NVSDK_NGX_DLSSG_Parameter_UserInterfaceRecompositionEnabled]=1;
    trace=FrameGenerationNgx::testFeaturePreparation(0,FrameGenerationNgxCreationMode::OfficialFgHelper);
    check(!trace.failed&&scratchCalls==0&&createCalls==1&&!trace.creation[0].scratchCalled&&trace.creation[0].scratchResult==0&&trace.creation[0].handleReturned,"direct helper success never converts an uncalled scratch query into success");
    check(p.ui.count(NVSDK_NGX_DLSSG_Parameter_UserInterfaceRecompositionEnabled)==1&&
        p.ui[NVSDK_NGX_DLSSG_Parameter_UserInterfaceRecompositionEnabled]==0,
        "official helper feature creation explicitly disables UI recomposition");
    scratchResult=NVSDK_NGX_Result_Success;scratchSize=0;
    const FrameGenerationNgxCreationMode creationModes[]={
        FrameGenerationNgxCreationMode::GenericScratchQuery,FrameGenerationNgxCreationMode::OfficialFgHelper};
    for(const auto mode:creationModes){
        allocationCalls=scratchCalls=createCalls=0;
        trace=FrameGenerationNgx::testFeaturePreparation(0,mode,true);
        check(trace.failed&&trace.failure==FrameGenerationNgxFailure::InvalidConfiguration,
            mode==FrameGenerationNgxCreationMode::GenericScratchQuery?
                "generic feature creation refuses requested UI recomposition":
                "official helper feature creation refuses requested UI recomposition");
        check(allocationCalls==0&&scratchCalls==0&&createCalls==0&&!trace.creation[0].scratchCalled&&
            !trace.creation[0].createCalled&&!trace.creation[0].handleReturned,
            "rejected UI recomposition never allocates parameters, queries scratch or creates a feature");
    }
    createResult=NVSDK_NGX_Result_FAIL_ScratchBufferTooSmall;scratchCalls=createCalls=0;
    trace=FrameGenerationNgx::testFeaturePreparation(0,FrameGenerationNgxCreationMode::OfficialFgHelper);
    check(trace.failed&&trace.failedInitStage==FrameGenerationNgxInitStage::FeatureCreate&&trace.creation[0].createResult==0xbad00006&&scratchCalls==0&&createCalls==1,"direct helper still refuses a real required-scratch creation error");
    initFixture=false;fixtureParameters=nullptr;
    evaluationResult=NVSDK_NGX_Result_Success;
    auto flags=recordFlags(false,false,0,0);
    check(flags.initializations[0]==3&&flags.initializations[1]==3&&!flags.allAllowed,
        "private per-index diagnostic retains untouched later sentinels");
    flags=recordFlags(true,false,0,0);
    check(flags.initializations[0]==1&&flags.initializations[1]==1&&flags.allAllowed,
        "shared native pair initializes FF exactly once per eye");
    check(flags.pointer[0][0]==flags.pointer[0][1]&&flags.pointer[0][1]==flags.pointer[0][2]&&
        flags.pointer[1][0]==flags.pointer[1][2]&&flags.pointer[0][0]!=flags.pointer[1][0],
        "shared identity is stable across phases but isolated between eyes");
    flags=recordFlags(true,true,0,0);
    check(flags.initializations[0]==1&&flags.initializations[1]==1&&flags.allAllowed,
        "reused shared resource resets once then returns COPY_SOURCE to UAV without reinitializing");
    for(unsigned multiplier:{5u,6u,kNativeFgMaxMultiplier}){
        const auto extended=recordFlags(true,true,0,0,false,multiplier);
        const unsigned last=generatedCount(multiplier)-1;
        check(extended.allAllowed&&extended.initializations[0]==1&&extended.initializations[1]==1&&
            extended.pointer[0][last]==extended.pointer[0][0]&&extended.pointer[1][last]==extended.pointer[1][0]&&
            extended.pointer[0][last]!=extended.pointer[1][last],
            "extended shared suppression initializes once and preserves both eyes through the last index");
        const auto privateFlags=recordFlags(false,false,0,0,false,multiplier);
        check(!privateFlags.allAllowed&&privateFlags.initializations[0]==generatedCount(multiplier)&&
            privateFlags.initializations[1]==generatedCount(multiplier)&&privateFlags.pointer[0][last]!=privateFlags.pointer[0][0],
            "extended private suppression keeps every later sentinel and per-index resource");
    }
    flags=recordFlags(true,false,1,0);check(!flags.allAllowed,"one eye's real suppression blocks entire pair");
    flags=recordFlags(true,false,-1,-1);check(!flags.allAllowed,"an untouched shared sentinel remains forbidden");
    flags=recordFlags(true,false,0,0,true);check(!flags.allAllowed,"later true suppression is retained and blocks the batch");
    // Exercise the production descriptor adapter, including non-default values
    // and persistent SDK-owned array addresses; no SDK struct layout is copied.
    FrameGenerationCamera measured;
    measured.cameraViewToClip[1][2]=3.5f;measured.clipToCameraView[2][1]=4.5f;
    measured.clipToLensClip[3][0]=5.5f;measured.clipToPrevClip[0][3]=6.5f;measured.prevClipToClip[3][2]=7.5f;
    measured.jitterOffset[0]=.25f;measured.mvecScale[1]=-.5f;measured.cameraPinholeOffset[1]=.75f;
    measured.cameraPos[2]=9;measured.cameraUp[1]=10;measured.cameraRight[0]=11;measured.cameraFwd[2]=12;
    measured.cameraNear=.025f;measured.cameraFar=1000;measured.cameraFOV=1.2f;measured.cameraAspectRatio=1.5f;
    measured.motionVectorsInvalidValue=65504;measured.minRelativeLinearDepthObjectSeparation=41;
    measured.depthInverted=measured.cameraMotionIncluded=measured.reset=measured.orthoProjection=true;
    measured.motionVectorsDilated=measured.menuDetectionEnabled=true;
    check(frameGenerationNgxTestEvaluation(2,1,&p,&storage,nullptr,&measured),"measured descriptor reaches actual SDK adapter");
#define CHECK_CAMERA_ARRAY(field) check(std::memcmp(storage.field,measured.field,sizeof(storage.field))==0,"camera adapter preserves " #field)
    CHECK_CAMERA_ARRAY(cameraViewToClip);CHECK_CAMERA_ARRAY(clipToCameraView);CHECK_CAMERA_ARRAY(clipToLensClip);
    CHECK_CAMERA_ARRAY(clipToPrevClip);CHECK_CAMERA_ARRAY(prevClipToClip);CHECK_CAMERA_ARRAY(jitterOffset);
    CHECK_CAMERA_ARRAY(mvecScale);CHECK_CAMERA_ARRAY(cameraPinholeOffset);CHECK_CAMERA_ARRAY(cameraPos);
    CHECK_CAMERA_ARRAY(cameraUp);CHECK_CAMERA_ARRAY(cameraRight);CHECK_CAMERA_ARRAY(cameraFwd);
#undef CHECK_CAMERA_ARRAY
    check(storage.cameraNear==measured.cameraNear&&storage.cameraFar==measured.cameraFar&&
        storage.cameraFOV==measured.cameraFOV&&storage.cameraAspectRatio==measured.cameraAspectRatio&&
        storage.motionVectorsInvalidValue==measured.motionVectorsInvalidValue&&
        storage.minRelativeLinearDepthObjectSeparation==measured.minRelativeLinearDepthObjectSeparation,
        "camera adapter preserves all scalar metadata");
    check(storage.depthInverted&&storage.cameraMotionIncluded&&storage.reset&&storage.orthoProjection&&
        storage.motionVectorsDilated&&storage.menuDetectionEnabled&&!storage.colorBuffersHDR&&
        !storage.automodeOverrideReset&&!storage.notRenderingGameFrames,
        "camera adapter preserves flags and unrelated SDK defaults");
    std::printf("FG NGX CPU checks=%u failures=%u NGX_SDK=enabled NGX=stub GPU=0 driver=0 OpenXR=0\n",checks,failures);
#else
    FrameGenerationNgxInit init;init.device=reinterpret_cast<ID3D12Device*>(1);
    check(!untouched.initialize(init),"SDK-absent backend refuses before touching even a supplied device");
    const auto unavailable=untouched.status();
    check(unavailable.failed&&!unavailable.initialized&&!unavailable.available&&
        unavailable.failure==FrameGenerationNgxFailure::SdkUnavailable&&unavailable.lastHresult==E_NOINTERFACE,
        "SDK absence is an explicit unavailable failure");
    FrameGenerationNgxInput input;input.inputLease=std::make_shared<unsigned>(7);
    input.producerFence=reinterpret_cast<ID3D12Fence*>(1);input.producerValue=1;
    const auto refused=untouched.submit(input);
    check(!refused.lease&&!refused.completionFence&&!refused.evaluationSucceeded&&
        !refused.generatedCount&&refused.poll()==FrameGenerationNgxCompletion::Empty,
        "SDK-absent submit publishes no pixels or GPU ownership");
    check(input.inputLease.use_count()==1,"SDK-absent backend never retains producer input");
    check(!untouched.recordQualificationReadback({}, reinterpret_cast<ID3D12Fence*>(1), 1) &&
        !untouched.resetAfterQualification({}), "SDK-absent backend refuses all qualification receipts");
    check(untouched.collect()&&untouched.drain(5000),"unavailable backend has no resources to drain");
    std::printf("FG NGX CPU checks=%u failures=%u NGX_SDK=absent adapter_checks=unavailable NGX=0 GPU=0 driver=0 OpenXR=0\n",checks,failures);
#endif
    return failures?1:0;
}
