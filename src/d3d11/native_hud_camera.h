#pragma once
// Copied world-camera evidence and its join to the announced native HUD pair.
// Capture belongs to temporal_pass; no camera is selected or inferred here.
#include "native_hud_phase_bridge.h"
#include "native_hud_phase_math.h"
#include "native_hud_projection.h"
#include "journal_watch.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace edvr::native_hud_camera {
// Published by uiLayerConfigure on startup and live settings refresh.
inline std::atomic<bool> diagnosticProbesEnabled{false};

// Status.json changes also identify live training sessions, which need not
// write LoadGame. An initial read alone may be left over from another run.
// This signal controls diagnostic sampling only.
inline const char* probeSession(const JournalRawStatus& status,bool occupied,uint64_t now) noexcept {
    if(status.gameplay)return "journal";
    if(status.active&&occupied&&status.statusContentRevision>1&&status.statusContentMs&&
       status.statusContentMs<=now&&now-status.statusContentMs<=5000)return "status";
    return nullptr;
}
inline const char* probeSession(uint64_t now) noexcept {
    const auto status=journalRawStatus();
    const bool occupied=!status.gameplay&&((journalStatusSeatedKnown()&&journalStatusSeated())||
                                           (journalOnFootKnown()&&journalOnFoot()));
    return probeSession(status,occupied,now);
}
struct Sample {
    float rows[12]{}; // actual scene CB view->world, +Z forward
    uint64_t sequence=0,generation=0,referenceGeneration=0,vertexShader=0;
    uintptr_t resource=0; // diagnostic identity only; never dereferenced
    uint32_t firstConstant=0,constantCount=0,sceneFrame=0,drawOrdinal=0;
    bool valid=false;
};
struct Pair { Sample previous,current; };
using PairProvider=bool (*)(unsigned,uint64_t,uint64_t,Pair&);
inline std::atomic<PairProvider> pairProvider{nullptr};
// CPU metadata only; missing/failed providers preserve the caller's output.
inline bool readPair(unsigned eye,uint64_t previousSequence,uint64_t currentSequence,Pair& out) noexcept {
    const auto provider=pairProvider.load(std::memory_order_acquire);
    if(!provider)return false;
    try {
        Pair candidate;
        if(!provider(eye,previousSequence,currentSequence,candidate))return false;
        out=candidate;return true;
    } catch(...) { return false; }
}
enum class Refusal { None,Unavailable,SourceIdentity,BoundCamera,CameraRows,ReferenceChange };
inline constexpr double kPositionTolerance=1.e-5,kQuaternionTolerance=1.e-6;

// Exact source names, rather than whichever two captures happen to be newest.
// Failure preserves the caller's output, including across missing-frame gaps.
inline bool select(const Sample& previous,const Sample& current,uint64_t previousSequence,
                   uint64_t currentSequence,Pair& out) noexcept {
    if(!previous.valid || !current.valid || !previousSequence || previousSequence>=currentSequence ||
       previous.sequence!=previousSequence || current.sequence!=currentSequence)return false;
    out={previous,current};return true;
}

inline bool finiteRows(const float rows[12]) noexcept {
    if(!rows || !temporalRowsAreRotation(rows))return false;
    for(unsigned i=0;i<12;++i)if(!std::isfinite(rows[i]))return false;
    return true;
}

// Native capture retries independently of the legacy first-draw record. A
// previous frame's valid sample never closes the current frame's search.
inline bool needsCapture(const Sample& sample,uint32_t sceneFrame,uint64_t sequence) noexcept {
    return !sample.valid || sample.sceneFrame!=sceneFrame || sample.sequence!=sequence;
}

enum class CandidateRefusal { None,Source,Viewport,CameraRows,Projection,FieldOfView,BoundConstants,CaptureFault };
inline const char* candidateRefusalName(CandidateRefusal reason) noexcept {
    switch(reason){
    case CandidateRefusal::None:return "qualified";
    case CandidateRefusal::Source:return "source_or_eye";
    case CandidateRefusal::Viewport:return "source_viewport";
    case CandidateRefusal::CameraRows:return "camera_rows";
    case CandidateRefusal::Projection:return "scene_projection";
    case CandidateRefusal::FieldOfView:return "source_fov";
    case CandidateRefusal::BoundConstants:return "bound_constants";
    case CandidateRefusal::CaptureFault:return "capture_fault";
    }
    return "unknown";
}

// The owner supplies this sequence's advertised frustum and tangent shift.
// This proves a consistent eye lens, not camera identity: qualify still joins
// the HUD camera and tests the independently captured A/B reference transform.
inline CandidateRefusal captureProjection(const native_hud_projection::Scene& scene,
                                         const openxr::RawFov& expected,
                                         native_hud_projection::Measured* out=nullptr) noexcept {
    native_hud_projection::Measured measured;
    if(!native_hud_projection::measure(scene,measured))return CandidateRefusal::Projection;
    if(!native_hud_phase::usableTangents(expected) ||
       !native_hud_projection::matches(measured,expected))return CandidateRefusal::FieldOfView;
    if(out)*out=measured;
    return CandidateRefusal::None;
}

