#pragma once
// Pure geometry mapping between an original HUD draw and a generated phase.
// Pipeline admission, draw attachment evidence and material replay are separate.
#include "../openxr/native_fg_schedule.h"
#include "../openxr/eye_share.h"
#include "../openxr/seat_transform.h"
#include "../openxr/projection_math.h"
#include "../common/temporal_math.h"
#include <limits>

namespace edvr::native_hud_phase {
enum class Attachment { Unknown, ReferenceSpace, HeadLocked };
enum class Depth { Unknown, PreserveNdc, VerifiedDeviceLaw };
enum class Refusal {
    None, UnknownFacts, SourceIdentity, Phase, Attachment, Pose, Projection, Depth, Vertex, Viewport
};

// Caller-supplied evidence, never inferred from a family label or an SR guide.
// gameEye is the effective draw eye in the game endpoint reference space, in
// metres. Physical XR endpoints may use a different, fixed seated-to-natural
// basis; gameEndpoints validates that relation without equating absolute poses.
// Game eye offsets already include the established IPD adjustment. Neither
// head translation nor geometry depth receives a uniform world-scale factor.
struct DrawGeometry {
    XrPosef gameEye{};
    edvr::openxr::RawFov tangents{}; // signed L,R,D,U; includes effective zoom/jitter
    uint64_t generation = 0, sequence = 0, referenceGeneration = 0;
    unsigned eye = 2;
    bool verifiedProjection = false, clipWIsMetres = false, verifiedGeometry = false;
    bool constantWPerPrimitive = false; // normalized sprites: proven original per-instance POSITION input
    Attachment attachment = Attachment::Unknown;
    Depth depth = Depth::Unknown;
    // For VerifiedDeviceLaw, target clip Z = A*target W+B. Caller must prove
    // this depth law for the family; no near-plane or physical scale is guessed.
    double depthA = 0, depthB = 0;
};
struct Endpoints {
    EdvrFgView previous[2]{}, current[2]{}; // physical located eyes, wire convention
    uint64_t generation = 0, previousSequence = 0, currentSequence = 0, referenceGeneration = 0;
    bool verifiedPhysicalViews = false;
};
// Float constants match the shader; geometry construction uses owner helpers.
// All poses use OpenXR axes (+X right,+Y up,-Z forward); clip W is +view distance.
struct Constants {
    float rotation[3][4]{};
    float translation[4]{};
    float sourceTangents[4]{}; // L,R,D,U (not OpenXR's angle order)
    float targetTangents[4]{};
    float depth[4]{}; // A,B, 0 preserve NDC / 1 verified law, reserved
    float reserved[4]{};
};
static_assert(sizeof(Constants) == 128, "eight shader constant registers");
struct Mapping {
    Constants constants{};
    XrView phaseView{XR_TYPE_VIEW};
    XrView physicalPhaseView{XR_TYPE_VIEW};
    bool valid = false;
    uint64_t historyGeneration = 0;
};
struct DrawRaster {
    uint32_t targetWidth=0, targetHeight=0, viewportCount=0;
    float viewportX=0, viewportY=0, viewportWidth=0, viewportHeight=0;
    float jitterX=0, jitterY=0; // g_draw.jx/jy in ORIGINAL game target pixels
};

inline bool poseValid(const XrPosef& p) noexcept {
    const auto& q = p.orientation;
    for (float v : {q.x,q.y,q.z,q.w,p.position.x,p.position.y,p.position.z})
        if (!std::isfinite(v)) return false;
    const double norm = double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w;
    return std::fabs(norm-1.) <= 1.e-3;
}
inline XrView endpointView(const EdvrFgView& v) noexcept {
    XrView out{XR_TYPE_VIEW};
    out.pose = {{v.orientation[0],v.orientation[1],v.orientation[2],v.orientation[3]},
                {v.position[0],v.position[1],v.position[2]}};
    out.fov = {v.fov[0],v.fov[1],v.fov[2],v.fov[3]};
    return out;
}
inline bool usableTangents(const edvr::openxr::RawFov& t) noexcept {
    return std::isfinite(t.left) && std::isfinite(t.right) && std::isfinite(t.top) &&
        std::isfinite(t.bottom) && double(t.right)-t.left > 1.e-6 &&
        double(t.bottom)-t.top > 1.e-6;
}
inline bool narrow(double v, float& out) noexcept {
    if (!std::isfinite(v) || std::fabs(v) > (std::numeric_limits<float>::max)()) return false;
    out = float(v);
    return true;
}

// Build B-clip -> physical phase mapping using the exact publisher SLERP,
// float translation interpolation and ANGLE interpolation (not tangent lerp).
// phase 0 denotes endpoint B, exactly as the wire protocol does. Only 2x/3x
// are proved here. HeadLocked requires prepareGamePhase to realize the head
// attachment first; physical eye endpoints alone cannot prove head motion.
// Any refusal leaves the caller's previous mapping untouched.
inline Refusal prepare(const DrawGeometry& source, const Endpoints& endpoints,
    unsigned multiplier, unsigned phase, Mapping& out) noexcept {
    if (!source.verifiedProjection || !source.clipWIsMetres || !source.verifiedGeometry ||
        !endpoints.verifiedPhysicalViews) return Refusal::UnknownFacts;
    if (source.eye > 1 || !source.generation || source.generation != endpoints.generation ||
        !source.sequence || source.sequence != endpoints.currentSequence ||
        !endpoints.previousSequence || endpoints.previousSequence >= endpoints.currentSequence ||
        !source.referenceGeneration || source.referenceGeneration != endpoints.referenceGeneration)
        return Refusal::SourceIdentity;
    if ((multiplier != 2 && multiplier != 3) || phase >= multiplier) return Refusal::Phase;
    if (source.attachment != Attachment::ReferenceSpace) return Refusal::Attachment;
    if (!poseValid(source.gameEye)) return Refusal::Pose;
    if (!usableTangents(source.tangents)) return Refusal::Projection;
    if (source.depth != Depth::PreserveNdc && source.depth != Depth::VerifiedDeviceLaw)
        return Refusal::Depth;
    if (source.depth == Depth::VerifiedDeviceLaw &&
        (!std::isfinite(source.depthA) || !std::isfinite(source.depthB))) return Refusal::Depth;
    const auto& a = endpoints.previous[source.eye];
    const auto& b = endpoints.current[source.eye];
    for (const auto* wire : {&a,&b}) {
        const auto view = endpointView(*wire);
        edvr::openxr::RawFov checked{};
        if (!poseValid(view.pose)) return Refusal::Pose;
        if (!edvr::openxr::fovToRaw(view.fov,checked)) return Refusal::Projection;
    }
    Mapping candidate;
    candidate.phaseView = phase ? edvr::openxr::fgschedule::view(a,b,float(phase)/float(multiplier))
                                : endpointView(b);
    candidate.physicalPhaseView = candidate.phaseView;
    const auto& target = candidate.phaseView;
    edvr::openxr::RawFov targetTan{};
    if (!poseValid(target.pose) || !edvr::openxr::fovToRaw(target.fov,targetTan)) return Refusal::Pose;
    double rotation[3][3]{}, targetRotation[3][3]{};
    edvr::openxr::shareview::relativeRotation(source.gameEye.orientation,target.pose.orientation,rotation);
    edvr::openxr::shareview::rotationOf(target.pose.orientation,targetRotation);
    const double delta[3] = {double(source.gameEye.position.x)-target.pose.position.x,
        double(source.gameEye.position.y)-target.pose.position.y,
        double(source.gameEye.position.z)-target.pose.position.z};
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned col = 0; col < 3; ++col)
            if (!narrow(rotation[row][col],candidate.constants.rotation[row][col])) return Refusal::Pose;
        double shift = 0;
        for (unsigned col = 0; col < 3; ++col) shift += targetRotation[col][row]*delta[col];
        if (!narrow(shift,candidate.constants.translation[row])) return Refusal::Pose;
    }
    auto& c = candidate.constants;
    const auto& s = source.tangents;
    c.sourceTangents[0]=s.left; c.sourceTangents[1]=s.right;
    c.sourceTangents[2]=s.top; c.sourceTangents[3]=s.bottom;
    c.targetTangents[0]=targetTan.left; c.targetTangents[1]=targetTan.right;
    c.targetTangents[2]=targetTan.top; c.targetTangents[3]=targetTan.bottom;
    if (source.depth == Depth::VerifiedDeviceLaw) {
        if (!narrow(source.depthA,c.depth[0]) || !narrow(source.depthB,c.depth[1])) return Refusal::Depth;
        c.depth[2]=1;
    }
    candidate.valid=true; out=candidate;
    return Refusal::None;
}

