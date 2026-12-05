#include "frame_generation_coordinator.h"

static_assert(sizeof(EdvrFgSource)==144, "FG source ABI");
static_assert(sizeof(EdvrFgStatus)==104, "FG status ABI");
static_assert(edvrFgBatchSize(EDVR_FG_BATCH_VERSION_2)==0 &&
    edvrFgBatchSize(EDVR_FG_BATCH_VERSION_3)==0 && edvrFgBatchSize(EDVR_FG_BATCH_VERSION_4)==0,
    "Legacy FG phase layouts require a matching provider and runtime");
static_assert(offsetof(EdvrFgBatch,allocationId)==856 && sizeof(EdvrFgBatch)==864 &&
    edvrFgBatchSize(EDVR_FG_BATCH_VERSION_5)==864, "FG batch V5 ABI");

extern "C" HRESULT WINAPI edvrAcquireNativeFrameGeneration(
    const EdvrFgRequest* request, EdvrFgTable* table) {
  return edvr::nativeFgAcquire(request, table);
}