// Origin comparisons are absolute: a large world coordinate must not grant
// metres of tolerance. Both captures contain the same shader-visible floats.
inline bool sameRows(const float a[12],const float b[12]) noexcept {
    if(!finiteRows(a) || !finiteRows(b))return false;
    for(unsigned i=0;i<12;++i)
        if(std::fabs(double(a[i])-b[i])>((i%4==3)?kPositionTolerance:1.e-5))return false;
    return true;
}

// Anchor the unknown world/reference transform at A, then predict B using
// the independently captured A->B camera transform. A constant rotation and
// translation cancel; fitting a fresh transform from B would be tautological.
// Unknown ship/body motion changes this transform and refuses the source.
// On success gameEye is reconstructed from captured camera motion, not copied
// from the expected temporal B pose. This grants no attachment or metric-W proof.
inline Refusal qualify(const Pair& cameras,const float hudSceneRows[12],
                       const native_hud_phase::Source& source,unsigned eye,
                       XrPosef& gameEye) noexcept {
    if(eye>1 || !cameras.previous.valid || !cameras.current.valid)return Refusal::Unavailable;
    const Sample* samples[]={&cameras.previous,&cameras.current};
    const EdvrFgSource* endpoints[]={&source.previous,&source.current};
    for(unsigned i=0;i<2;++i)
        if(!samples[i]->sequence || samples[i]->sequence!=endpoints[i]->sequence ||
           samples[i]->generation!=endpoints[i]->generation ||
           samples[i]->referenceGeneration!=endpoints[i]->referenceGeneration)return Refusal::SourceIdentity;
    if(!sameRows(hudSceneRows,cameras.current.rows))return Refusal::BoundCamera;
    if(!finiteRows(cameras.previous.rows) || !finiteRows(cameras.current.rows))return Refusal::CameraRows;
    native_hud_phase::Endpoints physical{},game;
    physical.generation=source.current.generation;physical.referenceGeneration=source.current.referenceGeneration;
    physical.previousSequence=source.previous.sequence;physical.currentSequence=source.current.sequence;
    physical.verifiedPhysicalViews=true;
    for(unsigned e=0;e<2;++e){physical.previous[e]=source.previous.views[e];physical.current[e]=source.current.views[e];}
    if(native_hud_phase::gameEndpoints(source.temporalPrevious,source.temporalCurrent,physical,game)!=
       native_hud_phase::Refusal::None)return Refusal::SourceIdentity;
    double relative[3][4]{};
    if(!temporalRelativeEyeView(cameras.previous.rows,cameras.current.rows,relative))return Refusal::CameraRows;
    const auto a=native_hud_phase::endpointView(game.previous[eye]).pose;
    const auto b=native_hud_phase::endpointView(game.current[eye]).pose;
    double ra[3][3]{},rb[3][3]{},predicted[3][3]{},position[3]{};
    openxr::shareview::rotationOf(a.orientation,ra);openxr::shareview::rotationOf(b.orientation,rb);
    const double pa[]={a.position.x,a.position.y,a.position.z};
    const double pb[]={b.position.x,b.position.y,b.position.z};
    for(unsigned row=0;row<3;++row){
        position[row]=pa[row];
        for(unsigned k=0;k<3;++k){
            position[row]+=ra[row][k]*relative[k][3];
            for(unsigned col=0;col<3;++col)predicted[row][col]+=ra[row][k]*relative[k][col];
        }
        if(!std::isfinite(position[row]) || std::fabs(position[row]-pb[row])>kPositionTolerance)return Refusal::ReferenceChange;
        for(unsigned col=0;col<3;++col)
            if(!std::isfinite(predicted[row][col]) || std::fabs(predicted[row][col]-rb[row][col])>1.e-4)return Refusal::ReferenceChange;
    }
    EdvrFgView measured{};
    if(!native_hud_phase::orientationOf(predicted,measured.orientation))return Refusal::CameraRows;
    for(unsigned i=0;i<3;++i)if(!native_hud_phase::narrow(position[i],measured.position[i]))return Refusal::CameraRows;
    const double expected[]={b.orientation.x,b.orientation.y,b.orientation.z,b.orientation.w};
    double dot=0;for(unsigned i=0;i<4;++i)dot+=measured.orientation[i]*expected[i];
    const double sign=dot<0?-1.:1.;
    for(unsigned i=0;i<4;++i)
        if(std::fabs(measured.orientation[i]-sign*expected[i])>kQuaternionTolerance)return Refusal::ReferenceChange;
    gameEye=native_hud_phase::endpointView(measured).pose;
    return Refusal::None;
}
} // namespace edvr::native_hud_camera