// Column-vector matrix -> OpenXR x/y/z/w quaternion. Existing model-pose
// helpers use row-vector conventions, so keep this bounded conversion beside
// its consumer and verify its result with shareview::rotationOf, the owner of
// this convention. The largest-diagonal branches also cover rotations near pi.
inline bool orientationOf(const double r[3][3],float out[4]) noexcept {
    double q[4]{};
    const double trace=r[0][0]+r[1][1]+r[2][2];
    if(trace>0){
        const double scale=2*std::sqrt(trace+1);
        if(!(scale>0) || !std::isfinite(scale))return false;
        q[3]=scale*.25;q[0]=(r[2][1]-r[1][2])/scale;
        q[1]=(r[0][2]-r[2][0])/scale;q[2]=(r[1][0]-r[0][1])/scale;
    }else{
        unsigned i=0;if(r[1][1]>r[i][i])i=1;if(r[2][2]>r[i][i])i=2;
        const unsigned j=(i+1)%3,k=(i+2)%3;
        const double scale=2*std::sqrt(1+r[i][i]-r[j][j]-r[k][k]);
        if(!(scale>0) || !std::isfinite(scale))return false;
        q[i]=scale*.25;q[j]=(r[i][j]+r[j][i])/scale;q[k]=(r[i][k]+r[k][i])/scale;
        q[3]=(r[k][j]-r[j][k])/scale;
    }
    double norm=0;for(double v:q)norm+=v*v;norm=std::sqrt(norm);
    if(!(norm>0) || !std::isfinite(norm))return false;
    float candidate[4]{};for(unsigned i=0;i<4;++i)if(!narrow(q[i]/norm,candidate[i]))return false;
    double recovered[3][3]{};
    edvr::openxr::shareview::rotationOf({candidate[0],candidate[1],candidate[2],candidate[3]},recovered);
    for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)
        if(!std::isfinite(r[row][col]) || std::fabs(recovered[row][col]-r[row][col])>1.e-4)return false;
    for(unsigned i=0;i<4;++i)out[i]=candidate[i];return true;
}

