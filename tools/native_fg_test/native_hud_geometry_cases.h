#pragma once
#include "../../src/d3d11/native_hud_phase_math.h"
#include "../../src/d3d11/native_hud_phase_bridge.h"
#include <array>
#include <cstdio>
#include <cstring>

namespace edvr::openxr::fgtest::nativehud {
namespace phase=edvr::native_hud_phase;
using V=std::array<double,3>;
using Q=std::array<double,4>;
struct Stats {
    double maximumPixels=0,maximumBaselinePixels=0,maximumClipErrorOverW[4]{};
    unsigned baselineFailures=0,seatedCases=0,headLockedCases=0,attachmentDifferences=0;
    double maximumAttachmentPixels=0,maximumWrongTargetPixels=0;
};
// Independent oracle: quaternion sandwich and relative exponential, rather
// than production rotation matrices and weighted endpoint SLERP implementation.
inline Q mul(const Q& a,const Q& b) {
    return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
        a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
        a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
        a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
}
inline Q conj(Q q) {for(unsigned i=0;i<3;++i)q[i]=-q[i];return q;}
inline Q unit(Q q) {double n=0;for(auto v:q)n+=v*v;n=std::sqrt(n);for(auto&v:q)v/=n;return q;}
inline V turn(Q q,const V& v) {q=unit(q);const auto p=mul(mul(q,{v[0],v[1],v[2],0}),conj(q));return {p[0],p[1],p[2]};}
inline Q angles(double yaw,double pitch,double roll=0) {
    return mul(mul({0,std::sin(yaw/2),0,std::cos(yaw/2)},
        {std::sin(pitch/2),0,0,std::cos(pitch/2)}),{0,0,std::sin(roll/2),std::cos(roll/2)});
}
inline Q quaternion(const EdvrFgView& v) {return {v.orientation[0],v.orientation[1],v.orientation[2],v.orientation[3]};}
inline Q phaseRotation(const EdvrFgView& a,const EdvrFgView& b,double fraction) {
    const auto qa=unit(quaternion(a));auto delta=unit(mul(conj(qa),unit(quaternion(b))));
    if(delta[3]<0)for(auto&v:delta)v=-v;
    const double angle=std::atan2(std::sqrt(delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2]),delta[3]);
    Q step{0,0,0,1};
    if(angle>1.e-10) {const double k=std::sin(fraction*angle)/std::sin(angle);
        step={delta[0]*k,delta[1]*k,delta[2]*k,std::cos(fraction*angle)};}
    return unit(mul(qa,step));
}
// A fixed head-local point placed in world space, independent of production pose helpers.
inline V worldHeadAnchor(const Q& head,const V& position,const V& local) {
    auto point=turn(head,local);
    for(unsigned k=0;k<3;++k)point[k]+=position[k];
    return point;
}
using Frame = EdvrNativeTemporalFrame;
// Build the real bridge DTO; wire version/size validation belongs to its publisher.
inline phase::Source snapshotOf(const Frame& a,const Frame& b,const phase::Endpoints& endpoints,unsigned multiplier) {
    phase::Source dto;dto.temporalPrevious=a;dto.temporalCurrent=b;
    dto.multiplier=multiplier;dto.historyGeneration=37;
    for(auto* wire:{&dto.previous,&dto.current}) {
        wire->size=sizeof(*wire);wire->version=EDVR_NATIVE_FRAME_GENERATION_VERSION_1;
        wire->generation=endpoints.generation;wire->referenceGeneration=endpoints.referenceGeneration;
        wire->configGeneration=3;wire->width=1780;wire->height=1920;
    }
    dto.previous.sequence=endpoints.previousSequence;dto.current.sequence=endpoints.currentSequence;
    for(unsigned eye=0;eye<2;++eye){dto.previous.views[eye]=endpoints.previous[eye];dto.current.views[eye]=endpoints.current[eye];}
    return dto;
}
// Fixture attestation supplies identities explicitly, without a shader-family lookup.
inline void identity(Frame& frame,uint64_t sequence) {
    frame.size=sizeof(frame);frame.version=EDVR_NATIVE_TEMPORAL_VERSION_1;
    frame.generation=9;frame.referenceGeneration=7;frame.sequence=sequence;
}

