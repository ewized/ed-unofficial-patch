#pragma once
#include "../common/native_frame_generation.h"

namespace edvr::openxr::fgpresentation {
// Request v4 delivers complete native endpoints and NVIDIA-recomposed
// generated images. The runtime never blends or submits a second HUD plane.
constexpr bool validUiFlags(unsigned flags) noexcept {
  return flags==0;
}
constexpr bool fpsFits(unsigned layers) noexcept {
  return layers>=2;
}
} // namespace edvr::openxr::fgpresentation