// Temporal head poses are seated, whereas native_fg_host publishes physical
// views after seatxf::toNatural. Compose actual raw head*eyeToHead and retain
// its OWN orientation. Absolute game/physical rotations must not be compared.
// Require one fixed rotation between both eyes and both endpoints instead:
// Rp(A)*Rg(A)^T == Rp(B)*Rg(B)^T, equivalent to equal eye-relative A/B motion.
// Scaled IPD preserves the eye-pair midpoint, so its translation must also be
// carried by one fixed basis. No physical/head translation is world-scaled.
template<class TemporalFrame>
inline Refusal gameEndpoints(const TemporalFrame& previous, const TemporalFrame& current,
    const Endpoints& physical, Endpoints& out) noexcept {
    if (!physical.verifiedPhysicalViews) return Refusal::UnknownFacts;
    if (!previous.generation || previous.generation != current.generation || previous.generation != physical.generation ||
        previous.sequence != physical.previousSequence || current.sequence != physical.currentSequence ||
        previous.referenceGeneration != physical.referenceGeneration ||
        current.referenceGeneration != physical.referenceGeneration) return Refusal::SourceIdentity;
    Endpoints candidate=physical;
    double fixedBasis[3][3]{};
    for (unsigned endpoint=0;endpoint<2;++endpoint) {
        const auto& frame=endpoint ? current : previous;
        if (!edvr::temporalRowsAreRotation(frame.head)) return Refusal::Pose;
        for (unsigned eye=0;eye<2;++eye) {
            const float* offset=frame.eyeToHead[eye];
            if (!edvr::temporalRowsAreRotation(offset)) return Refusal::Pose;
            auto& view=endpoint ? candidate.current[eye] : candidate.previous[eye];
            const auto physicalView=endpointView(view);
            if (!poseValid(physicalView.pose)) return Refusal::Pose;
            edvr::openxr::RawFov checkedPhysicalFov{};
            if (!edvr::openxr::fovToRaw(physicalView.fov,checkedPhysicalFov)) return Refusal::Projection;
            double physicalRotation[3][3]{},gameRotation[3][3]{};
            edvr::openxr::shareview::rotationOf(physicalView.pose.orientation,physicalRotation);
            for (unsigned row=0;row<3;++row) {
                double position=frame.head[row*4+3];
                if (!std::isfinite(position)) return Refusal::Pose;
                for (unsigned k=0;k<3;++k) position+=double(frame.head[row*4+k])*offset[k*4+3];
                if (!narrow(position,view.position[row])) return Refusal::Pose;
                for (unsigned col=0;col<3;++col)
                    for (unsigned k=0;k<3;++k)gameRotation[row][col]+=double(frame.head[row*4+k])*offset[k*4+col];
            }
            if(!orientationOf(gameRotation,view.orientation))return Refusal::Pose;
            for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col){
                double basis=0;
                for(unsigned k=0;k<3;++k)basis+=physicalRotation[row][k]*gameRotation[col][k];
                if(!endpoint && !eye)fixedBasis[row][col]=basis;
                else if(!std::isfinite(basis) || std::fabs(basis-fixedBasis[row][col])>1.e-4)return Refusal::Pose;
            }
            const auto& t=frame.frusta[eye];
            const edvr::openxr::RawFov raw{t[0],t[1],t[2],t[3]};
            if (!usableTangents(raw)) return Refusal::Projection;
            view.fov[0]=float(std::atan(double(t[0]))); view.fov[1]=float(std::atan(double(t[1])));
            view.fov[2]=float(std::atan(double(t[3]))); view.fov[3]=float(std::atan(double(t[2])));
        }
    }
    double translations[2][3]{};
    for(unsigned endpoint=0;endpoint<2;++endpoint){
        const auto& game=endpoint ? candidate.current : candidate.previous;
        const auto& located=endpoint ? physical.current : physical.previous;
        for(unsigned row=0;row<3;++row){
            double shifted=0;
            for(unsigned k=0;k<3;++k)shifted+=fixedBasis[row][k]*.5*(double(game[0].position[k])+game[1].position[k]);
            translations[endpoint][row]=.5*(double(located[0].position[row])+located[1].position[row])-shifted;
            if(!std::isfinite(translations[endpoint][row]))return Refusal::Pose;
        }
    }
    for(unsigned row=0;row<3;++row)
        if(std::fabs(translations[1][row]-translations[0][row])>1.e-4)return Refusal::Pose;
    out=candidate;
    return Refusal::None;
}

