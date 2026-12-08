#pragma once
#include "native_hud_placement.h"
#include <array>
#include <cstdint>

namespace edvr::native_hud_submit {
using Token = native_hud_placement::NativeHudPlacementToken;
// Values read at the lookup return and again after the synchronous submit.
// Memory access and build-bound offsets stay in the writer/placement owners.
struct AppendState {
    uintptr_t entry=0, tail=0, previous=0;
    uint64_t tailCount=0;
    uint32_t epoch=0, ownerCount=0;
};
inline bool oneAppend(const AppendState& before, const AppendState& after,
                      uintptr_t sentinel, uint64_t capacity) noexcept {
    if (!before.entry || before.entry!=after.entry || before.epoch!=after.epoch ||
        before.ownerCount==UINT32_MAX || after.ownerCount!=before.ownerCount+1 ||
        !after.tail || after.tail==sentinel || !after.tailCount || after.tailCount>capacity) return false;
    if (before.tail==after.tail) return before.tailCount<capacity && after.tailCount==before.tailCount+1;
    return (before.tail==sentinel || before.tailCount==capacity) && after.tailCount==1 &&
        after.previous==before.tail;
}
inline bool sameSource(const Token& a, const Token& b) noexcept {
    return a.sourceSequence && a.sourceGeneration && a.referenceGeneration && a.renderFrame && a.ownerGeneration &&
        a.sourceSequence==b.sourceSequence && a.sourceGeneration==b.sourceGeneration &&
        a.referenceGeneration==b.referenceGeneration && a.renderFrame==b.renderFrame && a.ownerGeneration==b.ownerGeneration;
}
struct Submit {
    Token token{};
    bool refused=false;
    uint32_t lookups=0;
    uintptr_t dictionary=0;
    AppendState before{};
    std::array<uint32_t,84> record{};
};
// Nested calls have independent identities. The enclosing submit cannot prove
// its one-append interval across a reentrant call, even for another instance.
struct Scope {
    Submit*& current;
    Submit* previous;
    Scope(Submit*& slot, Submit& next) noexcept : current(slot), previous(slot) {
        if (previous) previous->refused=true;
        current=&next;
    }
    ~Scope() { current=previous; }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
// Game calls may be recovered by an outer SEH handler under /EHsc or /EHs.
// Keep this frame free of objects requiring C++ unwinding: finally restores
// the TLS binding for normal returns, C++ exceptions, and hardware exceptions.
// An optional cleanup restores companion TLS state using caller-owned storage.
template<class T>
#ifdef _MSC_VER
__declspec(noinline)
#endif
uint64_t invokeGameCall(T*& current, T* next, uint64_t (*call)(void*), void* context,
                        void (*restoreExtra)(void*) noexcept=nullptr) {
    T* previous=current;
#ifdef _MSC_VER
    __try {
        current=next;
        return call(context);
    } __finally {
        current=previous;
        if (restoreExtra) restoreExtra(context);
    }
#else
    current=next;
    try {
        const uint64_t result=call(context);
        current=previous;
        if (restoreExtra) restoreExtra(context);
        return result;
    } catch (...) {
        current=previous;
        if (restoreExtra) restoreExtra(context);
        throw;
    }
#endif
}
inline bool lookup(Submit& submit, uintptr_t key, uintptr_t instanceKeyOffset) noexcept {
    if (submit.refused || !submit.token.instance || submit.token.instance>UINTPTR_MAX-instanceKeyOffset ||
        key!=submit.token.instance+instanceKeyOffset) return false;
    if (++submit.lookups!=1) { submit.refused=true; return false; }
    return true;
}
// The only publication path: source metadata and the exact pre-lookup native
// bytes must still agree after exactly one append. The copy owner decides
// whether it can retain the resulting address claim.
inline bool complete(const Submit& submit, const AppendState& after,
                     uintptr_t sentinel, uint64_t capacity, uintptr_t address,
                     const std::array<uint32_t,84>& record, const Token& current) noexcept {
    if (submit.refused || submit.lookups!=1 || !submit.token.instance ||
        !submit.token.submitSerial || !submit.token.placementSerial ||
        submit.token.attachment==native_hud_placement::Attachment::Unknown ||
        !sameSource(submit.token,current) ||
        !oneAppend(submit.before,after,sentinel,capacity) || record!=submit.record) return false;
    return native_hud_placement::claimNativeHud(address,record,submit.token);
}
} // namespace edvr::native_hud_submit
