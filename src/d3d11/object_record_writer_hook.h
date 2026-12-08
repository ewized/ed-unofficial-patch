#pragma once
#include <cstdint>

namespace edvr {
class ObjectRecordWriterProbe;
// Process-lifetime callback table. begin validates the currently scoped HRC
// before the original lookup; complete sees its entry before tail allocation.
struct NativeHudWriterObserver {
    uint64_t (*begin)(uintptr_t dictionary, uintptr_t key, uintptr_t record) noexcept;
    void (*complete)(uint64_t submitSerial, uintptr_t entry) noexcept;
};
const char* attachNativeHudWriterObserver(const NativeHudWriterObserver* observer) noexcept;
void detachNativeHudWriterObserver(const NativeHudWriterObserver* observer) noexcept;
const char* attachObjectRecordWriterHook(ObjectRecordWriterProbe* probe) noexcept;
void detachObjectRecordWriterHook(ObjectRecordWriterProbe* probe) noexcept;
bool objectRecordWriterHookMatches(uintptr_t target) noexcept;

#ifdef EDVR_RECORD_WRITER_TEST
// Real executable relay/original-forward checks, without a game executable.
unsigned objectRecordWriterHookSelfTest() noexcept;
#endif
}