// B's GAME clip is moved to the interpolated GAME eye, so HUD and world retain
// the same scaled-IPD disparity. The associated physicalPhaseView is the exact
// original publisher pose/FOV. Do not substitute it for the game raster eye.
// Interpolate COMPOSED eye endpoint positions, not head-position lerp followed
// by a rotating offset: those paths differ during a turn. No scale percent is
// accepted or applied here. DrawGeometry tangents remain the verified actual draw's
// effective tangents (including any accounted-for jitter/zoom), not guessed.
// An explicitly verified HeadLocked draw carries its frozen B geometry with
// H(t)*inverse(H(B)). Realize that rigid motion on the source eye, then project
// through the same composed-eye target as ReferenceSpace. Head translations
// stay in metres and the source eye offset is already world-scaled.
template<class TemporalFrame>
inline Refusal prepareGamePhase(DrawGeometry source, const TemporalFrame& previous,
    const TemporalFrame& current, const Endpoints& physical,
    unsigned multiplier, unsigned phase, Mapping& out) noexcept {
    Endpoints game;
    auto refusal=gameEndpoints(previous,current,physical,game);
    if (refusal!=Refusal::None) return refusal;
    if (source.eye>1) return Refusal::SourceIdentity;
    source.gameEye=endpointView(game.current[source.eye]).pose;
    if (source.attachment==Attachment::HeadLocked) {
        if ((multiplier!=2 && multiplier!=3) || phase>=multiplier) return Refusal::Phase;
        if (phase) {
            EdvrFgView heads[2]{};
            for (unsigned endpoint=0;endpoint<2;++endpoint) {
                const auto& frame=endpoint ? current : previous;
                double rotation[3][3]{};
                for (unsigned row=0;row<3;++row) {
                    heads[endpoint].position[row]=frame.head[row*4+3];
                    for (unsigned col=0;col<3;++col)rotation[row][col]=frame.head[row*4+col];
                }
                if (!orientationOf(rotation,heads[endpoint].orientation)) return Refusal::Pose;
            }
            const auto headB=endpointView(heads[1]).pose;
            const auto headPhase=edvr::openxr::fgschedule::view(heads[0],heads[1],float(phase)/float(multiplier)).pose;
            if (!poseValid(headB) || !poseValid(headPhase)) return Refusal::Pose;
            source.gameEye=edvr::openxr::seatxf::toNatural(headPhase,
                edvr::openxr::seatxf::toSeated(headB,source.gameEye));
        }
        // Attachment has been realized geometrically, not inferred or newly
        // attested. All original projection/unit/geometry proofs still apply.
        // Phase zero deliberately leaves the B source eye bit-for-bit intact.
        source.attachment=Attachment::ReferenceSpace;
    }
    Mapping candidate;
    refusal=prepare(source,game,multiplier,phase,candidate);
    if (refusal!=Refusal::None) return refusal;
    candidate.physicalPhaseView=phase ? edvr::openxr::fgschedule::view(
        physical.previous[source.eye],physical.current[source.eye],float(phase)/float(multiplier)) :
        endpointView(physical.current[source.eye]);
    out=candidate;
    return Refusal::None;
}

