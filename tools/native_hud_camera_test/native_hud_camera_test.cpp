// Standalone entry point for the same pure cases used by the WARP module rig.
#include "native_hud_camera_cases.h"
#include <cstring>
int main(int argc,char** argv) {
    const bool red=argc==2 && std::strcmp(argv[1],"--red-old-camera-proof")==0;
    if(argc!=1 && !red) { std::puts("usage: native_hud_camera_test [--red-old-camera-proof]");return 2; }
    return edvr::native_hud_camera_test::run(nullptr,red)?1:0;
}
