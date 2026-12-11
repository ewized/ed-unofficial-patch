#pragma once
// The original draw's camera projection, measured before native HUD replay.
// This proves a lens, not an object's attachment or a resource's lifetime.
#include "native_hud_phase_math.h"
#include "scene_projection_capture.h"
#include "../common/temporal_math.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace edvr::native_hud_projection {
inline constexpr unsigned kViewRow = 232;
inline constexpr unsigned kScenePositionRow = 240;
inline constexpr unsigned kRebaseRow = 274;

struct Scene {
    float view[12]{};       // CB1 float 928: diagnostic; may lag the draw's clip camera
    float clip[16]{};       // CB1 rows 269..272: scalar-weighted clip columns
};
struct Measured {
    openxr::RawFov tangents{};
    double depthA=0, depthB=0;
    float cameraRows[12]{}; // rotation decoded from the shader's clip columns
};
inline double dot3(const double a[3], const double b[3]) noexcept {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline bool close(double a,double b,double tolerance=1.e-5) noexcept {
    return std::isfinite(a) && std::isfinite(b) &&
        std::fabs(a-b)<=tolerance*(1.+(std::max)(std::fabs(a),std::fabs(b)));
}

// Recover the draw's camera from its shader-visible P*V. CB1's separate view
// rows can describe another camera, even while this projection is current.
// Unit W, orthogonal X/Y, handedness and the metric depth law make the
// decomposition unique; the caller separately checks the advertised lens.
inline bool measure(const Scene& scene,Measured& out) noexcept {
    for(float value:scene.clip)if(!std::isfinite(value))return false;
    double clip[4][3]{};
    for(unsigned component=0;component<4;++component)for(unsigned row=0;row<3;++row)
        clip[component][row]=scene.clip[row*4+component];
    const double ww=dot3(clip[3],clip[3]);
    if(!close(ww,1.))return false;
    const double invW=1./std::sqrt(ww);
    double forward[3]{},right[3]{},up[3]{};
    for(unsigned row=0;row<3;++row)forward[row]=clip[3][row]*invW;
    const double cx=dot3(clip[0],forward),cy=dot3(clip[1],forward);
    for(unsigned row=0;row<3;++row){
        right[row]=clip[0][row]-cx*forward[row];
        up[row]=clip[1][row]-cy*forward[row];
    }
    const double sx=std::sqrt(dot3(right,right)),sy=std::sqrt(dot3(up,up));
    if(!(sx>1.e-6 && sy>1.e-6) || !std::isfinite(sx) || !std::isfinite(sy))return false;
    for(unsigned row=0;row<3;++row){right[row]/=sx;up[row]/=sy;}
    const double handed=(right[1]*up[2]-right[2]*up[1])*forward[0]+
        (right[2]*up[0]-right[0]*up[2])*forward[1]+
        (right[0]*up[1]-right[1]*up[0])*forward[2];
    if(!close(dot3(right,up),0.) || !close(handed,1.))return false;
    const double a=dot3(clip[2],clip[3])/ww;
    for(unsigned row=0;row<3;++row)if(!close(clip[2][row],a*clip[3][row]))return false;
    // The scene position has already been subtracted by world-position VSs.
    // Its projection therefore has no X/Y/W translation term.
    if(!close(scene.clip[12],0.) || !close(scene.clip[13],0.) ||
        !close(scene.clip[15],0.))return false;
    Measured candidate;
    const double tangents[4]={-(1.+cx)/sx,(1.-cx)/sx,-(1.+cy)/sy,(1.-cy)/sy};
    float* fields[4]={&candidate.tangents.left,&candidate.tangents.right,
        &candidate.tangents.top,&candidate.tangents.bottom};
    for(unsigned i=0;i<4;++i)if(!native_hud_phase::narrow(tangents[i],*fields[i]))return false;
    if(!native_hud_phase::usableTangents(candidate.tangents))return false;
    candidate.depthA=a;candidate.depthB=scene.clip[14];
    if(!(candidate.depthA<=0. && candidate.depthB>0.))return false;
    for(unsigned row=0;row<3;++row){
        candidate.cameraRows[row*4]=float(right[row]);
        candidate.cameraRows[row*4+1]=float(up[row]);
        candidate.cameraRows[row*4+2]=float(forward[row]);
    }
    out=candidate;return true;
}
// CB1[274] is the original world draw's subtracted origin. Keep it from the
// same binding snapshot as the clip matrix; a missing origin cannot name a
// camera or a reference-space translation.
inline bool cameraRows(const Measured& measured,const float rebase[4],float out[12]) noexcept {
    if(!rebase || !out)return false;
    for(unsigned i=0;i<4;++i)if(!std::isfinite(rebase[i]))return false;
    float candidate[12];std::memcpy(candidate,measured.cameraRows,sizeof(candidate));
    for(unsigned row=0;row<3;++row)candidate[row*4+3]=rebase[row];
    if(!temporalRowsAreRotation(candidate))return false;
    std::memcpy(out,candidate,sizeof(candidate));return true;
}
inline bool matches(const Measured& measured,const openxr::RawFov& expected) noexcept {
    return close(measured.tangents.left,expected.left) &&
        close(measured.tangents.right,expected.right) &&
        close(measured.tangents.top,expected.top) &&
        close(measured.tangents.bottom,expected.bottom);
}

// P*M retains the scene's additive depth coefficient, even when M rotates,
// translates or scales model coordinates. Multiplying the whole clip vector
// by a common factor preserves the image and lens ratios but scales this
// coefficient. That image-equivalent matrix cannot establish metre-valued W.
inline bool metricDepth(const float drawRows[16],bool columns,
                        const Measured& scene) noexcept {
    if(!std::isfinite(scene.depthA) || !(scene.depthB>0.) || !std::isfinite(scene.depthB))return false;
    for(unsigned row=0;row<4;++row){
        const double z=columns?drawRows[row*4+2]:drawRows[8+row];
        const double w=columns?drawRows[row*4+3]:drawRows[12+row];
        const double offset=row==3?scene.depthB:0.;
        if(!close(z,scene.depthA*w+offset))return false;
    }
    return true;
}

// Ordinary world-coordinate HUD programs use the same spatial projection as
// the scene. Their different translation is preserved in the original VS;
// ignoring that translation when rendering would move the flight HUD.
inline bool sameSpatialProjection(const Scene& scene,const float drawRows[16],
                                  bool columns) noexcept {
    for(unsigned row=0;row<3;++row)for(unsigned component=0;component<4;++component){
        const double actual=columns?drawRows[row*4+component]:drawRows[component*4+row];
        if(!close(actual,scene.clip[row*4+component]))return false;
    }
    for(unsigned i=0;i<16;++i)if(!std::isfinite(drawRows[i]))return false;
    return true;
}
// Radar models may include a rigid rotation and one uniform model scale in
// their clip matrix. Those cancel in these ratios; a shear or nonuniform scale
// does not qualify. This does not by itself establish the model's units.
inline bool uniformProjection(const float drawRows[16],bool columns,
                              const Measured& scene) noexcept {
    double axes[4][3]{};
    for(unsigned component=0;component<4;++component)for(unsigned row=0;row<3;++row){
        const float value=columns?drawRows[row*4+component]:drawRows[component*4+row];
        if(!std::isfinite(value))return false;
        axes[component][row]=value;
    }
    const double ww=dot3(axes[3],axes[3]);
    if(!(ww>1.e-20) || !std::isfinite(ww))return false;
    const double cx=dot3(axes[0],axes[3])/ww,cy=dot3(axes[1],axes[3])/ww;
    double right[3]{},up[3]{};
    for(unsigned i=0;i<3;++i){right[i]=axes[0][i]-cx*axes[3][i];up[i]=axes[1][i]-cy*axes[3][i];}
    const double sx=std::sqrt(dot3(right,right)/ww),sy=std::sqrt(dot3(up,up)/ww);
    if(!(sx>1.e-6 && sy>1.e-6) || !close(dot3(right,up)/ww,0.))return false;
    Measured draw;
    const double values[4]={-(1.+cx)/sx,(1.-cx)/sx,-(1.+cy)/sy,(1.-cy)/sy};
    float* fields[4]={&draw.tangents.left,&draw.tangents.right,&draw.tangents.top,&draw.tangents.bottom};
    for(unsigned i=0;i<4;++i)if(!native_hud_phase::narrow(values[i],*fields[i]))return false;
    return matches(draw,scene.tangents);
}
} // namespace edvr::native_hud_projection
