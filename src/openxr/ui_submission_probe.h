#pragma once
#include <openxr/openxr.h>
#include <cstdint>
#include <cstring>

namespace edvr::openxr::uisubmission {
// CPU-only, fixed storage. Count every observed submission; format only a
// bounded sample. No borrowed view arrays or runtime handles are retained for
// later dereferencing. The previous quad's handles are identity tokens only.
class Probe {
 public:
  static constexpr unsigned kSamplesPerWindow=4;
  static constexpr uint64_t kWindowMs=10000;
  struct Snapshot {
    unsigned layers=0,projections=0,quads=0,fpsIndex=0;
    XrSpace projectionSpaces[2]{};
    XrCompositionLayerProjectionView views[2][2]{};
    XrCompositionLayerQuad fps{XR_TYPE_COMPOSITION_LAYER_QUAD};
  };
  bool observe(uint64_t nowMs,const XrFrameEndInfo& info,Snapshot& out) noexcept {
    ++frames;
    Snapshot current;current.layers=info.layerCount;
    // The host submits at most world/HUD/FPS. Record unexpected counts
    // without walking an unbounded vendor/application array.
    const bool bounded=info.layerCount<=3&&(!info.layerCount||info.layers);
    if(!bounded)++invalid;
    for(unsigned i=0;bounded&&i<info.layerCount;++i) {
      const auto* base=info.layers[i];
      if(!base) {++invalid;continue;}
      if(base->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
        const auto& layer=*reinterpret_cast<const XrCompositionLayerProjection*>(base);
        const auto slot=current.projections++;
        if(slot>=2||layer.viewCount!=2||!layer.views) {++invalid;continue;}
        current.projectionSpaces[slot]=layer.space;
        for(unsigned eye=0;eye<2;++eye)current.views[slot][eye]=layer.views[eye];
      } else if(base->type==XR_TYPE_COMPOSITION_LAYER_QUAD) {
        ++current.quads;current.fpsIndex=i;
        current.fps=*reinterpret_cast<const XrCompositionLayerQuad*>(base);
      }
    }
    if(current.quads>1)++invalid;
    if(current.quads) {
      ++fpsFrames;
      if(haveFps_) {
        if(current.fps.space!=lastFps_.space||current.fps.eyeVisibility!=lastFps_.eyeVisibility||
           current.fps.layerFlags!=lastFps_.layerFlags||
           std::memcmp(&current.fps.pose,&lastFps_.pose,sizeof(lastFps_.pose)))++fpsPlacementChanges;
        const auto& a=current.fps.subImage;const auto& b=lastFps_.subImage;
        if(std::memcmp(&current.fps.size,&lastFps_.size,sizeof(lastFps_.size))||a.swapchain!=b.swapchain||
           a.imageArrayIndex!=b.imageArrayIndex||a.imageRect.offset.x!=b.imageRect.offset.x||
           a.imageRect.offset.y!=b.imageRect.offset.y||a.imageRect.extent.width!=b.imageRect.extent.width||
           a.imageRect.extent.height!=b.imageRect.extent.height)++fpsImageChanges;
      }
      lastFps_=current.fps;haveFps_=true;
    }
    if(haveLayout_&&(lastLayers_!=current.layers||lastProjections_!=current.projections||lastQuads_!=current.quads))++layoutChanges;
    lastLayers_=current.layers;lastProjections_=current.projections;lastQuads_=current.quads;haveLayout_=true;
    if(!windowStarted_||nowMs-windowMs_>=kWindowMs) {windowStarted_=true;windowMs_=nowMs;lines_=0;}
    if(lines_>=kSamplesPerWindow)return false;
    ++lines_;out=current;return true;
  }
  uint64_t frames=0,fpsFrames=0,layoutChanges=0,fpsPlacementChanges=0,fpsImageChanges=0,invalid=0;
 private:
  uint64_t windowMs_=0;
  unsigned lines_=0,lastLayers_=0,lastProjections_=0,lastQuads_=0;
  bool windowStarted_=false,haveLayout_=false,haveFps_=false;
  XrCompositionLayerQuad lastFps_{XR_TYPE_COMPOSITION_LAYER_QUAD};
};
}