inline void rows(Q q,V p,float out[12]) {
    for(unsigned col=0;col<3;++col) {
        V basis{};basis[col]=1;const auto axis=turn(q,basis);
        for(unsigned row=0;row<3;++row)out[row*4+col]=float(axis[row]);
    }
    for(unsigned row=0;row<3;++row)out[row*4+3]=float(p[row]);
}
inline V eyePosition(const Frame& frame,unsigned eye) {
    V p{};
    for(unsigned row=0;row<3;++row) {p[row]=frame.head[row*4+3];
        for(unsigned k=0;k<3;++k)p[row]+=double(frame.head[row*4+k])*frame.eyeToHead[eye][k*4+3];}
    return p;
}
// Independent 4x4 off-axis projection written as four row dot-products.
inline std::array<double,4> project(const V& p,const double tangents[4],double ndc,bool actual) {
    const double l=tangents[0],r=tangents[1],d=tangents[2],u=tangents[3];
    const double projection[4][4]={{2/(r-l),0,(r+l)/(r-l),0},
        {0,2/(u-d),(u+d)/(u-d),0},{0,0,actual?-.002:0,actual?.025:0},{0,0,-1,0}};
    std::array<double,4> out{};const double h[4]={p[0],p[1],p[2],1};
    for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)out[row]+=projection[row][col]*h[col];
    if(!actual)out[2]=ndc*out[3];
    return out;
}
template<class Check> void geometryCases(Check check,Stats& stats) {
    const double motions[][6]={{0,0,0,0,0,0},{.42,0,0,0,0,0},{0,-.31,0,0,0,0},
        {0,0,.041,-.027,.063,0},{.42,-.31,.041,-.027,.063,-.05},{1.1,.52,-.13,.08,-.12,-.05},
        {0,0,0,0,0,.27}};
    for(unsigned multiplier:{2u,3u})for(unsigned phaseIndex=0;phaseIndex<multiplier;++phaseIndex)
    for(double scale:{.5,1.,1.3,2.})for(double cant:{0.,.16})for(unsigned seatCase:{0u,1u,2u})for(const auto& motion:motions) {
        Frame a{},b{};identity(a,10);identity(b,11);
        const Q headA=angles(-.07,.04,.02),headB=angles(-.07+motion[0],.04+motion[1],.02+motion[5]);
        const V posA{.1,-.2,.3},posB{.1+motion[2],-.2+motion[3],.3+motion[4]};
        const Q seatQ=seatCase==1?angles(.63,-.38,.21):seatCase==2?angles(3.0,.17,-.08):Q{0,0,0,1};
        const V seatTranslation=seatCase?V{1.1,-.4,2.3}:V{0,0,0};
        const auto seatedPosition=[&](V p){for(unsigned k=0;k<3;++k)p[k]-=seatTranslation[k];return turn(conj(seatQ),p);};
        rows(mul(conj(seatQ),headA),seatedPosition(posA),a.head);
        rows(mul(conj(seatQ),headB),seatedPosition(posB),b.head);
        phase::Endpoints endpoints;endpoints.generation=9;endpoints.previousSequence=10;endpoints.currentSequence=11;
        endpoints.referenceGeneration=7;endpoints.verifiedPhysicalViews=true;
        for(unsigned eye=0;eye<2;++eye) {
            const double sign=eye?1.:-1.;const Q eyeQ=angles(sign*cant,.025*sign);
            const V physicalOffset{sign*.032,.003,-.012};
            // Established scale changes eye origins only, around pair midpoint.
            const V gameOffset{sign*.032/scale,.003,-.012};
            rows(eyeQ,gameOffset,a.eyeToHead[eye]);rows(eyeQ,gameOffset,b.eyeToHead[eye]);
            for(unsigned endpoint=0;endpoint<2;++endpoint) {
                auto& wire=endpoint?endpoints.current[eye]:endpoints.previous[eye];
                const auto hq=endpoint?headB:headA;const auto hp=endpoint?posB:posA;
                const auto q=mul(hq,eyeQ);const auto offset=turn(hq,physicalOffset);
                for(unsigned k=0;k<4;++k)wire.orientation[k]=float(q[k]);
                // Exercise the quaternion double-cover, including shortest-path choice.
                if(endpoint && eye)for(auto& v:wire.orientation)v=-v;
                for(unsigned k=0;k<3;++k)wire.position[k]=float(hp[k]+offset[k]);
                const float fov[4]={float(-.67+eye*.035+endpoint*.015),float(.91-eye*.04-endpoint*.02),
                    float(.79+endpoint*.023),float(-.61-endpoint*.017)};
                for(unsigned k=0;k<4;++k)wire.fov[k]=fov[k];
                auto& frame=endpoint?b:a;
                frame.frusta[eye][0]=float(std::tan(fov[0]));frame.frusta[eye][1]=float(std::tan(fov[1]));
                frame.frusta[eye][2]=float(std::tan(fov[3]));frame.frusta[eye][3]=float(std::tan(fov[2]));
            }
        }
        for(unsigned eye=0;eye<2;++eye)for(bool actual:{false,true})
        for(auto attachment:{phase::Attachment::ReferenceSpace,phase::Attachment::HeadLocked}) {
            phase::DrawGeometry source;source.generation=9;source.eye=eye;source.sequence=11;source.referenceGeneration=7;
            source.verifiedProjection=source.clipWIsMetres=source.verifiedGeometry=true;
            source.attachment=attachment;
            source.depth=actual?phase::Depth::VerifiedDeviceLaw:phase::Depth::PreserveNdc;
            source.depthA=.002;source.depthB=.025;
            // Different source raster tangents protect effective zoom/jitter accounting.
            const auto& bt=b.frusta[eye];
            source.tangents={bt[0]*.82f+.004f,bt[1]*.82f+.004f,bt[2]*.82f-.003f,bt[3]*.82f-.003f};
            phase::Mapping mapping;
            const bool admitted=phase::prepareGamePhase(source,a,b,endpoints,multiplier,phaseIndex,mapping)==phase::Refusal::None;
            check(admitted,attachment==phase::Attachment::HeadLocked ? "proven HeadLocked geometry admitted" :
                "verified reference-space game/physical phase geometry admitted");
            if(!admitted)continue;
            if(seatCase)++stats.seatedCases;
            if(attachment==phase::Attachment::HeadLocked)++stats.headLockedCases;
            const auto dto=snapshotOf(a,b,endpoints,multiplier);
            phase::DrawRaster raster;raster.targetWidth=1780;raster.targetHeight=1920;raster.viewportCount=1;
            raster.viewportWidth=1780;raster.viewportHeight=1920;
            raster.jitterX=eye?-.4375f:.3125f;raster.jitterY=eye?.375f:-.28125f;
            phase::Mapping dtoMapping;
            const bool dtoAdmitted=phase::preparePhaseSource(dto,source,raster,phaseIndex,dtoMapping)==phase::Refusal::None;
            check(dtoAdmitted,"bridge Source admits coherent full-eye draw without camera-guide readiness");
            if(!dtoAdmitted)continue;
            float affine[4][4]{};
            const bool affineValid=phase::affineRasterMatrix(dtoMapping,affine);
            check(affineValid,"phase raster matrix accepts verified geometry");
            if(!affineValid)continue;
            check(dtoMapping.historyGeneration==37,"DTO historyGeneration binds the returned mapping");
            for(unsigned k=0;k<4;++k)check(dtoMapping.constants.targetTangents[k]==mapping.constants.targetTangents[k],
                "source draw jitter never reaches unjittered target phase frustum");
            const double fraction=phaseIndex?double(float(phaseIndex)/float(multiplier)):1.;
            const auto rq=mul(conj(seatQ),phaseRotation(endpoints.previous[eye],endpoints.current[eye],fraction));
            const auto qb=mul(conj(seatQ),quaternion(endpoints.current[eye]));
            const V pa=eyePosition(a,eye),pb=eyePosition(b,eye);
            V pp{};for(unsigned k=0;k<3;++k)pp[k]=pa[k]+fraction*(pb[k]-pa[k]);
            EdvrFgView headWireA{},headWireB{};
            for(unsigned k=0;k<4;++k){headWireA.orientation[k]=float(headA[k]);headWireB.orientation[k]=float(headB[k]);}
            const auto headPhase=phaseRotation(headWireA,headWireB,fraction);
            V headPosition{};for(unsigned k=0;k<3;++k)headPosition[k]=posA[k]+fraction*(posB[k]-posA[k]);
            auto referenceSource=source;referenceSource.attachment=phase::Attachment::ReferenceSpace;
            phase::Mapping referenceMapping;
            check(phase::prepareGamePhase(referenceSource,a,b,endpoints,multiplier,phaseIndex,referenceMapping)==phase::Refusal::None,
                "reference-space counterexample control admitted");
            if(!phaseIndex) {
                for(unsigned row=0;row<3;++row) {
                    check(std::fabs(mapping.constants.translation[row])<1.e-7,"phase zero has no attachment translation");
                    for(unsigned col=0;col<3;++col)check(std::fabs(mapping.constants.rotation[row][col]-(row==col?1.f:0.f))<1.e-7,
                        "phase zero retains B identity rotation");
                }
                const auto target=phase::endpointView(endpoints.current[eye]);
                check(std::memcmp(&target.pose,&mapping.physicalPhaseView.pose,sizeof(XrPosef))==0,
                    "phase zero retains exact physical B pose");
            }
            double targetTan[4]{};
            const unsigned angleIndex[4]={0,1,3,2};
            for(unsigned k=0;k<4;++k) {const auto& av=endpoints.previous[eye];const auto& bv=endpoints.current[eye];
                targetTan[k]=std::tan(av.fov[angleIndex[k]]+fraction*(bv.fov[angleIndex[k]]-av.fov[angleIndex[k]]));}
            const double sourceTan[4]={source.tangents.left,source.tangents.right,source.tangents.top,source.tangents.bottom};
            for(double depth:{.25,1.3,5.,500.})for(double x:{-.18,0.,.21})for(double y:{-.12,.09}) {
                V local{x*depth,y*depth,-depth};
                V worldB{},worldTarget{};
                if(attachment==phase::Attachment::HeadLocked) {
                    // The same head-local point is anchored at B and at phase t.
                    // Build natural world points first, then change to the fixed seated basis.
                    worldB=seatedPosition(worldHeadAnchor(headB,posB,local));
                    worldTarget=seatedPosition(worldHeadAnchor(headPhase,headPosition,local));
                    V eyeRelative{};for(unsigned k=0;k<3;++k)eyeRelative[k]=worldB[k]-pb[k];
                    local=turn(conj(qb),eyeRelative);
                } else {
                    const auto rotated=turn(qb,local);
                    for(unsigned k=0;k<3;++k)worldB[k]=worldTarget[k]=pb[k]+rotated[k];
                }
                V difference{};for(unsigned k=0;k<3;++k)difference[k]=worldTarget[k]-pp[k];
                const auto expectedLocal=turn(conj(rq),difference);
                const auto original=project(local,sourceTan,.73,actual);
                const auto expected=project(expectedLocal,targetTan,.73,actual);
                if(attachment==phase::Attachment::HeadLocked) {
                    const V offset{b.eyeToHead[eye][3],b.eyeToHead[eye][7],b.eyeToHead[eye][11]};
                    const auto wrongTarget=seatedPosition(worldHeadAnchor(headPhase,headPosition,offset));
                    V wrongDifference{};for(unsigned k=0;k<3;++k)wrongDifference[k]=worldTarget[k]-wrongTarget[k];
                    const auto wrong=project(turn(conj(rq),wrongDifference),targetTan,.73,actual);
                    for(unsigned k=0;k<2;++k)stats.maximumWrongTargetPixels=std::fmax(stats.maximumWrongTargetPixels,
                        1780*std::fabs(wrong[k]/wrong[3]-expected[k]/expected[3]));
                }
                float clip[4]{},result[4]{};for(unsigned k=0;k<4;++k)clip[k]=float(original[k]);
                check(phase::transform(mapping,clip,result)==phase::Refusal::None,"finite clip transformed");
                for(unsigned k=0;k<4;++k) {
                    const double error=std::fabs(result[k]-expected[k]);
                    stats.maximumClipErrorOverW[k]=std::fmax(stats.maximumClipErrorOverW[k],error/(1+std::fabs(expected[3])));
                    // Clip X/Y can nearly cancel for a 500 m vertex. Bound
                    // absolute float error by homogeneous distance, not by
                    // the tiny residual component; retain the pixel bound.
                    const double tolerance=3.e-6*(1+std::fabs(expected[3]));
                    check(error<tolerance,"clip components match independent world-point projection");
                }
                double pixelError=0,oldError=0;
                for(unsigned k=0;k<2;++k) {
                    pixelError=std::fmax(pixelError,1780*std::fabs(result[k]/result[3]-expected[k]/expected[3]));
                    oldError=std::fmax(oldError,1780*std::fabs(clip[k]/clip[3]-expected[k]/expected[3]));
                }
                if(attachment==phase::Attachment::HeadLocked) {
                    float referenceResult[4]{};
                    check(phase::transform(referenceMapping,clip,referenceResult)==phase::Refusal::None,
                        "reference-space counterexample transforms the same B clip");
                    V fixedDifference{};for(unsigned k=0;k<3;++k)fixedDifference[k]=worldB[k]-pp[k];
                    const auto fixedExpected=project(turn(conj(rq),fixedDifference),targetTan,.73,actual);
                    double separation=0;
                    for(unsigned k=0;k<2;++k) {
                        check(1780*std::fabs(referenceResult[k]/referenceResult[3]-fixedExpected[k]/fixedExpected[3])<.02,
                            "reference-space control keeps the B world point fixed");
                        separation=std::fmax(separation,1780*std::fabs(referenceResult[k]/referenceResult[3]-result[k]/result[3]));
                    }
                    stats.maximumAttachmentPixels=std::fmax(stats.maximumAttachmentPixels,separation);
                    if(separation>1)++stats.attachmentDifferences;
                }
                stats.maximumPixels=std::fmax(stats.maximumPixels,pixelError);
                stats.maximumBaselinePixels=std::fmax(stats.maximumBaselinePixels,oldError);
                check(pixelError<.02,"3560-pixel independent projection bound");
                if(oldError>=.02)++stats.baselineFailures;
                // Independent raster-jitter oracle: move content in pixel
                // space by the supplied game draw jitter, then project back.
                // Does not call the production temporalJitterToTangents helper.
                const double dx=-double(raster.jitterX)*(double(bt[1])-bt[0])/raster.targetWidth;
                const double dy=double(raster.jitterY)*(double(bt[3])-bt[2])/raster.targetHeight;
                const double jitteredTan[4]={bt[0]+dx,bt[1]+dx,bt[2]+dy,bt[3]+dy};
                const auto jittered=project(local,jitteredTan,.73,actual);
                float jitteredClip[4]{},dtoResult[4]{};
                for(unsigned k=0;k<4;++k)jitteredClip[k]=float(jittered[k]);
                check(phase::transform(dtoMapping,jitteredClip,dtoResult)==phase::Refusal::None,
                    "DTO transform accepts actual jittered game clip");
                double dtoPixels=0;
                for(unsigned k=0;k<2;++k)dtoPixels=std::fmax(dtoPixels,
                    1780*std::fabs(dtoResult[k]/dtoResult[3]-expected[k]/expected[3]));
                stats.maximumPixels=std::fmax(stats.maximumPixels,dtoPixels);
                check(dtoPixels<.02,"DTO jitter removal matches independent world-point projection");
                // Affine pair input uses ONE, not original clip Z, for translation.
                const double affineInput[4]={jitteredClip[0],jitteredClip[1],1,jitteredClip[3]};
                double rasterClip[4]{};
                for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)
                    rasterClip[row]+=double(affine[row][col])*affineInput[col];
                double affinePixels=0;
                for(unsigned k=0;k<2;++k)affinePixels=std::fmax(affinePixels,
                    1780*std::fabs(rasterClip[k]/rasterClip[3]-expected[k]/expected[3]));
                stats.maximumPixels=std::fmax(stats.maximumPixels,affinePixels);
                check(affinePixels<.02,"affine phase XY matches independent jittered world-point projection");
                check(std::fabs(rasterClip[3]-expected[3])<3.e-6*(1+std::fabs(expected[3])),
                    "affine phase W retains independently projected distance");
            }
            // The physical XR phase remains exactly the publisher's result.
            const auto physical=phaseIndex?edvr::openxr::fgschedule::view(endpoints.previous[eye],endpoints.current[eye],float(fraction)):
                phase::endpointView(endpoints.current[eye]);
            check(std::memcmp(&physical.pose,&mapping.physicalPhaseView.pose,sizeof(XrPosef))==0,
                "physical pose uses exact publisher contract");
            check(std::memcmp(&physical.fov,&mapping.physicalPhaseView.fov,sizeof(XrFovf))==0,
                "physical FOV uses exact publisher angle interpolation");
        }
    }
}

