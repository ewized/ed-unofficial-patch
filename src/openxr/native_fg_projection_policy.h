#pragma once
#include <openxr/openxr.h>

namespace edvr::openxr::fgprojection {
// With no per-pixel geometry, only rays from the same optical center have
// a depth-independent correspondence. Use each actual eye, including its IPD.
inline bool sameOpticalCenter(const XrVector3f& a,const XrVector3f& b) noexcept {
  return a.x==b.x&&a.y==b.y&&a.z==b.z;
}
struct Selection {
  bool separateUi=false;
  bool nativeWorld=false;
};

// HUD-only alpha keeps the same composition and filtering on native and
// generated frames. Older coverage contracts retain the complete native
// endpoint because their HUD plane includes native scene backing.
inline Selection select(unsigned phase,bool nativeUiAvailable,bool fading,bool nativeAlpha=false) noexcept {
  const bool separate=(phase||nativeAlpha)&&nativeUiAvailable&&!fading;
  return {separate,separate&&phase==0};
}
} // namespace edvr::openxr::fgprojection
