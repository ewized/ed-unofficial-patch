// Pure camera/reference admission: no renderer, runtime, device or game.
#pragma once
#include "../../src/d3d11/native_hud_camera.h"
#include "../../src/d3d11/native_hud_projection.h"
#include <array>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace edvr::native_hud_camera_test {
using namespace edvr;
using namespace native_hud_camera;
inline unsigned checks=0,failures=0;
inline void (*observer)(bool,const char*)=nullptr;
inline void check(bool value,const char* why){++checks;if(observer)observer(value,why);if(!value){++failures;std::printf("FAIL: %s\n",why);}}
using Q=std::array<double,4>;
inline Q multiply(const Q& a,const Q& b){
    return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
            a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
}
inline Q turn(double yaw,double pitch){return multiply({0,std::sin(yaw/2),0,std::cos(yaw/2)},
                                               {std::sin(pitch/2),0,0,std::cos(pitch/2)});}
inline void rotation(const Q& q,double r[3][3]){
    const double x=q[0],y=q[1],z=q[2],w=q[3];
    r[0][0]=1-2*(y*y+z*z);r[0][1]=2*(x*y-z*w);r[0][2]=2*(x*z+y*w);
    r[1][0]=2*(x*y+z*w);r[1][1]=1-2*(x*x+z*z);r[1][2]=2*(y*z-x*w);
    r[2][0]=2*(x*z-y*w);r[2][1]=2*(y*z+x*w);r[2][2]=1-2*(x*x+y*y);
}
// Build the temporal and physical eyes independently from an analytic head
// rotation and canted offsets. The reference-space transform is added later.
inline native_hud_phase::Source makeSource(unsigned multiplier){
    native_hud_phase::Source s;s.historyGeneration=11;s.multiplier=multiplier;
    for(unsigned endpoint=0;endpoint<2;++endpoint){
        auto& f=endpoint?s.current:s.previous;auto& t=endpoint?s.temporalCurrent:s.temporalPrevious;
        f.size=sizeof(f);f.version=1;f.generation=9;f.referenceGeneration=7;f.configGeneration=3;
        f.sequence=120+endpoint;f.width=96;f.height=80;
        t.size=sizeof(t);t.version=1;t.generation=9;t.referenceGeneration=7;t.sequence=f.sequence;
        const auto head=endpoint?turn(.17,-.09):turn(-.08,.04);
        double headR[3][3];rotation(head,headR);
        const double position[3]={endpoint?.04:0,endpoint?-.018:0,endpoint?.025:0};
        for(unsigned r=0;r<3;++r){
            for(unsigned c=0;c<3;++c)t.head[r*4+c]=float(headR[r][c]);
            t.head[r*4+3]=float(position[r]);
        }
        for(unsigned eye=0;eye<2;++eye){
            const auto cant=turn(eye?.07:-.07,0);const auto q=multiply(head,cant);
            double cantR[3][3];rotation(cant,cantR);
            const double offset[3]={eye?.032:-.032,.003,-.012};
            for(unsigned r=0;r<3;++r){
                for(unsigned c=0;c<3;++c)t.eyeToHead[eye][r*4+c]=float(cantR[r][c]);
                t.eyeToHead[eye][r*4+3]=float(offset[r]);
                double p=position[r];for(unsigned k=0;k<3;++k)p+=headR[r][k]*offset[k];
                f.views[eye].position[r]=float(p);
            }
            for(unsigned i=0;i<4;++i)f.views[eye].orientation[i]=float(q[i]);
            const float angles[4]={-.68f,.85f,.73f,-.62f};
            for(unsigned i=0;i<4;++i)f.views[eye].fov[i]=angles[i];
            t.frusta[eye][0]=std::tan(angles[0]);t.frusta[eye][1]=std::tan(angles[1]);
            t.frusta[eye][2]=std::tan(angles[3]);t.frusta[eye][3]=std::tan(angles[2]);
        }
    }
    return s;
}
// Constant scene/reference basis and origin, with the game's +Z convention
// on both sides of the rotation. This is not fitted independently at B.
inline Sample worldSample(const EdvrFgSource& endpoint,unsigned eye,const Q& reference,const std::array<double,3>& origin){
    Sample s;s.sequence=endpoint.sequence;s.generation=endpoint.generation;s.referenceGeneration=endpoint.referenceGeneration;
    s.valid=true;s.resource=0x1000+eye;s.firstConstant=16;s.constantCount=336;
    s.sceneFrame=unsigned(endpoint.sequence)+700;s.drawOrdinal=24+eye;s.vertexShader=0x1234;
    Q q{};for(unsigned i=0;i<4;++i)q[i]=endpoint.views[eye].orientation[i];
    double gameR[3][3],worldR[3][3];rotation(q,gameR);rotation(reference,worldR);
    for(unsigned r=0;r<3;++r){
        for(unsigned c=0;c<3;++c){
            double v=0;for(unsigned k=0;k<3;++k)v+=worldR[r][k]*(k==2?-1:1)*gameR[k][c]*(c==2?-1:1);
            s.rows[r*4+c]=float(v);
        }
        double p=origin[r];for(unsigned k=0;k<3;++k)p+=worldR[r][k]*(k==2?-1:1)*endpoint.views[eye].position[k];
        s.rows[r*4+3]=float(p);
    }
    return s;
}
inline bool unchanged(const XrPosef& a,const XrPosef& b){return std::memcmp(&a,&b,sizeof(a))==0;}
#include "native_hud_candidate_cases.h"
inline Pair bridgePair;
inline bool bridge(unsigned,uint64_t a,uint64_t b,Pair& out){return select(bridgePair.previous,bridgePair.current,a,b,out);}
// Reproduction of the removed proof step, after lens qualification: the
// announced pose was returned without joining either captured world camera.
inline Refusal oldCameraProof(const native_hud_phase::Source& source,unsigned eye,XrPosef& out) {
    native_hud_phase::Endpoints physical{},game;
    physical.generation=source.current.generation;physical.referenceGeneration=source.current.referenceGeneration;
    physical.previousSequence=source.previous.sequence;physical.currentSequence=source.current.sequence;
    physical.verifiedPhysicalViews=true;
    for(unsigned e=0;e<2;++e){physical.previous[e]=source.previous.views[e];physical.current[e]=source.current.views[e];}
    if(native_hud_phase::gameEndpoints(source.temporalPrevious,source.temporalCurrent,physical,game)!=native_hud_phase::Refusal::None)
        return Refusal::SourceIdentity;
    out=native_hud_phase::endpointView(game.current[eye]).pose;return Refusal::None;
}

