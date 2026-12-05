#pragma once
#include "../common/native_frame_generation.h"

namespace edvr::openxr::fgpresentation {
// These are alternative wire contracts, never a bitwise combination. The
// independent projection is usable only after request-v2 negotiation.
constexpr bool validUiFlags(unsigned flags,bool independentUi,bool generated,bool transparentUi=false) noexcept {
  if(!generated)return flags==0;
  if(transparentUi)return independentUi&&flags==EDVR_FG_UI_NATIVE_ALPHA_PROJECTION;
  return flags==EDVR_FG_UI_NATIVE_COVERAGE||
    (independentUi&&flags==EDVR_FG_UI_NATIVE_PROJECTION);
}
constexpr bool independentProjection(unsigned flags) noexcept {
  return flags==EDVR_FG_UI_NATIVE_PROJECTION||flags==EDVR_FG_UI_NATIVE_ALPHA_PROJECTION;
}
constexpr bool independentUiUsable(bool negotiated,bool rendererReady,unsigned layers,bool pluginsActive) noexcept {
  return negotiated&&rendererReady&&layers>=2&&!pluginsActive;
}
constexpr bool wholeNative(unsigned flags,bool fading,bool independentUsable) noexcept {
  return fading||(independentProjection(flags)&&!independentUsable);
}
constexpr bool fpsFits(unsigned layers,bool independentUi) noexcept {
  return layers>=(independentUi?3u:2u);
}
} // namespace edvr::openxr::fgpresentation
