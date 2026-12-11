#include "../../src/openxr/native_fg_schedule.h"
#include "../../src/openxr/native_fg_presentation.h"
#include "../../src/openxr/native_fg_credit.h"
#include "../../src/openxr/native_fg_lifecycle.h"
#include "../../src/openxr/owner_service.h"
#include "../../src/d3d11/frame_generation_auto_policy.h"
#include "../../src/common/native_fg_ui_policy.h"
#include "fg_cadence_cases.h"
#include "hud_sampling_cases.h"
#include "hud_projection_cases.h"
#include "native_hud_geometry_cases.h"
#include "recomposition_activation_cases.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace edvr::openxr;
namespace {
unsigned checks=0,failedChecks=0;
void check(bool value,const char* label){++checks;if(!value){++failedChecks;std::printf("FAIL: %s\n",label);}}
void uiRoutePolicy() {
  using edvr::NativeFgUiRoute;
  using edvr::nativeFgUiRoute;
  for(float factor:{0.f,-0.f,-1.f,.25f,.5f,std::nextafter(1.f,0.f)})
    check(nativeFgUiRoute(factor)==NativeFgUiRoute::Existing,
      "HUD Panels Off and factors below100 retain existing capture admission");
  for(float factor:{1.f,std::nextafter(1.f,2.f),1.25f,1.5f,2.f,(std::numeric_limits<float>::max)()})
    check(nativeFgUiRoute(factor)==NativeFgUiRoute::NativeHud,
      "finite HUD Panels factors at least100 select native HUD after world FG");
  for(float factor:{std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN()})
    check(nativeFgUiRoute(factor)==NativeFgUiRoute::Existing,
      "nonfinite HUD Panels factors retain existing capture admission");
}
void automaticPolicy() {
  using namespace edvr::fg_auto;
  Policy policy;Sample s;s.valid=true;s.session=1;s.periodMs=1000./90;s.cpuMs=4;s.gpuMs=7;
  for(unsigned i=1;i<=250;++i){s.nowMs=i*11;s.cpuSequence=s.gpuSequence=i;policy.observe(s);}
  check(policy.status().multiplier==0,"Auto retains native90 with measured headroom");
  s.cpuMs=20;s.gpuMs=19;
  for(unsigned i=0;i<100;++i){s.nowMs+=11;++s.cpuSequence;++s.gpuSequence;policy.observe(s);}
  check(policy.status().multiplier==2,"sustained real work pressure enables2x");
  const auto entered=policy.status().transitions;
  for(unsigned i=0;i<50;++i){s.nowMs+=11;policy.observe(s);}
  check(policy.status().transitions==entered,"duplicate measurements cannot satisfy dwell evidence");
  s.cpuMs=4;s.gpuMs=7;
  for(unsigned i=0;i<400;++i){s.nowMs+=22;++s.cpuSequence;++s.gpuSequence;policy.observe(s);}
  check(policy.status().multiplier==0,"2x pacing wait is not mistaken for native work and does not lock Auto at45");
  s.cpuMs=s.gpuMs=100;s.nowMs+=11;++s.cpuSequence;++s.gpuSequence;policy.observe(s);
  s.cpuMs=4;s.gpuMs=7;
  for(unsigned i=0;i<80;++i){s.nowMs+=11;++s.cpuSequence;++s.gpuSequence;policy.observe(s);}
  check(policy.status().multiplier==0,"one spike does not force persistent interpolation");
  s.fatal=true;policy.observe(s);s.fatal=false;s.cpuMs=s.gpuMs=30;
  for(unsigned i=0;i<1000;++i){s.nowMs+=22;++s.cpuSequence;++s.gpuSequence;policy.observe(s);}
  check(policy.status().multiplier==0&&policy.status().reason==Reason::Fault,"terminal fault stays native until explicit reset");
  policy.reset();s.fault=false;s.valid=false;policy.observe(s);
  check(policy.status().multiplier==0,"missing measurements never guess that generation is beneficial");
  policy.reset();s={};s.valid=true;s.session=1;s.cpuMs=20;s.gpuMs=19;
  bool stable=true;
  for(unsigned i=1;i<=1800;++i){
    const auto cadence=policy.status().multiplier;
    s.nowMs+=cadence?22:11;++s.cpuSequence;++s.gpuSequence;
    s.periodMs=panelPeriodMs(90);policy.observe(s);
    if(i>200&&policy.status().multiplier!=2)stable=false;
  }
  check(stable&&policy.status().transitions==1,"panel90 budget stays fixed when native credits change from90 to45");
  check(panelPeriodMs(0)==0&&panelPeriodMs(-1)==0&&panelPeriodMs(10000)==0,
    "unknown or invalid physical refresh cannot authorize Auto");
  check(freshObservation(1000,900,400)&&!freshObservation(1000,900,401)&&!freshObservation(1000,999,700),
    "Auto freshness counts query age as well as time since publication");
  check(!freshObservation(1000,0)&&!freshObservation(1000,1001)&&!freshObservation(1000,999,UINT64_MAX),
    "Auto freshness rejects missing, future and overflowing sample clocks");

  // These are native-work rates at 90 Hz, scaled with the physical panel.
  // They exclude generated FPS and the runtime's half-rate credit wait.
  for(double hz:{60.,72.,80.,90.,120.,144.}){
    Policy thresholds;Sample t;t.valid=true;t.session=1;t.periodMs=panelPeriodMs(hz);
    const double scale=90./hz;
    auto workRate=[&](double fps,unsigned count){
      t.cpuMs=4*scale;t.gpuMs=1000./fps*scale;
      for(unsigned i=0;i<count;++i){t.nowMs+=20;++t.cpuSequence;++t.gpuSequence;thresholds.observe(t);}
    };
    workRate(85,250);
    check(thresholds.status().multiplier==0,"native rate above80/90 of refresh leaves Auto off");
    workRate(70,250);
    check(thresholds.status().multiplier==0,"usable native70/90 rate leaves Auto off");
    workRate(56,250);
    check(thresholds.status().multiplier==0,"native rate above55/90 of refresh does not enable2x");
    workRate(54,250);
    check(thresholds.status().multiplier==2,"native rate below55/90 of refresh enables2x");
    workRate(75,400);
    check(thresholds.status().multiplier==2,"native recovery inside55-to80 band retains2x");
    workRate(81,400);
    check(thresholds.status().multiplier==0,"native recovery above80/90 of refresh disables2x");
  }

  policy.reset();s={};s.valid=true;s.session=1;s.periodMs=panelPeriodMs(90);s.cpuMs=20;s.gpuMs=4;
  for(unsigned i=0;i<17;++i){s.nowMs+=100;++s.cpuSequence;++s.gpuSequence;policy.observe(s);}
  check(policy.status().multiplier==0,"elapsed dwell alone cannot replace18 fresh pressure updates");
  for(unsigned i=0;i<20;++i){s.nowMs+=20;policy.observe(s);}
  check(policy.status().multiplier==0,"duplicate pressure updates cannot enable2x after dwell");
  s.nowMs+=100;++s.cpuSequence;++s.gpuSequence;policy.observe(s);
  check(policy.status().multiplier==2,"CPU work alone can enable2x after18 pressure updates");
  const auto enabledAt=s.nowMs;
  s.cpuMs=s.gpuMs=4;
  for(unsigned i=0;i<249;++i){s.nowMs+=20;++s.cpuSequence;++s.gpuSequence;policy.observe(s);}
  check(policy.status().multiplier==2,"recovery updates cannot bypass the five-second active dwell");
  s.nowMs=enabledAt+5001;++s.cpuSequence;++s.gpuSequence;policy.observe(s);
  check(policy.status().multiplier==0,"sustained recovery disables2x after the active dwell");

  policy.reset();s={};s.valid=true;s.session=1;s.periodMs=panelPeriodMs(90);s.cpuMs=20;s.gpuMs=20;
  const auto step=[&](uint64_t elapsed=100){s.nowMs+=elapsed;++s.cpuSequence;++s.gpuSequence;policy.observe(s);};
  const auto stageRecovery=[&]{
    s.cpuMs=s.gpuMs=4;
    for(unsigned i=0,headroom=0;i<180&&headroom<119;++i){
      step();
      if((std::max)(policy.status().cpuMs,policy.status().gpuMs)<1000./80)++headroom;
    }
    check(policy.status().multiplier==2,"119 headroom updates keep Auto active");
  };
  for(unsigned i=0;i<17;++i)step();
  s.valid=false;step();s.valid=true;step();
  check(policy.status().multiplier==0,"an invalid observation breaks the consecutive Auto enable streak");
  for(unsigned i=0;i<18;++i)step();
  check(policy.status().multiplier==2,"Auto can enable after a new uninterrupted streak");
  stageRecovery();
  s.valid=false;step();s.valid=true;step();
  check(policy.status().multiplier==2,"an invalid observation breaks the consecutive Auto recovery streak");

  policy.reset();s={};s.valid=true;s.session=1;s.periodMs=panelPeriodMs(90);s.cpuMs=20;s.gpuMs=20;
  for(unsigned i=0;i<17;++i)step();
  step(1501);
  check(policy.status().multiplier==0,"an expired observation gap breaks the consecutive Auto enable streak");
  for(unsigned i=0;i<18;++i)step();
  check(policy.status().multiplier==2,"continuous pressure after the gap can enable Auto");
  stageRecovery();
  step(1501);
  check(policy.status().multiplier==2,"an expired observation gap breaks the consecutive Auto recovery streak");
}
void lifecycle() {
  fglifecycle::Reporter report;fglifecycle::Key key;
  bool coldQuiet=true;
  for(uint64_t now=0;now<10000;++now){key.history=now;coldQuiet=coldQuiet&&!report.observe(now,false,key).emit;}
  check(coldQuiet,"cold Off never emits even as unrelated state changes");
  key={};key.multiplier=2;
  auto first=report.observe(10000,true,key);
  check(first.emit&&first.changed&&first.transitions==1,"requested startup has evidence even before first usable pair");
  check(!report.observe(10001,true,key).emit,"stable requested state is not a per-tick trace");
  check(!report.observe(10999,true,key).emit,"stable requested heartbeat waits a full second");
  check(report.observe(11000,true,key).emit,"stable requested state reports once per second");
  key.failure=7;
  check(report.observe(11001,true,key).emit,"failure transition is visible without waiting for heartbeat");
  fglifecycle::Reporter steady;unsigned steadyLines=0;
  key={};key.multiplier=2;
  for(uint64_t now=0;now<3000;++now){key.state=fglifecycle::stateClass(uint32_t(now%3));steadyLines+=steady.observe(now,true,key).emit?1u:0u;}
  check(steadyLines==3,"normal OFF/ARMING/READY cycle stays at one heartbeat per second");
  check(fglifecycle::stateClass(3)==3&&fglifecycle::stateClass(4)==4&&fglifecycle::stateClass(5)==5,
    "unavailable failed and closing remain distinct lifecycle transitions");
  fglifecycle::Reporter churn;unsigned lines=0;fglifecycle::Decision last;
  for(uint64_t now=0;now<1000;++now){key.history=now;last=churn.observe(now,true,key);lines+=last.emit?1u:0u;}
  check(lines==5,"one-second transition storm is bounded to heartbeat plus four extra rows");
  check(last.transitions==1000&&last.suppressed==995,"suppressed transitions remain explicit cumulative evidence");
  key.multiplier=0;
  auto off=churn.observe(999,false,key);
  check(!off.emit&&churn.observing(),"budget-exhausted Off waits for one final report");
  check(churn.observe(1004,false,key).emit&&!churn.observing(),"pending Off drains at heartbeat then becomes quiescent");
  check(!churn.observe(5000,false,key).emit,"Off after final report has no ongoing heartbeat");
  check(churn.observe(5001,true,key).emit,"later requested lifetime resumes reporting");
  check(churn.observe(1,true,key).emit,"clock reversal cannot strand reporting");
}
void schedule() {
  for(unsigned multiplier=2;multiplier<=edvr::kNativeFgMaxMultiplier;++multiplier) {
    uint64_t next=0;unsigned credits=0;
    for(uint64_t tick=1;tick<=360;++tick)if(tick>=next){++credits;next=fgschedule::nextCredit(tick,multiplier);}
    check(credits==(360+multiplier-1)/multiplier,"native credits follow the selected ratio to independent XR ticks");
    const uint32_t mask=edvrFgFullPhaseMask(multiplier);
    check(edvrFgBatchPhases(multiplier,multiplier-1,mask),"every fixed multiplier accepts its exact full mask");
    check(edvrFgBatchPhases(multiplier,0,1),"every fixed multiplier permits native fallback");
    check(!edvrFgBatchPhases(multiplier,multiplier,mask)&&
      !edvrFgBatchPhases(multiplier,UINT32_MAX,mask)&&!edvrFgBatchPhases(multiplier,multiplier-1,mask^1u),
      "malformed count or incomplete mask is rejected before phase indexing");
    for(unsigned phase=0;phase<32;++phase)
      check(bool(mask&(uint32_t(1)<<phase))==(phase<multiplier),"full mask includes exactly the requested phases through bit31");
    EdvrFgBatch b{};b.multiplier=multiplier;b.generatedCount=multiplier-1;b.previousSequence=10;b.currentSequence=11;
    check(fgschedule::firstPhase(b,10)==1,"matched endpoint arms earliest generated phase");
    check(fgschedule::firstPhase(b,11)==0,"already displayed endpoint never followed by its interpolations");
    check(fgschedule::firstPhase(b,9)==0,"missing previous native endpoint skips interpolation");
    check(fgschedule::firstPhase(b,0)==0,"unarmed startup never guesses previous endpoint");
    std::vector<unsigned> order;
    for(unsigned phase=fgschedule::firstPhase(b,10);;phase=fgschedule::nextPhase(phase,b.generatedCount)) {
      order.push_back(phase);if(!phase)break;
    }
    check(order.size()==multiplier&&order.back()==0,"all generated phases precede current native endpoint");
    for(unsigned i=0;i+1<order.size();++i)check(order[i]==i+1,"SDK index order retained");
    for(unsigned phase=1;phase<multiplier;++phase)
      check(edvr::fg_coverage::fits(b.previousViews,b.currentViews,multiplier,phase),
        "stationary native HUD coverage accepts each generated phase through the common maximum");
    b.previousPoseDisplayTime=100;b.currentPoseDisplayTime=100+10*multiplier;
    for(unsigned phase=1;phase<multiplier;++phase)
      check(fgschedule::phaseTime(b,phase)==100+10*phase,"late SDK phase retains its original pose time through 32x");
    fgbootstrap::Timeline timeline;
    for(unsigned tick=1;tick<=2*multiplier;++tick)timeline.note(tick,1000+10*tick,10,10);
    const auto slots=timeline.opportunities(1010,1000+20*multiplier,10,0);
    check(slots&&*slots==2*multiplier-1,"timeline retains the full multiplier and intermediate-phase horizon");
    b.generatedCount=0;b.previousSequence=b.currentSequence;
    check(fgschedule::firstPhase(b,10)==0,"native-only warmup ignores previous sequence");
  }
  EdvrFgView a{},b{};a.orientation[3]=1;b.orientation[3]=-1;a.position[0]=-0.032f;b.position[0]=.968f;
  a.fov[0]=b.fov[0]=-1;a.fov[1]=b.fov[1]=1;a.fov[2]=b.fov[2]=1;a.fov[3]=b.fov[3]=-1;
  const auto middle=fgschedule::view(a,b,.5f);
  check(std::fabs(middle.pose.position.x-.468f)<.000001f,"source poses interpolate without later XR pose");
  check(std::fabs(middle.pose.orientation.w-1.f)<.000001f,"quaternion sign takes shortest path");
  const auto first=fgschedule::view(a,b,0),last=fgschedule::view(a,b,1);
  check(first.pose.position.x==a.position[0]&&last.pose.position.x==b.position[0],"native endpoint positions preserved");
  EdvrFgBatch times{};times.multiplier=4;times.previousPoseDisplayTime=100;times.currentPoseDisplayTime=140;
  check(fgschedule::phaseTime(times,1)==110&&fgschedule::phaseTime(times,3)==130&&fgschedule::phaseTime(times,0)==140,"source-time convention preserves endpoints");
  times.multiplier=3;times.currentPoseDisplayTime=130;
  check(fgschedule::phaseTime(times,1)==110&&fgschedule::phaseTime(times,2)==120&&fgschedule::phaseTime(times,0)==130,
    "3x schedules the first and second generated phases at one-third and two-thirds");

  EdvrFgView previous[2]{}, current[2]{};
  current[1].position[0] = .006f;
  current[1].position[1] = .008f;
  using edvr::fg_coverage::maxOpticalCenterShiftMeters;
  check(std::fabs(maxOpticalCenterShiftMeters(previous,current,2,1)-.005)<1e-8,
    "translated 2x submission measures the actual midpoint and checks both eyes");
  check(std::fabs(maxOpticalCenterShiftMeters(previous,current,4,3)-.0025)<1e-8,
    "a salvaged late phase reports its own physical displacement from the endpoint");
  check(maxOpticalCenterShiftMeters(previous,current,2,0)==0. &&
        maxOpticalCenterShiftMeters(previous,current,2,2)==0. &&
        maxOpticalCenterShiftMeters(current,current,2,1)==0.,
    "native, invalid and stationary phases do not contribute translated submissions");
}
void projectionPolicy() {
  using namespace fgpresentation;
  check(validUiFlags(0),"V4 complete native and NVIDIA-recomposed generated images need no auxiliary HUD flags");
  for(unsigned flags:{EDVR_FG_UI_NATIVE_COVERAGE,EDVR_FG_UI_NATIVE_PROJECTION,EDVR_FG_UI_NATIVE_ALPHA_PROJECTION})
    check(!validUiFlags(flags),"V4 single-projection presentation rejects every separate HUD contract");
  for(unsigned flags:{3u,5u,6u,7u,8u,0x80000000u,UINT32_MAX})
    check(!validUiFlags(flags),"mixed and unknown HUD flags cannot enter composed presentation");
  check(!fpsFits(0)&&!fpsFits(1),"zero or one available layer cannot fit scene plus optional FPS");
  check(fpsFits(2),"one composed projection leaves the second layer available for FPS");
  check(fpsFits(3)&&fpsFits(16)&&fpsFits(UINT32_MAX),"larger layer budgets need no independent HUD reservation");
  for(unsigned multiplier=2;multiplier<=edvr::kNativeFgMaxMultiplier;++multiplier) {
    EdvrFgBatch b{};b.multiplier=multiplier;b.uiFlags=EDVR_FG_UI_NATIVE_PROJECTION;
    for(unsigned eye=0;eye<2;++eye){b.previousViews[eye].position[0]=eye?.032f:-.032f;b.currentViews[eye].position[0]=b.previousViews[eye].position[0]+.025f;}
    for(unsigned phase=1;phase<multiplier;++phase) {
      check(fgschedule::coverageFits(b,phase,true)&&!fgschedule::coverageFits(b,phase,false),
        "negotiated original phase accepts bilateral25mm translation, including5x/6x and phase31");
      b.uiFlags=EDVR_FG_UI_NATIVE_COVERAGE;
      check(!fgschedule::coverageFits(b,phase,true),"legacy homography still refuses translated optical centers");
      b.uiFlags=0;
      check(fgschedule::coverageFits(b,phase),
        "complete recomposed phase needs no second HUD pose or optical-center remapping through phase31");
      b.uiFlags=EDVR_FG_UI_NATIVE_PROJECTION;
    }
    check(!fgschedule::coverageFits(b,multiplier,true),"independent layers do not admit an out-of-bounds phase");
    b.uiFlags=0;
    check(fgschedule::coverageFits(b,0)&&!fgschedule::coverageFits(b,multiplier),
      "complete output keeps the native endpoint and rejects out-of-bounds generated phases");
  }
}
void credits() {
  OwnerService owner;std::atomic<unsigned> ticks{0};std::atomic<bool> ownerThread{false};
  std::shared_ptr<NativeFgCreditRequest> pending;
  check(owner.start([&]{++ticks;if(pending){auto request=std::move(pending);request->run();}}),"single owner starts");
  auto request=std::make_shared<NativeFgCreditRequest>();request->callback=[&]{ownerThread=owner.isOwner();};
  check(owner.invoke([&]{pending=request;owner.setContinuousIdle(true);}),"native request is registered without owner wait");
  check(request->wait()&&ownerThread.load()&&ticks.load()>0,"caller wait resumes from existing owner idle tick");
  auto cancelled=std::make_shared<NativeFgCreditRequest>();cancelled->callback=[]{};
  std::atomic<bool> cancelledResult{true};std::thread caller([&]{cancelledResult=cancelled->wait();});
  check(owner.invoke([&]{owner.setContinuousIdle(false);}),"continuous pacing can be disabled");
  check(owner.stop([&]{cancelled->finish(false);}),"owner shutdown cancels outstanding native credit");
  caller.join();check(!cancelledResult.load(),"cancelled caller unblocks outside owner");
  NativeFgCreditRequest throwing;throwing.callback=[]{throw std::runtime_error("fixture");};throwing.run();
  check(!throwing.wait(),"throwing preparation releases caller with failure");
  NativeFgCreditRequest once;once.callback=[]{};once.run();once.finish(false);check(once.wait(),"completion decision cannot be overwritten");
}
void creditGate() {
  OwnerService owner;RuntimeGate gate,foreignGate;NativeFgCreditLoan loan;
  const auto generation=gate.beginGeneration(),foreignGeneration=foreignGate.beginGeneration();
  check(owner.start(),"gate/credit: owner starts");
  bool callbackAdmitted=false,outerExclusive=false,foreignAdmitted=true,escapedValid=true,creditSucceeded=false;
  bool nestedLoan=false,wrongGate=false,staleLoan=false,threw=false,recovered=false,ordinary=false;
  check(owner.invoke([&]{
    {auto normal=loan.admit(gate,generation,owner.isOwner());ordinary=bool(normal);}
    auto pump=gate.tryEnter(generation);auto foreign=foreignGate.tryEnter(foreignGeneration);
    check(bool(pump)&&!gate.tryEnter(generation),"gate/credit: reproduces exclusive pump's failed second acquisition");
    NativeFgCreditRequest request;NativeFgCreditLoan::Admission escaped;
    request.callback=[&]{
      auto admitted=loan.admit(gate,generation,owner.isOwner());callbackAdmitted=bool(admitted);
      outerExclusive=!gate.tryEnter(generation);escaped=std::move(admitted);
      std::thread outsider([&]{foreignAdmitted=bool(loan.admit(gate,generation,false));});outsider.join();
      nestedLoan=loan.run(gate,pump,generation,owner.isOwner(),[]{});
    };
    creditSucceeded=loan.run(gate,pump,generation,owner.isOwner(),[&]{request.run();})&&request.wait();
    escapedValid=bool(escaped);
    wrongGate=loan.run(foreignGate,pump,generation,owner.isOwner(),[]{});
    staleLoan=loan.run(gate,pump,generation+1,owner.isOwner(),[]{});
    try{loan.run(gate,pump,generation,owner.isOwner(),[]{throw std::runtime_error("fixture");});}catch(...){threw=true;}
    check(!loan.admit(gate,generation,owner.isOwner()),"gate/credit: exception clears loan, cannot bypass still-held gate");
    loan.run(gate,pump,generation,owner.isOwner(),[&]{recovered=bool(loan.admit(gate,generation,owner.isOwner()));});
  }),"gate/credit: actual owner executes credit under its pump lease");
  check(ordinary,"gate/credit: ordinary route still acquires its own gate lease");
  check(creditSucceeded&&callbackAdmitted,"gate/credit: synchronous credit borrows existing valid operation");
  check(outerExclusive,"gate/credit: borrowing never releases or weakens exclusive gate");
  check(!foreignAdmitted&&!nestedLoan,"gate/credit: foreign thread and nested loan refused");
  check(!escapedValid,"gate/credit: borrowed admission expires at callback boundary");
  check(!wrongGate&&!staleLoan,"gate/credit: foreign gate and stale generation refused");
  check(threw&&recovered,"gate/credit: exception cleanup permits later legitimate fallback credit");
  check(owner.stop(),"gate/credit: owner stops after credit completes");
}
}
int main(int argc,char** argv) {
  if(argc==2&&std::strcmp(argv[1],"--dry-run")==0){std::puts("native_fg_test: CPU-only scheduler/credit contracts; no graphics/runtime");return 0;}
  if(argc!=2||std::strcmp(argv[1],"--self-test")!=0)return 2;
  schedule();projectionPolicy();credits();creditGate();lifecycle();automaticPolicy();uiRoutePolicy();
  test::runFgCadenceCases(check);
  edvr::openxr::fgtest::runFgHudSamplingCases(check);
  edvr::openxr::fgtest::runFgUiOverlayCases(check);
  edvr::openxr::fgtest::runNativeHudGeometryCases(check);
  edvr::fg_recomposition::test::activationCases(check);
  std::printf("native_fg_test: %u checks, %u failures\n",checks,failedChecks);return failedChecks?1:0;
}