inline unsigned run(void (*result)(bool,const char*)=nullptr,bool oldCameraProofControl=false){
    checks=failures=0;observer=result;
    JournalRawStatus diagnostic{};
    diagnostic.active=true;
    diagnostic.statusContentMs=10000;
    diagnostic.statusContentRevision=2;
    check(probeSession(diagnostic,true,10010)!=nullptr && !probeSession(diagnostic,false,10010) &&
          !probeSession(diagnostic,true,16000),"new occupied Status.json without LoadGame admits bounded diagnostics");
    diagnostic.statusContentRevision=1;
    check(!probeSession(diagnostic,true,10010),"unchanged startup Status.json does not spend the probe quota");
    diagnostic.gameplay=true;
    check(probeSession(diagnostic,false,16000)!=nullptr,"LoadGame still admits diagnostics");
    candidateOwnerCases();
    const auto originalProvider=pairProvider.load();
    for(unsigned multiplier:{2u,3u})for(unsigned eye=0;eye<2;++eye)for(unsigned basis=0;basis<2;++basis){
        const auto source=makeSource(multiplier);
        const Q reference=basis?turn(.43,-.21):turn(0,0);
        const std::array<double,3> origin=basis?std::array<double,3>{9,-3,12}:std::array<double,3>{0,0,0};
        Pair cameras{worldSample(source.previous,eye,reference,origin),worldSample(source.current,eye,reference,origin)};
        XrPosef measured{};
        check(qualify(cameras,cameras.current.rows,source,eye,measured)==Refusal::None,"nonidentity fixed reference admits measured camera motion for both eyes and multipliers");
        const auto& expected=source.current.views[eye];
        check(std::fabs(measured.position.x-expected.position[0])<=kPositionTolerance &&
              std::fabs(measured.position.y-expected.position[1])<=kPositionTolerance &&
              std::fabs(measured.position.z-expected.position[2])<=kPositionTolerance,"measured camera origin meets existing replay tolerance");
        XrPosef sentinel{};sentinel.position={11,12,13};sentinel.orientation.w=.5f;
        const auto reject=[&](Pair candidate,const float* rows,const native_hud_phase::Source& s,Refusal reason){
            auto output=sentinel;check(qualify(candidate,rows,s,eye,output)==reason && unchanged(output,sentinel),"invalid camera evidence refuses without modifying pose");
        };
        auto changed=cameras;changed.current.rows[3]+=.01f;
        reject(cameras,changed.current.rows,source,Refusal::BoundCamera);
        reject(changed,changed.current.rows,source,Refusal::ReferenceChange);
        changed.current=worldSample(source.current,eye,turn(.7,-.1),origin);
        reject(changed,changed.current.rows,source,Refusal::ReferenceChange);
        changed=cameras;changed.previous.rows[7]+=.01f;reject(changed,changed.current.rows,source,Refusal::ReferenceChange);
        changed=cameras;--changed.previous.sequence;reject(changed,changed.current.rows,source,Refusal::SourceIdentity);
        changed=cameras;++changed.current.generation;reject(changed,changed.current.rows,source,Refusal::SourceIdentity);
        changed=cameras;++changed.previous.referenceGeneration;reject(changed,changed.current.rows,source,Refusal::SourceIdentity);
        changed=cameras;changed.previous.valid=false;reject(changed,changed.current.rows,source,Refusal::Unavailable);
        changed=cameras;changed.previous.rows[0]=std::numeric_limits<float>::quiet_NaN();reject(changed,changed.current.rows,source,Refusal::CameraRows);
        changed=cameras;changed.current.rows[0]=std::numeric_limits<float>::infinity();reject(changed,changed.current.rows,source,Refusal::BoundCamera);
        auto stale=source;++stale.temporalCurrent.sequence;reject(cameras,cameras.current.rows,stale,Refusal::SourceIdentity);
        Pair selected;check(select(cameras.previous,cameras.current,120,121,selected),"exact named source pair selected");
        selected.current.sequence=999;
        check(!select(cameras.previous,cameras.current,119,121,selected) && selected.current.sequence==999,"previous capture cannot substitute for missing named source");
        check(!select(cameras.previous,cameras.current,120,122,selected) && selected.current.sequence==999,"current capture cannot substitute for missing named source");
        bridgePair=cameras;pairProvider.store(&bridge);check(readPair(eye,120,121,selected),"nullable bridge returns captured camera values");
        pairProvider.store(nullptr);selected.current.sequence=999;
        check(!readPair(eye,120,121,selected) && selected.current.sequence==999,"absent bridge preserves output");
    }
    pairProvider.store(+[](unsigned,uint64_t,uint64_t,Pair& out)->bool{out.current.sequence=0;throw std::runtime_error("camera provider fault");});
    Pair untouched;untouched.current.sequence=999;
    check(!readPair(0,120,121,untouched) && untouched.current.sequence==999,"faulted bridge cannot partially publish a camera pair");
    pairProvider.store(originalProvider);
    const auto source=makeSource(3);
    const Pair world{worldSample(source.previous,0,turn(.43,-.21),{9,-3,12}),
                     worldSample(source.current,0,turn(.43,-.21),{9,-3,12})};
    const auto differentCamera=worldSample(source.current,0,turn(.73,-.21),{9,-3,12});
    XrPosef sentinel{};sentinel.orientation.w=.5f;sentinel.position={11,12,13};auto output=sentinel;
    const auto verdict=oldCameraProofControl?oldCameraProof(source,0,output):
        qualify(world,differentCamera.rows,source,0,output);
    check(verdict==Refusal::BoundCamera && unchanged(output,sentinel),
          "rotated HUD camera must not inherit the announced pose after lens qualification");
    std::printf("native_hud_camera_test: checks=%u failures=%u hardware=0\n",checks,failures);
    observer=nullptr;return failures;
}
} // namespace edvr::native_hud_camera_test

inline void nativeHudCameraCases(void (*check)(bool,const char*)) {
    (void)edvr::native_hud_camera_test::run(check);
}
