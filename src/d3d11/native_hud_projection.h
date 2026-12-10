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
    float view[12]{};       // CB1 float 928: view-to-world axes and origin
    float clip[16]{};       // CB1 rows 269..272: scalar-weighted clip columns
};
struct Measured {
    openxr::RawFov tangents{};
    double depthA=0, depthB=0;
};
inline double dot3(const double a[3], const double b[3]) noexcept {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline bool close(double a,double b,double tolerance=1.e-5) noexcept {
    return std::isfinite(a) && std::isfinite(b) &&
        std::fabs(a-b)<=tolerance*(1.+(std::max)(std::fabs(a),std::fabs(b)));
}

// The camera axes identify the components of P*V without treating a clip row
// as an arbitrary unit vector. In particular, the asymmetric offsets are part
// of the lens. Retain them when comparing with the current eye's jittered FOV.
inline bool measure(const Scene& scene,Measured& out) noexcept {
    if(!temporalRowsAreRotation(scene.view))return false;
    for(float value:scene.clip)if(!std::isfinite(value))return false;
    double axes[3][3]{},clip[4][3]{};
    for(unsigned axis=0;axis<3;++axis)for(unsigned row=0;row<3;++row)
        axes[axis][row]=scene.view[row*4+axis];
    for(unsigned component=0;component<4;++component)for(unsigned row=0;row<3;++row)
        clip[component][row]=scene.clip[row*4+component];
    for(unsigned row=0;row<3;++row)
        if(!close(clip[3][row],axes[2][row]))return false;
    const double sx=dot3(clip[0],axes[0]),sy=dot3(clip[1],axes[1]);
    const double cx=dot3(clip[0],axes[2]),cy=dot3(clip[1],axes[2]);
    const double a=dot3(clip[2],axes[2]);
    if(!(sx>1.e-6 && sy>1.e-6) || !close(dot3(clip[0],axes[1]),0.) ||
        !close(dot3(clip[1],axes[0]),0.))return false;
    for(unsigned row=0;row<3;++row)
        if(!close(clip[0][row],sx*axes[0][row]+cx*axes[2][row]) ||
           !close(clip[1][row],sy*axes[1][row]+cy*axes[2][row]) ||
           !close(clip[2][row],a*axes[2][row]))return false;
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
    out=candidate;return true;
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