template<class Check> void negativeCases(Check check,phase::Attachment attachment) {
    Frame a{},b{};identity(a,10);identity(b,11);
    rows({0,0,0,1},{0,0,0},a.head);rows({0,0,0,1},{0,0,0},b.head);
    phase::Endpoints endpoints;endpoints.generation=9;endpoints.previousSequence=10;
    endpoints.currentSequence=11;endpoints.referenceGeneration=7;endpoints.verifiedPhysicalViews=true;
    for(unsigned eye=0;eye<2;++eye) {
        rows({0,0,0,1},{eye?.032:-.032,0,0},a.eyeToHead[eye]);
        rows({0,0,0,1},{eye?.032:-.032,0,0},b.eyeToHead[eye]);
        for(auto* wire:{&endpoints.previous[eye],&endpoints.current[eye]}) {
            wire->orientation[3]=1;wire->position[0]=eye?.032f:-.032f;
            wire->fov[0]=wire->fov[3]=-.7f;wire->fov[1]=wire->fov[2]=.8f;
        }
        for(auto* frame:{&a,&b}) {
            frame->frusta[eye][0]=frame->frusta[eye][2]=-.8f;
            frame->frusta[eye][1]=frame->frusta[eye][3]=1.f;
        }
    }
    phase::DrawGeometry source;source.generation=9;source.sequence=11;source.referenceGeneration=7;source.eye=0;
    source.verifiedProjection=source.clipWIsMetres=source.verifiedGeometry=true;
    source.tangents={-.8f,1.f,-.8f,1.f};source.attachment=attachment;
    source.depth=phase::Depth::PreserveNdc;
    phase::Mapping good;
    check(phase::prepareGamePhase(source,a,b,endpoints,3,1,good)==phase::Refusal::None,"negative fixture valid control");
    const auto refuse=[&](phase::DrawGeometry s,Frame previous,Frame current,phase::Endpoints e,
        phase::Refusal expected,unsigned multiplier=3,unsigned index=1) {
        auto preserved=good;
        check(phase::prepareGamePhase(s,previous,current,e,multiplier,index,preserved)==expected,"specific unsafe fact refused");
        check(std::memcmp(&preserved.constants,&good.constants,sizeof(good.constants))==0 && preserved.valid,
            "refusal preserves caller mapping");
    };
    auto s=source;s.clipWIsMetres=false;refuse(s,a,b,endpoints,phase::Refusal::UnknownFacts);
    s=source;s.verifiedGeometry=false;refuse(s,a,b,endpoints,phase::Refusal::UnknownFacts);
    s=source;s.verifiedProjection=false;refuse(s,a,b,endpoints,phase::Refusal::UnknownFacts);
    auto e=endpoints;e.verifiedPhysicalViews=false;refuse(source,a,b,e,phase::Refusal::UnknownFacts);
    s=source;s.attachment=phase::Attachment::Unknown;refuse(s,a,b,endpoints,phase::Refusal::Attachment);
    // Direct prepare has no head endpoints to realize an attachment. It must
    // still refuse HeadLocked even when all other geometry facts are supplied.
    s=source;s.attachment=phase::Attachment::HeadLocked;s.gameEye=phase::endpointView(endpoints.current[0]).pose;
    auto direct=good;
    check(phase::prepare(s,endpoints,3,1,direct)==phase::Refusal::Attachment &&
        std::memcmp(&direct.constants,&good.constants,sizeof(good.constants))==0,
        "HeadLocked without head-motion proof remains refused");
    s=source;s.eye=2;refuse(s,a,b,endpoints,phase::Refusal::SourceIdentity);
    s=source;s.sequence=10;refuse(s,a,b,endpoints,phase::Refusal::SourceIdentity);
    s=source;s.referenceGeneration=8;refuse(s,a,b,endpoints,phase::Refusal::SourceIdentity);
    s=source;s.generation=8;refuse(s,a,b,endpoints,phase::Refusal::SourceIdentity);
    s=source;s.depth=phase::Depth::Unknown;refuse(s,a,b,endpoints,phase::Refusal::Depth);
    s=source;s.depth=phase::Depth::VerifiedDeviceLaw;s.depthA=(std::numeric_limits<double>::infinity)();
    refuse(s,a,b,endpoints,phase::Refusal::Depth);
    s=source;s.tangents.right=s.tangents.left;refuse(s,a,b,endpoints,phase::Refusal::Projection);
    s=source;s.tangents.top=(std::numeric_limits<float>::quiet_NaN)();refuse(s,a,b,endpoints,phase::Refusal::Projection);
    for(unsigned multiplier:{0u,1u,4u})refuse(source,a,b,endpoints,phase::Refusal::Phase,multiplier);
    refuse(source,a,b,endpoints,phase::Refusal::Phase,3,3);
    auto f=b;f.generation=10;refuse(source,a,f,endpoints,phase::Refusal::SourceIdentity);
    f=b;f.referenceGeneration=8;refuse(source,a,f,endpoints,phase::Refusal::SourceIdentity);
    f=b;f.sequence=12;refuse(source,a,f,endpoints,phase::Refusal::SourceIdentity);
    f=b;f.head[0]=0;refuse(source,a,f,endpoints,phase::Refusal::Pose);
    f=b;f.eyeToHead[0][7]=(std::numeric_limits<float>::quiet_NaN)();refuse(source,a,f,endpoints,phase::Refusal::Pose);
    for(unsigned endpoint=0;endpoint<2;++endpoint)for(unsigned lane:{0u,3u,7u,11u}) {
        auto badA=a,badB=b;auto& bad=endpoint?badB:badA;
        bad.head[lane]=(std::numeric_limits<float>::quiet_NaN)();
        refuse(source,badA,badB,endpoints,phase::Refusal::Pose);
    }
    f=b;f.head[3]=(std::numeric_limits<float>::infinity)();refuse(source,a,f,endpoints,phase::Refusal::Pose);
    f=b;rows(angles(.1,0),{0,0,0},f.head);refuse(source,a,f,endpoints,phase::Refusal::Pose);
    e=endpoints;e.current[0].orientation[3]=0;refuse(source,a,b,e,phase::Refusal::Pose);
    e=endpoints;e.current[0].fov[0]=e.current[0].fov[1];refuse(source,a,b,e,phase::Refusal::Projection);
    for(float badW:{0.f,-1.f,(std::numeric_limits<float>::infinity)()}) {
        const float input[4]={0,0,.025f,badW};float out[4]={1,2,3,4};
        check(phase::transform(good,input,out)==phase::Refusal::Vertex && out[0]==1 && out[3]==4,
            "nonpositive or nonfinite source W refuses whole capture without overwriting output");
    }
    float point[4]={0,0,.025f,1},out[4]{};auto behind=good;behind.constants.translation[2]=2;
    check(phase::transform(behind,point,out)==phase::Refusal::None && out[3]<0,
        "target behind-eye corner remains for homogeneous clipping instead of depth clamp");
    check(phase::transform({},point,out)==phase::Refusal::UnknownFacts,"unprepared mapping refused");
    auto dto=snapshotOf(a,b,endpoints,3);
    phase::DrawRaster raster;raster.targetWidth=1780;raster.targetHeight=1920;raster.viewportCount=1;
    raster.viewportWidth=1780;raster.viewportHeight=1920;
    phase::Mapping dtoMapping;
    check(phase::preparePhaseSource(dto,source,raster,1,dtoMapping)==phase::Refusal::None,"DTO negative valid control");
    for(unsigned fault=0;fault<13;++fault) {
        auto bad=raster;
        switch(fault){case 0:bad.viewportX=1;break;case 1:bad.viewportY=1;break;
        case 2:bad.viewportWidth=1779;break;case 3:bad.viewportHeight=1919;break;
        case 4:bad.viewportCount=2;break;case 5:bad.targetWidth=0;break;
        case 6:bad.jitterX=(std::numeric_limits<float>::quiet_NaN)();break;
        case 7:bad.targetHeight=0;break;case 8:bad.viewportCount=0;break;
        case 9:bad.viewportWidth=1781;break;case 10:bad.viewportX=-1;break;
        case 11:bad.viewportHeight=(std::numeric_limits<float>::infinity)();break;
        default:bad.jitterY=(std::numeric_limits<float>::infinity)();break;}
        auto preserved=dtoMapping;
        check(phase::preparePhaseSource(dto,source,bad,1,preserved)==phase::Refusal::Viewport,
            "partial, multiple, unknown or nonfinite source viewport refused");
        check(preserved.historyGeneration==dtoMapping.historyGeneration && std::memcmp(&preserved.constants,&dtoMapping.constants,sizeof(good.constants))==0,
            "DTO raster refusal preserves mapping and historyGeneration");
    }
    for(unsigned fault=0;fault<10;++fault) {
        auto bad=dto;
        switch(fault) {
        case 0:bad.historyGeneration=0;break;
        case 1:bad.previous.generation=0;break;
        case 2:++bad.current.generation;break;
        case 3:bad.previous.sequence=0;break;
        case 4:bad.previous.sequence=bad.current.sequence;break;
        case 5:bad.previous.sequence=bad.current.sequence+1;break;
        case 6:++bad.current.referenceGeneration;break;
        case 7:++bad.temporalCurrent.sequence;break;
        case 8:++bad.temporalPrevious.referenceGeneration;break;
        default:++bad.temporalCurrent.generation;break;
        }
        auto preserved=dtoMapping;
        check(phase::preparePhaseSource(bad,source,raster,1,preserved)==phase::Refusal::SourceIdentity,
            "bridge Source refuses unknown, stale or mismatched identity");
        check(preserved.historyGeneration==dtoMapping.historyGeneration &&
            std::memcmp(&preserved.constants,&dtoMapping.constants,sizeof(dtoMapping.constants))==0,
            "source identity refusal preserves prepared mapping");
    }
    // A moving reference-space basis cannot be confused with a fixed seated transform.
    auto shifted=dto;shifted.current.views[0].position[1]+=.01f;shifted.current.views[1].position[1]+=.01f;
    check(phase::preparePhaseSource(shifted,source,raster,1,dtoMapping)==phase::Refusal::Pose,
        "inconsistent A/B midpoint translation refuses the source basis");
}

} // namespace edvr::openxr::fgtest::nativehud