// Explicit wire sets, also used by the DTO-shaped overload below. Metadata
// publication proves wire versions and ownership; this pure adapter checks
// same-generation/reference A/B identities, geometry facts and raster domain.
// No camera-guide/SR readiness is queried or required. Actual draw projection
// must be the temporal frame's frustum, as attested by verifiedProjection.
// Unknown shader-specific projection/zoom is not implicitly admitted.
template<class FgSource, class TemporalFrame>
inline Refusal prepareSourcePhase(DrawGeometry source,
    const FgSource& previous, const FgSource& current,
    const TemporalFrame& temporalPrevious, const TemporalFrame& temporalCurrent,
    uint64_t historyGeneration, unsigned multiplier, unsigned phase,
    const DrawRaster& raster, Mapping& out) noexcept {
    if (!historyGeneration || !previous.generation || previous.generation!=current.generation ||
        !previous.referenceGeneration || previous.referenceGeneration!=current.referenceGeneration ||
        !previous.sequence || previous.sequence>=current.sequence || source.eye>1 ||
        (source.generation && source.generation!=current.generation) ||
        (source.referenceGeneration && source.referenceGeneration!=current.referenceGeneration) ||
        (source.sequence && source.sequence!=current.sequence)) return Refusal::SourceIdentity;
    for (float v:{raster.viewportX,raster.viewportY,raster.viewportWidth,raster.viewportHeight,
                  raster.jitterX,raster.jitterY}) if (!std::isfinite(v)) return Refusal::Viewport;
    if (!raster.targetWidth || !raster.targetHeight || raster.viewportCount!=1 ||
        raster.viewportX!=0 || raster.viewportY!=0 ||
        double(raster.viewportWidth)!=double(raster.targetWidth) ||
        double(raster.viewportHeight)!=double(raster.targetHeight)) return Refusal::Viewport;
    Endpoints physical;
    physical.generation=current.generation; physical.referenceGeneration=current.referenceGeneration;
    physical.previousSequence=previous.sequence; physical.currentSequence=current.sequence;
    physical.verifiedPhysicalViews=true;
    for (unsigned eye=0;eye<2;++eye) {
        physical.previous[eye]=previous.views[eye]; physical.current[eye]=current.views[eye];
    }
    source.generation=current.generation; source.referenceGeneration=current.referenceGeneration;
    source.sequence=current.sequence;
    const auto& base=temporalCurrent.frusta[source.eye];
    source.tangents={base[0],base[1],base[2],base[3]};
    if (!usableTangents(source.tangents)) return Refusal::Projection;
    float dx=0,dy=0;
    edvr::temporalJitterToTangents(raster.jitterX,raster.jitterY,base,
        raster.targetWidth,raster.targetHeight,&dx,&dy);
    source.tangents={base[0]+dx,base[1]+dx,base[2]+dy,base[3]+dy};
    Mapping candidate;
    const auto refusal=prepareGamePhase(source,temporalPrevious,temporalCurrent,physical,multiplier,phase,candidate);
    if (refusal!=Refusal::None) return refusal;
    candidate.historyGeneration=historyGeneration; out=candidate;
    return Refusal::None;
}