namespace edvr::openxr::fgtest {
template<class Check> void runNativeHudGeometryCases(Check check) {
    nativehud::Stats stats;
    nativehud::geometryCases(check,stats);
    // Both proven attachment modes retain every refusal and output-preservation check.
    for(auto attachment:{nativehud::phase::Attachment::ReferenceSpace,nativehud::phase::Attachment::HeadLocked})
        nativehud::negativeCases(check,attachment);
    check(stats.seatedCases>0,"nonidentity seated-basis positive controls executed");
    check(stats.headLockedCases>0,"proven HeadLocked positive controls executed");
    check(stats.attachmentDifferences>0 && stats.maximumAttachmentPixels>1,
        "HeadLocked differs from ReferenceSpace for the same B geometry");
    check(stats.maximumWrongTargetPixels>1,
        "head interpolation plus eye offset fails the composed-eye target oracle");
    check(stats.baselineFailures>0 && stats.maximumBaselinePixels>1,
        "unchanged source clip fails the independent moving-eye oracle");
    std::printf("native HUD attachment: head_locked_cases=%u counterexamples=%u max_difference_3560px=%.9g wrong_target_error_3560px=%.9g\n",
        stats.headLockedCases,stats.attachmentDifferences,stats.maximumAttachmentPixels,stats.maximumWrongTargetPixels);
    std::printf("native HUD geometry: seated_cases=%u max_error_3560px=%.9g unchanged_clip_failures=%u max_unchanged_error=%.9g\n",
        stats.seatedCases,stats.maximumPixels,stats.baselineFailures,stats.maximumBaselinePixels);
}
} // namespace edvr::openxr::fgtest