// Accept a source snapshot containing physical A/B endpoints, game temporal
// A/B frames, historyGeneration and multiplier without owning live storage.
// Phase output is UNJITTERED: the capture viewport must not apply the old
// uiLayerJitterCancel a second time after this transform.
template<class PhaseSource>
inline Refusal preparePhaseSource(const PhaseSource& snapshot, DrawGeometry evidence,
    const DrawRaster& raster, unsigned phase, Mapping& out) noexcept {
    return prepareSourcePhase(evidence,snapshot.previous,snapshot.current,
        snapshot.temporalPrevious,snapshot.temporalCurrent,snapshot.historyGeneration,
        snapshot.multiplier,phase,raster,out);
}

// Matrix input is (original clip X, clip Y, ONE, clip W), as exported by the
// affine DXBC pair. The constant lane preserves translational parallax even
// when original clip Z is forced. Source-B testing belongs to the patched PS;
// neutral hardware phase Z is not claimed to be physical HUD depth.
inline bool affineRasterMatrix(const Mapping& mapping, float out[4][4]) noexcept {
    if (!mapping.valid || !out) return false;
    const auto& c=mapping.constants;
    const auto& s=c.sourceTangents; const auto& t=c.targetTangents;
    const double width=double(t[1])-t[0],height=double(t[3])-t[2];
    if (!(width>1.e-6) || !(height>1.e-6)) return false;
    const double basis[3][4]={{.5*(double(s[1])-s[0]),0,0,.5*(double(s[1])+s[0])},
        {0,.5*(double(s[3])-s[2]),0,.5*(double(s[3])+s[2])},{0,0,0,-1}};
    double eye[3][4]{};
    for (unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col) {
        for(unsigned k=0;k<3;++k)eye[row][col]+=double(c.rotation[row][k])*basis[k][col];
        if(col==2)eye[row][col]+=c.translation[row];
    }
    float candidate[4][4]{};
    for(unsigned col=0;col<4;++col) {
        const double w=-eye[2][col];
        if(!narrow((2*eye[0][col]-(double(t[1])+t[0])*w)/width,candidate[0][col]) ||
           !narrow((2*eye[1][col]-(double(t[3])+t[2])*w)/height,candidate[1][col]) ||
           !narrow(.5*w,candidate[2][col]) || !narrow(w,candidate[3][col]))return false;
    }
    for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)out[row][col]=candidate[row][col];
    return true;
}

// Input is the FINAL vertex/geometry clip position, not seeded scene depth or
// raster SV_Position. PreserveNdc retains deliberate family Z/W (including
// forced Z/W); VerifiedDeviceLaw recomputes Z/W from physical target distance.
// No clamps: corners behind the target eye remain for homogeneous clipping.
// DrawGeometry W<=0 is outside the admitted domain; reject the capture,
// never drop just one corner. This function makes no material/occlusion claim.
inline Refusal transform(const Mapping& mapping, const float clip[4], float out[4]) noexcept {
    if (!mapping.valid || !clip || !out) return Refusal::UnknownFacts;
    for (unsigned i=0;i<4;++i) if (!std::isfinite(clip[i])) return Refusal::Vertex;
    if (!(clip[3]>0)) return Refusal::Vertex;
    const auto& c=mapping.constants;
    const auto& s=c.sourceTangents; const auto& t=c.targetTangents;
    const double gamePoint[3]={.5*((double(s[1])-s[0])*clip[0]+(double(s[1])+s[0])*clip[3]),
        .5*((double(s[3])-s[2])*clip[1]+(double(s[3])+s[2])*clip[3]),double(clip[3])};
    // Elite reconstruction is +Z forward. Raw head/eye matrices and physical
    // OpenXR poses are -Z forward; convert exactly once at this boundary.
    const double point[3]={gamePoint[0],gamePoint[1],-gamePoint[2]};
    double target[3]{};
    for (unsigned row=0;row<3;++row) {
        target[row]=c.translation[row];
        for (unsigned col=0;col<3;++col) target[row]+=c.rotation[row][col]*point[col];
    }
    const double w=-target[2];
    const double projected[4]={(2*target[0]-(double(t[1])+t[0])*w)/(double(t[1])-t[0]),
        (2*target[1]-(double(t[3])+t[2])*w)/(double(t[3])-t[2]),
        c.depth[2]>.5f ? double(c.depth[0])*w+c.depth[1] : double(clip[2])/clip[3]*w,w};
    float candidate[4]{};
    for (unsigned i=0;i<4;++i) if (!narrow(projected[i],candidate[i])) return Refusal::Vertex;
    for (unsigned i=0;i<4;++i) out[i]=candidate[i];
    return Refusal::None;
}
} // namespace edvr::native_hud_phase
