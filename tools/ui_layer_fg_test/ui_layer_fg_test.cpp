// CPU admission checks by default. --gpu exercises immutable captures with the
// production SMAA and FXAA filters on WARP.
// No game/runtime/NVAPI calls on either path.
#include "../../src/d3d11/ui_layer.h"
#include "../../src/d3d11/ui_layer_fg_adapter.h"
#include "../../src/d3d11/ui_layer_math.h"
#include "../../src/d3d11/ui_layer_shaders.h"
#include "native_hud_dxbc_cases.h"
#include "temporal_shader_bytecode.h" // build-generated production bytecode include directory
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
static unsigned checks = 0;
static void check(bool ok, const char* what) {
    ++checks;
    if (!ok) throw std::runtime_error(what);
}
static void hr(HRESULT result, const char* what) { check(SUCCEEDED(result), what); }

static void contracts() {
    using edvr::UiLayerFgRefusal;
    edvr::UiLayerFgFacts good;
    good.arguments = good.owner = good.available = good.sequence = true;
    good.eye = good.size = good.complete = true;
    check(edvr::uiLayerFgAdmission(good) == UiLayerFgRefusal::None, "authoritative empty admitted");
    good.hasUi = true;
    check(edvr::uiLayerFgAdmission(good) == UiLayerFgRefusal::None, "published UI admitted");
    struct Falsifier { bool edvr::UiLayerFgFacts::*member; bool value; UiLayerFgRefusal expected; };
    const Falsifier cases[] = {
        {&edvr::UiLayerFgFacts::arguments, false, UiLayerFgRefusal::InvalidArgument},
        {&edvr::UiLayerFgFacts::owner, false, UiLayerFgRefusal::ForeignOwner},
        {&edvr::UiLayerFgFacts::available, false, UiLayerFgRefusal::Unavailable},
        {&edvr::UiLayerFgFacts::sequence, false, UiLayerFgRefusal::WrongSequence},
        {&edvr::UiLayerFgFacts::eye, false, UiLayerFgRefusal::EyeUnproven},
        {&edvr::UiLayerFgFacts::size, false, UiLayerFgRefusal::SizeMismatch},
        {&edvr::UiLayerFgFacts::scope, true, UiLayerFgRefusal::ScopeActive},
        {&edvr::UiLayerFgFacts::ripple, true, UiLayerFgRefusal::RippleActive},
        {&edvr::UiLayerFgFacts::world, true, UiLayerFgRefusal::WorldRoute},
        {&edvr::UiLayerFgFacts::sceneUi, true, UiLayerFgRefusal::SceneContainsUi},
        {&edvr::UiLayerFgFacts::complete, false, UiLayerFgRefusal::IncompletePublication},
    };
    for (const auto& c : cases) for (bool content : {false, true}) {
        auto f = good; f.hasUi = content; f.*(c.member) = c.value;
        check(edvr::uiLayerFgAdmission(f) == c.expected, "unsafe empty/content refused");
    }
    // Pin the live wrapper's links to the adapter with deletion controls. The
    // GPU fixture below calls that shared adapter directly, without live g_eye.
    std::ifstream source("src/d3d11/ui_layer.cpp", std::ios::binary);
    check(bool(source), "production source available from tree root");
    std::string text((std::istreambuf_iterator<char>(source)), {});
    std::ifstream adapter("src/d3d11/ui_layer_fg_adapter.h", std::ios::binary);
    check(bool(adapter), "shared production adapter available");
    text.append(std::istreambuf_iterator<char>(adapter), std::istreambuf_iterator<char>());
    const char* pins[] = {
        "context->CopyResource(texture.Get(), source);",
        "renderBoundaryValidateOwner(device, context, true)",
        "e.submittedSeq == sequence && e.temporalOutSeq == sequence",
        "e.door.doorSeq == sequence && e.doorFromPass && e.compositedSeq != sequence",
        "facts.hasUi = e.seq == sequence && e.draws != 0",
        "e.hdrToneSeq == sequence", "e.wPubSeq == sequence",
        "frame == source.expectedFrame",
        "runSmooth(cache.smaa, context, source.layerView)",
        "uiLayerFxaaRun(cache.fxaa, context, source.layerView)",
        "facts.complete = !e.coveragePending",
        "detail::g_uiFgDrawOutcomes = quality && !runtimeFlatProfile()",
        "g_fgSceneSafety.recognize(captureSequence, f.eye)",
        "if (!ran || !ok) {\n        if (which == 0) g_fgSceneSafety.issueRefused();",
        "g_fgSceneSafety.finishDraw(forwarded, substituted, redirected, known)",
        "facts.sceneUi = !g_fgSceneSafety.clean(sequence, eye)",
        "g_fgSceneSafety.hudGlowBound(g_eye[eye].hdrSeq, eye)",
        "g_fgSceneSafety.reset()",
        "facts.world = g_screenHeld == 1",
        "return ui_layer_fg::capture(context, frame, source, g_fgCaptureCache[eye], info)",
        "return ui_layer_fg::captureTo(context, frame, source, g_fgCaptureCache[eye], sink, cookie, info)",
    };
    for (const char* pin : pins) {
        const auto at = text.find(pin);
        check(at != std::string::npos, "snapshot production wiring");
        auto deleted = text;
        if (at != std::string::npos) deleted.erase(at, std::strlen(pin));
        check(deleted.find(pin) == std::string::npos, "wiring deletion control detects removal");
    }
    // Retirement now covers native phase caches as well as both original
    // eyes. Pin the function boundary and failure/ordering semantics, rather
    // than its former single return expression.
    const auto retireStart = text.find("bool uiLayerFgRetireStorage(");
    const auto retireEnd = text.find("\n}", retireStart);
    check(retireStart != std::string::npos && retireEnd != std::string::npos,
        "capture storage retirement function available");
    const auto retireBody = text.substr(retireStart, retireEnd - retireStart);
    const char* retirePins[] = {
        "if (!context) return false;",
        "if (!fgOwner(context, device.Get())) return false;",
        "for (auto& phase : g_phaseCaptureCache) for (unsigned eye = 0; eye < 2; ++eye)",
        "if (!phase[eye].canRetireStorage(context, device.Get(), eye)) return false;",
        "if (!ui_layer_fg::retireStorage(g_fgCaptureCache, context, device.Get())) return false;",
        "for (auto& phase : g_phaseCaptureCache)",
        "if (!ui_layer_fg::retireStorage(phase, context, device.Get())) return false;",
        "return true;",
    };
    const auto retiresEveryCache = [&](const std::string& body) {
        size_t after = 0;
        for (const char* pin : retirePins) {
            const auto at = body.find(pin, after);
            if (at == std::string::npos) return false;
            after = at + std::strlen(pin);
        }
        return true;
    };
    check(retiresEveryCache(retireBody), "all phase storage preflights before original/phase cache retirement and success");
    for (const char* pin : retirePins) {
        auto deleted = retireBody;
        const auto at = deleted.find(pin);
        check(at != std::string::npos, "scoped retirement guard exists");
        deleted.erase(at, std::strlen(pin));
        check(!retiresEveryCache(deleted), "removing any retirement preflight/owner/refusal/route is detected");
    }
    const auto observeStart = text.find("bool uiLayerFgObserveCoverage(");
    const auto observeEnd = text.find("\n}", observeStart);
    check(observeStart != std::string::npos && observeEnd != std::string::npos,
        "production HUD door exposes current coverage without a producer");
    const auto observe = text.substr(observeStart, observeEnd - observeStart);
    const auto admission = observe.find("uiLayerFgSource(nullptr, sequence, eye, frame, region, layerUv, facts, nullptr, &info)");
    check(observe.find("hasUi = false;") < admission && admission < observe.find("hasUi = facts.hasUi;") &&
        observe.find("hasUi = facts.hasUi;") != std::string::npos && observe.find("g_fgCaptureCache") == std::string::npos,
        "coverage reads current admitted draw facts without obtaining capture planes or storage");
    std::ifstream sharpen("src/d3d11/native_sharpen.cpp", std::ios::binary);
    check(bool(sharpen), "ordinary sharpen source available for door wiring");
    const std::string sharpenText((std::istreambuf_iterator<char>(sharpen)), {});
    const auto seen = sharpenText.find("uiLayerDoorSeen(seq,eye,source)");
    const auto submitted = sharpenText.find("if(fgBoundsSupported)edvr::nativeFgCaptureDoor(seq,eye,source,region,layerUv)", seen);
    const auto composited = sharpenText.find("uiLayerComposite(seq,eye,", submitted);
    check(seen < submitted && submitted < composited && composited != std::string::npos,
        "ordinary supported door reaches the coordinator before UI composition without an FG transaction check");
    std::ifstream coordinator("src/d3d11/frame_generation_coordinator.cpp", std::ios::binary);
    check(bool(coordinator), "coordinator source available for producer handoff wiring");
    const std::string body((std::istreambuf_iterator<char>(coordinator)), {});
    const auto function = [&](const char* signature) {
        const auto start = body.find(signature);
        const auto end = body.find("\n}", start);
        check(start != std::string::npos && end != std::string::npos, "coordinator function available for wiring check");
        return body.substr(start, end - start);
    };
    const auto captureDoor = function("void nativeFgCaptureDoor(");
    const auto observeCoverage = captureDoor.find("uiLayerFgObserveCoverage(");
    const auto requireTransaction = captureDoor.find("!c->transaction");
    const auto copyToInterop = captureDoor.find("uiLayerFgCaptureTo(");
    check(observeCoverage < requireTransaction && requireTransaction < copyToInterop && copyToInterop != std::string::npos,
        "coordinator observes coverage before demanding an expensive capture transaction");
    check(copyToInterop != std::string::npos &&
        captureDoor.find("uiLayerFgCapture(") == std::string::npos,
        "production HUD door delivers directly to its interop sink without a retained snapshot copy");
    const char* retireCall = "uiLayerFgRetireStorage(context)";
    auto creation = function("void nativeFgCaptureGuides(");
    const auto handoff = [&](const std::string& code) {
        const auto init = code.find("if (!made->interop.initialize(init)");
        const auto retire = code.find(retireCall);
        const auto assign = code.find("installProducer(*c, std::move(made))");
        const auto begin = code.find("c->producer->interop.begin(context");
        return init < retire && retire < assign && assign < begin && begin != std::string::npos &&
            code.find(retireCall, retire + 1) == std::string::npos;
    };
    check(handoff(creation), "storage retirement occurs once in new-producer creation before assignment and first begin");
    creation.erase(creation.find(retireCall), std::strlen(retireCall));
    check(!handoff(creation), "handoff wiring regression detects omitted generation retirement");

    const auto installation = function("ProducerInstall installProducer(");
    const auto queueLock = installation.find("lock(c.queueMutex)");
    const auto replace = installation.find("c.retiringProducer.replace(c.producer, std::move(candidate))");
    const auto publish = installation.find("c.liveProducerIdentity.store(");
    check(queueLock < replace && replace < publish && publish != std::string::npos,
        "producer installation replaces storage under the queue lock before publishing its identity");

    const auto entry = function("void nativeFgServiceProducer(");
    const auto serviceCall = entry.find("serviceProducer(*c)");
    check(entry.find("generation == c->generation && owner(*c)") < serviceCall && serviceCall != std::string::npos,
        "producer service requires the current generation and render owner");
    const auto service = function("bool serviceProducer(");
    const auto retired = service.find("c.producer.use_count() != 1 || !c.producer->interop.retired()");
    const auto retireUi = service.find(retireCall);
    const auto reset = service.find("c.producer.reset()");
    check(retired < retireUi && retireUi < reset && reset != std::string::npos,
        "producer service waits for outstanding leases before retiring UI storage and releasing the producer");

    std::ifstream header("src/d3d11/ui_layer.h", std::ios::binary);
    check(bool(header), "UI header available for existing outcome callback gate");
    const std::string headerText((std::istreambuf_iterator<char>(header)), {});
    check(headerText.find("return detail::g_uiSeedDiagnostics || detail::g_uiFgDrawOutcomes;") != std::string::npos,
        "native capture safety observes existing draw outcomes with seed diagnostics disabled");
    const auto outcome = text.find("void uiLayerSeedDrawOutcome(");
    check(outcome != std::string::npos && text.find("if (g_seedCensus.enabled) g_seedCensus.finishDraw(", outcome) != std::string::npos,
        "capture observation does not enable the seed census");
    std::ifstream glow("src/d3d11/vr_star_glow.cpp", std::ios::binary);
    check(bool(glow), "headset glow source available for actual-binding check");
    const std::string glowText((std::istreambuf_iterator<char>(glow)), {});
    const auto cannotBind = glowText.find("if (!canBind) return;");
    const auto bound = glowText.find("vScreenPSSetShaderResourcesRaw(ctx, 0, 1, &bound);", cannotBind);
    const auto note = glowText.find("if (glow.hudIncluded) uiLayerFgHudGlowBound(glow.eye);");
    check(cannotBind < bound && bound < note && note != std::string::npos,
        "only an actually bound HUD-bearing bloom feed contaminates capture, never a failed or star-only feed");
    std::ifstream draws("src/d3d11/vscreen.cpp", std::ios::binary);
    check(bool(draws), "draw source available for secondary-issue refusal check");
    const std::string drawText((std::istreambuf_iterator<char>(draws)), {});
    const auto secondIssues = drawText.find("void uiLayerSecondIssues(");
    const auto multiply = drawText.find("if (uiLayerMultiplyBegin(self)) {", secondIssues);
    const auto multiplyEnd = drawText.find("\n    }", multiply);
    const auto reissue = drawText.find("pureDrawReissue(", multiply);
    const auto endLayer = drawText.find("uiLayerEnd(self);", multiply);
    const auto writeBack = drawText.find("if (uiLayerWriteBackBegin(self)) {", multiplyEnd);
    check(secondIssues < multiply && multiply < reissue && reissue < endLayer && endLayer < multiplyEnd &&
        multiplyEnd < writeBack && writeBack != std::string::npos &&
        drawText.substr(multiplyEnd, writeBack - multiplyEnd).find("else") == std::string::npos,
        "a refused multiply helper skips its colour re-issue and never falls through to an original scene draw");
}

static void sceneSafetyCases() {
    using namespace edvr;
    const UiLayerFamily hudFamilies[] = {UiLayerFamily::kScreen, UiLayerFamily::kPanel, UiLayerFamily::kLoader,
        UiLayerFamily::kSurface, UiLayerFamily::kGuiDirect, UiLayerFamily::kHolo, UiLayerFamily::kFlightHud,
        UiLayerFamily::kSprite, UiLayerFamily::kHoloGeneric, UiLayerFamily::kMapCanvas, UiLayerFamily::kMapSprite,
        UiLayerFamily::kOnFootHud, UiLayerFamily::kScopeMark, UiLayerFamily::kMapMarks, UiLayerFamily::kMapPlane,
        UiLayerFamily::kMapGrid};
    for (auto family : hudFamilies) check(uiLayerFgHudFamily(family), "existing interface family is tracked");
    for (auto family : {UiLayerFamily::kNone, UiLayerFamily::kAfterUi, UiLayerFamily::kOrbitLines,
        UiLayerFamily::kSupercruiseBars, UiLayerFamily::kSpaceDust, UiLayerFamily::kNormalSpaceDust,
        UiLayerFamily::kWeaponsFire, UiLayerFamily::kShieldRipple, UiLayerFamily::kLegacyGlass})
        check(!uiLayerFgHudFamily(family), "scene geometry and after-UI retry do not become new recognized HUD families");

    UiLayerFgSceneSafety safety;
    check(!safety.clean(0, 0) && !safety.clean(41, 2), "invalid sequence or eye cannot certify a clean scene");
    safety.recognize(41, 0);
    safety.finishDraw(true, false, false, true);
    for (bool hasUi : {false, true}) {
        UiLayerFgFacts facts;
        facts.arguments = facts.owner = facts.available = facts.sequence = true;
        facts.eye = facts.size = facts.complete = true;
        facts.hasUi = hasUi;
        facts.sceneUi = !safety.clean(41, 0);
        check(uiLayerFgAdmission(facts) == UiLayerFgRefusal::SceneContainsUi,
            "a forwarded HUD rejects both an empty and a partially populated layer");
    }
    check(safety.clean(41, 1), "contamination is specific to its eye");
    safety.recognize(41, 0);
    safety.finishDraw(true, false, true, true);
    check(!safety.clean(41, 0), "a later successful HUD take cannot clear an earlier scene write");
    // Frame 41's recognized HUD reached the scene before SR. Frame 42
    // redirects it cleanly, but no SR-history reset has been acknowledged.
    safety.recognize(42, 0);
    safety.finishDraw(true, false, true, true);
    // Keep this red/green observation runtime-visible under /O2 /WX.
    const volatile bool nextFrameClean = safety.clean(42, 0);
    check(!nextFrameClean,
        "two-frame HUDless safety: clean redirect after pre-SR HUD fallback requires SR reset acknowledgement");
    const auto recovery = safety.resetToken(42, 0);
    check(recovery && safety.acceptReset(42, 0, recovery) && safety.clean(42, 0),
        "a successful SR reset of the clean source permits recovery");
    safety.recognize(42, 1);
    safety.finishDraw(false, false, false, true);
    check(safety.clean(42, 1), "a known withheld draw does not contaminate the scene");
    safety.finishDraw(true, false, false, true);
    check(safety.clean(42, 1), "a withheld draw leaves no stale candidate for an unrelated draw");
    safety.recognize(43, 1);
    safety.finishDraw(false, true, false, false);
    check(!safety.clean(43, 1) && safety.clean(43, 0), "an unredirected substitute fails closed for its eye");
    safety.recognize(44, 0);
    safety.finishDraw(false, false, false, false);
    check(!safety.clean(44, 0), "an unknown recognized draw outcome fails closed");
    safety.recognize(45, 0);
    safety.issueRefused();
    safety.finishDraw(true, false, true, true);
    check(!safety.clean(45, 0), "an earlier redirected attempt cannot hide a failed primary begin followed by forwarding");
    safety.reset(); // The following no-issue control starts without earlier contaminated history.
    safety.recognize(46, 0);
    safety.issueRefused();
    safety.finishDraw(false, false, false, true);
    check(safety.clean(46, 0), "a failed begin without any issued draw leaves the scene clean");
    safety.recognize(47, -1);
    safety.finishDraw(true, false, false, true);
    check(!safety.clean(47, 0) && !safety.clean(47, 1), "an unproven eye refuses both captures for that sequence");
    check(!safety.clean(48, 0) && !safety.clean(48, 1), "an unproven-eye scene write remains unsafe on the next sequence");
    safety.reset(); // Isolate the bloom provenance controls from the prior unknown-eye write.
    safety.hudGlowBound(48, 1);
    check(safety.clean(48, 0) && !safety.clean(48, 1) && !safety.clean(49, 1),
        "actually bound HUD bloom taints its eye and its retained history");
    safety.recognize(48, 0);
    safety.finishDraw(true, false, true, true);
    check(!safety.clean(48, 1), "successful body extraction does not erase HUD bloom contamination");
    safety.reset(); // Invalid provenance must leave a clean history clean.
    safety.hudGlowBound(49, -1);
    safety.hudGlowBound(0, 0);
    check(safety.clean(49, 0) && safety.clean(49, 1), "invalid bloom provenance cannot contaminate another eye or sequence");
    safety.invalidateHistory();
    safety.recognize(50, 0);
    safety.reset();
    safety.finishDraw(true, false, false, true);
    check(safety.clean(47, 0) && safety.clean(48, 1) && safety.clean(50, 0),
        "device reset drops prior contamination and any pending draw candidate");
    check(!safety.resetToken(50, 0) && !safety.resetToken(50, 1),
        "device reset leaves no pending temporal-history reset revision");
}

static void sceneHistoryResetCases() {
    using namespace edvr;
    for (unsigned eye = 0; eye < 2; ++eye) {
        UiLayerFgSceneSafety safety;
        const unsigned peer = 1 - eye;
        safety.recognize(101, static_cast<int>(eye));
        safety.finishDraw(true, false, false, true);
        check(!safety.clean(101, eye) && !safety.resetToken(101, eye),
            "a recognized pre-SR HUD fallback taints the current source and cannot request detox");
        for (uint64_t sequence : {102ull, 103ull}) {
            safety.recognize(sequence, static_cast<int>(eye));
            safety.finishDraw(true, false, true, true);
            check(!safety.clean(sequence, eye), "clean redirects at N+1 and N+2 do not clear SR contamination");
            check(safety.clean(sequence, peer), "one eye's contaminated history does not taint its clean peer");
        }
        const auto token = safety.resetToken(103, eye);
        check(token != 0 && token == safety.resetToken(103, eye),
            "queries without an acknowledgement retain the same pending revision");
        check(!safety.acceptReset(101, eye, token), "a reset receipt cannot acknowledge a tainted current source");
        check(!safety.resetToken(103, peer) && !safety.acceptReset(103, peer, token),
            "a receipt for the dirty eye cannot acknowledge its clean peer");
        check(!safety.resetToken(0, eye) && !safety.acceptReset(0, eye, token),
            "sequence zero cannot request or acknowledge a reset");
        for (unsigned invalidEye : {2u, UINT_MAX})
            check(!safety.resetToken(103, invalidEye) && !safety.acceptReset(103, invalidEye, token),
                "an invalid eye cannot request or acknowledge a reset");
        check(!safety.acceptReset(103, eye, 0), "revision zero cannot acknowledge contamination");
        check(!safety.acceptReset(103, eye, token + 1), "an unissued revision cannot acknowledge contamination");
        check(!safety.clean(103, eye) && safety.resetToken(103, eye) == token,
            "invalid receipts leave the pending revision unchanged");

        safety.recognize(103, static_cast<int>(eye));
        check(!safety.clean(103, eye) && !safety.resetToken(103, eye) && !safety.acceptReset(103, eye, token),
            "a pending draw prevents certification, reset queries and acknowledgement for its eye");
        check(!safety.clean(104, eye) && !safety.resetToken(104, eye) && !safety.acceptReset(104, eye, token),
            "a pending recognized draw blocks queries and receipts for a different sequence too");
        check(safety.clean(103, peer), "a pending draw does not block the independent peer");
        safety.finishDraw(false, false, false, true);
        check(safety.resetToken(103, eye) == token && !safety.clean(103, eye),
            "a withheld pending draw preserves the earlier dirty history");
        // A failed SR evaluation never calls acceptReset. Its old token must
        // remain pending when the next clean native source arrives.
        check(!safety.clean(104, eye) && safety.resetToken(104, eye) == token,
            "failed SR without acknowledgement cannot claim HUDless on the next frame");
        safety.recognize(104, static_cast<int>(eye));
        safety.finishDraw(true, false, false, true);
        check(!safety.resetToken(104, eye) && !safety.acceptReset(104, eye, token),
            "a new scene fallback cannot acknowledge an earlier clean-source receipt");
        safety.recognize(105, static_cast<int>(eye));
        safety.finishDraw(true, false, true, true);
        const auto newer = safety.resetToken(105, eye);
        check(newer > token, "a newer fallback advances the contamination revision");
        check(!safety.acceptReset(105, eye, token) && !safety.clean(105, eye),
            "a stale revision cannot clear a newer fallback");
        UiLayerFgFacts facts;
        facts.arguments = facts.owner = facts.available = facts.sequence = true;
        facts.eye = facts.size = facts.complete = true;
        facts.sceneUi = !safety.clean(105, eye);
        for (bool hasUi : {false, true}) {
            facts.hasUi = hasUi;
            check(uiLayerFgAdmission(facts) == UiLayerFgRefusal::SceneContainsUi,
                "unacknowledged history refuses both empty and populated HUD publications");
        }
        check(safety.acceptReset(105, eye, newer) && safety.clean(105, eye),
            "the exact current revision recovers after a successful reset of clean raw input");
        facts.sceneUi = !safety.clean(105, eye);
        for (bool hasUi : {false, true}) {
            facts.hasUi = hasUi;
            check(uiLayerFgAdmission(facts) == UiLayerFgRefusal::None,
                "acknowledged clean history admits both empty and populated HUD publications");
        }
        check(!safety.resetToken(105, eye) && !safety.resetToken(106, eye),
            "acknowledged history does not request repeated resets");
        check(!safety.acceptReset(105, eye, newer) && safety.clean(106, eye) && safety.clean(106, peer),
            "a duplicate acknowledgement is refused without disturbing either clean eye");

        UiLayerFgSceneSafety requestedSequence;
        requestedSequence.invalidateHistory();
        const auto requested = requestedSequence.resetToken(301, eye);
        check(requested != 0, "a clean raw source requests a sequence-bound history reset");
        check(!requestedSequence.acceptReset(302, eye, requested) && !requestedSequence.clean(302, eye),
            "the same revision cannot acknowledge an unrequested sequence");
        check(!requestedSequence.acceptReset(301, peer, requested) && !requestedSequence.clean(301, peer),
            "a receipt cannot acknowledge another dirty eye that made no reset request");
        check(requestedSequence.resetToken(302, eye) == requested,
            "a later clean source requests the still-pending revision for its own sequence");
        check(!requestedSequence.acceptReset(301, eye, requested),
            "a newer reset query invalidates the older sequence's receipt");
        check(requestedSequence.acceptReset(302, eye, requested) && requestedSequence.clean(303, eye) &&
            !requestedSequence.clean(303, peer),
            "only the latest requested sequence acknowledges its own eye's reset");
    }

    UiLayerFgSceneSafety activation;
    check(activation.clean(201, 0) && activation.clean(201, 1), "fresh device history is initially clean");
    activation.invalidateHistory();
    check(!activation.clean(201, 0) && !activation.clean(201, 1),
        "HUD extraction activation marks both accumulated histories untrusted");
    const auto left = activation.resetToken(201, 0);
    const auto right = activation.resetToken(201, 1);
    check(left && right, "activation permits reset queries without inventing a current scene HUD write");
    activation.recognize(201, 0);
    check(!activation.resetToken(201, 0) && !activation.acceptReset(201, 0, left),
        "activation cannot be acknowledged while the same eye's draw is pending");
    check(activation.resetToken(201, 1) == right && activation.acceptReset(201, 1, right),
        "a pending left draw does not prevent right-eye reset acknowledgement");
    activation.finishDraw(true, false, true, true);
    check(!activation.clean(201, 0) && activation.clean(201, 1),
        "one eye's reset acknowledgement does not certify the other eye's history");
    check(activation.resetToken(201, 0) == left && activation.acceptReset(201, 0, left),
        "the left eye recovers after its pending draw was safely redirected");
    check(activation.clean(202, 0) && activation.clean(202, 1) &&
        !activation.resetToken(202, 0) && !activation.resetToken(202, 1),
        "both acknowledged eyes remain clean without repeated reset requests");
    activation.invalidateHistory();
    const auto reactivatedLeft = activation.resetToken(202, 0);
    const auto reactivatedRight = activation.resetToken(202, 1);
    check(reactivatedLeft > left && reactivatedRight > right,
        "a later quality activation advances both histories beyond earlier receipts");
    check(!activation.acceptReset(202, 0, left) && !activation.acceptReset(202, 1, right) &&
        !activation.clean(202, 0) && !activation.clean(202, 1),
        "receipts from an earlier quality activation cannot certify the new histories");
    activation.reset();
    check(activation.clean(203, 0) && activation.clean(203, 1) &&
        !activation.resetToken(203, 0) && !activation.resetToken(203, 1),
        "device teardown clears contamination and acknowledged revisions together");
}

static void temporalResetReceiptCases() {
    using namespace edvr;
    // Real objects supply distinct source identities; the matcher compares
    // their addresses only and never treats them as graphics resources.
    const unsigned sourceA = 0, sourceB = 0;
    const UiLayerFgTemporalReset valid{501, 7, 0, &sourceA};
    check(uiLayerFgTemporalResetMatches(valid, valid, true), "an exact valid receipt matches a successful reset");
    check(!uiLayerFgTemporalResetMatches(valid, valid, false), "reset=false cannot acknowledge a matching receipt");
    struct Mismatch { UiLayerFgTemporalReset value; const char* name; };
    const Mismatch mismatches[] = {
        {{501, 7, 0, &sourceB}, "swapped source identity rejects coincident sequence, eye and revision"},
        {{501, 7, 1, &sourceA}, "swapped eye rejects even when the per-eye revision coincides"},
        {{501, 7, 1, &sourceB}, "the peer eye and its own source cannot reuse a coincident revision"},
        {{502, 7, 0, &sourceA}, "a newer sequence rejects the old receipt"},
        {{1, 7, 0, &sourceA}, "a runtime sequence restart rejects an earlier receipt"},
        {{501, 8, 0, &sourceA}, "a changed contamination revision rejects the receipt"},
        {{0, 7, 0, &sourceA}, "sequence zero is an invalid receipt"},
        {{501, 0, 0, &sourceA}, "revision zero is an invalid receipt"},
        {{501, 7, 2, &sourceA}, "an invalid eye is an invalid receipt"},
        {{501, 7, 0, nullptr}, "a null source is an invalid receipt"},
        {{}, "an empty receipt cannot acknowledge a reset"},
    };
    for (const auto& mismatch : mismatches) {
        check(!uiLayerFgTemporalResetMatches(valid, mismatch.value, true), mismatch.name);
        check(!uiLayerFgTemporalResetMatches(mismatch.value, valid, true), mismatch.name);
    }
    check(!uiLayerFgTemporalResetMatches({}, {}, true), "two matching empty receipts are still invalid");
}

using Pixel = std::array<unsigned char, 4>;
struct Image { ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11ShaderResourceView> srv; ComPtr<ID3D11UnorderedAccessView> uav; };
static Image image(ID3D11Device* device, Pixel pixel, bool writable = false,
    unsigned width = 8, unsigned height = 8, DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM) {
    std::vector<Pixel> pixels(static_cast<size_t>(width) * height, pixel);
    D3D11_TEXTURE2D_DESC d{};
    d.Width = width; d.Height = height; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = format; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (writable) d.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
    D3D11_SUBRESOURCE_DATA data{pixels.data(), width * static_cast<UINT>(sizeof(Pixel)), 0};
    Image out;
    hr(device->CreateTexture2D(&d, &data, &out.tex), "pixel texture");
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels = 1;
    hr(device->CreateShaderResourceView(out.tex.Get(), format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? &view : nullptr,
        &out.srv), "pixel view");
    if (writable) hr(device->CreateUnorderedAccessView(out.tex.Get(), nullptr, &out.uav), "pixel UAV");
    return out;
}
static Pixel read(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture) {
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    desc.BindFlags = desc.MiscFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    hr(device->CreateTexture2D(&desc, nullptr, &staging), "readback texture");
    context->CopyResource(staging.Get(), texture);
    D3D11_MAPPED_SUBRESOURCE map{};
    hr(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map), "pixel readback");
    Pixel value{}; std::memcpy(value.data(), map.pData, sizeof(value));
    context->Unmap(staging.Get(), 0); return value;
}
// Read every pixel, accounting for driver row padding. Map also supplies the
// completion proof before a fixture releases its snapshot for slot reuse.
static std::vector<Pixel> readAll(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture) {
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    desc.BindFlags = desc.MiscFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    hr(device->CreateTexture2D(&desc, nullptr, &staging), "full readback texture");
    context->CopyResource(staging.Get(), texture);
    std::vector<Pixel> pixels(static_cast<size_t>(desc.Width) * desc.Height);
    D3D11_MAPPED_SUBRESOURCE map{};
    hr(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map), "full pixel readback");
    for (unsigned y = 0; y < desc.Height; ++y)
        std::memcpy(pixels.data() + static_cast<size_t>(y) * desc.Width,
            static_cast<const unsigned char*>(map.pData) + static_cast<size_t>(y) * map.RowPitch,
            static_cast<size_t>(desc.Width) * sizeof(Pixel));
    context->Unmap(staging.Get(), 0); return pixels;
}
static std::vector<Pixel> pixels(unsigned width, unsigned height, unsigned seed) {
    std::vector<Pixel> out(static_cast<size_t>(width) * height);
    for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
        for (unsigned c = 0; c < 4; ++c)
            out[static_cast<size_t>(y) * width + x][c] = static_cast<unsigned char>(seed + x * 13 + y * 29 + c * 47);
    return out;
}
static void write(ID3D11DeviceContext* context, ID3D11Texture2D* texture, const std::vector<Pixel>& value) {
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    check(value.size() == static_cast<size_t>(desc.Width) * desc.Height, "full source update dimensions");
    context->UpdateSubresource(texture, 0, nullptr, value.data(), desc.Width * static_cast<UINT>(sizeof(Pixel)), 0);
}
// The preceding pool has no handoff operation. A no-op fallback lets this same
// pixel regression demonstrate its runtime failure against that source.
template<class Cache>
static auto retireUiStorage(Cache (&caches)[2], ID3D11DeviceContext* context, ID3D11Device* device, int)
    -> decltype(retireStorage(caches, context, device)) { return retireStorage(caches, context, device); }
template<class Cache>
static bool retireUiStorage(Cache (&)[2], ID3D11DeviceContext*, ID3D11Device*, long) { return true; }
static void retirementCases(ID3D11Device* device, ID3D11DeviceContext* context) {
    namespace adapter = edvr::ui_layer_fg;
    adapter::CaptureCache caches[2];
    auto scene = image(device, {}), layer = image(device, {}), multiply = image(device, {});
    adapter::Source source;
    source.facts.arguments = source.facts.owner = source.facts.available = source.facts.sequence = true;
    source.facts.eye = source.facts.size = source.facts.complete = source.facts.hasUi = true;
    source.info.sequence = 1; source.expectedFrame = scene.tex.Get(); source.useMult = true;
    source.layer = layer.tex.Get(); source.layerView = layer.srv.Get();
    source.multiply = multiply.tex.Get(); source.multiplyView = multiply.srv.Get();
    std::shared_ptr<const edvr::UiLayerFgSnapshot> old[2][3], current[2][3];
    std::vector<Pixel> expected[2][3];
    check(retireUiStorage(caches, context, device, 0), "initial producer retirement accepts empty unbound caches");
    for (unsigned eye = 0; eye < 2; ++eye) for (unsigned slot = 0; slot < 3; ++slot) {
        source.info.eye = eye; ++source.info.sequence; expected[eye][slot] = pixels(8, 8, eye * 51 + slot * 17);
        write(context, layer.tex.Get(), expected[eye][slot]); write(context, multiply.tex.Get(), expected[eye][slot]);
        old[eye][slot] = adapter::capture(context, scene.tex.Get(), source, caches[eye], nullptr);
        check(bool(old[eye][slot]), "old generation fills three UI snapshots per eye");
    }
    edvr::UiLayerSmaaFail failure;
    check(caches[0].ensure(8, 8, &failure), "generation fixture warms actual SMAA cache");
    const auto smaaOutput = caches[0].smaa.out, smaaLookup = caches[0].smaa.area;
    const auto smaaShader = caches[0].smaa.edgesCs;
    check(retireUiStorage(caches, context, device, 0), "producer handoff retires both old shared cache references");
    check(caches[0].smaa.out.Get() == smaaOutput.Get() && caches[0].smaa.area.Get() == smaaLookup.Get() &&
        caches[0].smaa.edgesCs.Get() == smaaShader.Get() && caches[0].builderCalls == 1,
        "producer handoff preserves actual SMAA targets lookup tables shaders and builder state");
    for (unsigned eye = 0; eye < 2; ++eye) for (unsigned slot = 0; slot < 3; ++slot) {
        source.info.eye = eye; ++source.info.sequence;
        current[eye][slot] = adapter::capture(context, scene.tex.Get(), source, caches[eye], nullptr);
        check(bool(current[eye][slot]), "new generation captures while every old snapshot remains held");
        check(readAll(device, context, old[eye][slot]->layer.Get()) == expected[eye][slot] &&
            readAll(device, context, old[eye][slot]->multiply.Get()) == expected[eye][slot], "old generation exact pixels survive shared cache retirement");
    }
    bool foreign = true;
    std::thread otherThread([&] { foreign = retireUiStorage(caches, context, device, 0); }); otherThread.join();
    check(!foreign, "foreign-thread handoff cannot retire either eye");
    ComPtr<ID3D11Device> otherDevice; ComPtr<ID3D11DeviceContext> otherContext;
    hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &otherDevice, nullptr, &otherContext), "retirement foreign device");
    check(!retireUiStorage(caches, otherContext.Get(), otherDevice.Get(), 0) &&
        !retireUiStorage(caches, context, otherDevice.Get(), 0), "foreign context and device cannot retire either eye");
    for (auto& cache : caches) check(!cache.acquire(), "refused handoffs preserve both full three-slot bounds");
    adapter::CaptureCache mismatch[2];
    check(mismatch[0].bind(context, device, 0) && mismatch[1].bind(context, device, 0), "second-eye ownership mismatch fixture");
    auto firstHeld = mismatch[0].acquire();
    check(!retireUiStorage(mismatch, context, device, 0) && firstHeld.use_count() == 2,
        "second-eye preflight refusal leaves first-eye leased cache reference intact");
    check(mismatch[0].resetOwned(), "clear first preflight fixture binding");
    check(!retireUiStorage(mismatch, context, device, 0) && mismatch[0].bind(otherContext.Get(), otherDevice.Get(), 0),
        "failed pair preflight cannot claim an initially unbound eye");
    for (auto& cache : mismatch) check(cache.resetOwned(), "owned preflight fixture cleanup");
    ComPtr<ID3D11Texture2D> remembered[2]; uint64_t allocations[2]{};
    for (unsigned eye = 0; eye < 2; ++eye) {
        remembered[eye] = current[eye][0]->layer; allocations[eye] = caches[eye].textureAllocations;
        for (auto& snapshot : current[eye]) snapshot.reset();
    }
    check(retireUiStorage(caches, context, device, 0), "handoff keeps cache-exclusive complete storage");
    for (unsigned eye = 0; eye < 2; ++eye) {
        source.info.eye = eye;
        auto reused = adapter::capture(context, scene.tex.Get(), source, caches[eye], nullptr);
        check(reused && reused->layer.Get() == remembered[eye].Get() && caches[eye].textureAllocations == allocations[eye],
            "exclusive matching planes survive handoff and ordinary capture without new allocation");
    }
}
static void poolCases(ID3D11Device* device, ID3D11DeviceContext* context) {
    namespace adapter = edvr::ui_layer_fg;
    ComPtr<ID3D11Device> otherDevice; ComPtr<ID3D11DeviceContext> otherContext;
    hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &otherDevice, nullptr, &otherContext), "pool lifecycle device");
    for (unsigned eye = 0; eye < 2; ++eye) {
        adapter::CaptureCache cache;
        auto scene = image(device, {}), layer = image(device, {}), multiply = image(device, {});
        adapter::Source source;
        source.facts.arguments = source.facts.owner = source.facts.available = source.facts.sequence = true;
        source.facts.eye = source.facts.size = source.facts.complete = source.facts.hasUi = true;
        source.info.sequence = 1; source.info.eye = eye; source.expectedFrame = scene.tex.Get();
        source.layer = layer.tex.Get(); source.layerView = layer.srv.Get();
        source.multiply = multiply.tex.Get(); source.multiplyView = multiply.srv.Get(); source.useMult = true;
        edvr::UiLayerFgInfo info;
        const auto initialLayer = pixels(8, 8, 3), initialMultiply = pixels(8, 8, 7);
        write(context, layer.tex.Get(), initialLayer); write(context, multiply.tex.Get(), initialMultiply);
        auto initial = adapter::capture(context, scene.tex.Get(), source, cache, &info);
        check(initial && readAll(device, context, initial->layer.Get()) == initialLayer &&
            readAll(device, context, initial->multiply.Get()) == initialMultiply, "pool initial exact planes");
        // Keep COM objects alive to prevent allocator address recycling. This
        // deterministically fails on the original always-allocate adapter.
        const auto rememberedLayer = initial->layer, rememberedMultiply = initial->multiply;
        const auto rememberedLayerView = initial->layerSrv, rememberedMultiplyView = initial->multiplySrv;
        std::weak_ptr<const edvr::UiLayerFgSnapshot> oldPublication = initial;
        initial.reset();
        check(oldPublication.expired(), "pool retains storage rather than old publication metadata");
        std::array<std::shared_ptr<const edvr::UiLayerFgSnapshot>, 3> held;
        std::array<std::vector<Pixel>, 3> expectedLayer, expectedMultiply;
        for (unsigned slot = 0; slot < held.size(); ++slot) {
            expectedLayer[slot] = pixels(8, 8, 19 + slot * 31);
            expectedMultiply[slot] = pixels(8, 8, 23 + slot * 37);
            write(context, layer.tex.Get(), expectedLayer[slot]); write(context, multiply.tex.Get(), expectedMultiply[slot]);
            ++source.info.sequence;
            held[slot] = adapter::capture(context, scene.tex.Get(), source, cache, &info);
            check(held[slot] && info.fullSupported, "pool captures distinct held publication");
            if (!slot) check(held[0]->layer.Get() == rememberedLayer.Get() &&
                held[0]->multiply.Get() == rememberedMultiply.Get() && held[0]->layerSrv.Get() == rememberedLayerView.Get() &&
                held[0]->multiplySrv.Get() == rememberedMultiplyView.Get(), "retired same-size planes reuse texture and SRV allocations");
            for (unsigned prior = 0; prior <= slot; ++prior)
                check(readAll(device, context, held[prior]->layer.Get()) == expectedLayer[prior] &&
                    readAll(device, context, held[prior]->multiply.Get()) == expectedMultiply[prior],
                    "all held layer and multiply pixels remain exact across captures");
        }
        write(context, layer.tex.Get(), pixels(8, 8, 211)); write(context, multiply.tex.Get(), pixels(8, 8, 223));
        check(!adapter::capture(context, scene.tex.Get(), source, cache, &info) &&
            info.refusal == edvr::UiLayerFgRefusal::CopyFailed && !info.fullSupported, "three leased slots refuse overwrite for native fallback");
        auto emptySource = source; emptySource.facts.hasUi = false; emptySource.useMult = false;
        auto empty = adapter::capture(context, scene.tex.Get(), emptySource, cache, &info);
        check(empty && info.empty && !empty->layer && !empty->multiply, "authoritative empty capture needs no pooled storage");
        const auto releasedLayer = held[1]->layer, releasedMultiply = held[1]->multiply;
        std::weak_ptr<const edvr::UiLayerFgSnapshot> releasedPublication = held[1];
        // Worker-side destruction returns ownership only; it makes no calls on
        // the producer context. Every fixture read above completed its GPU use.
        std::thread release([value = std::move(held[1])]() mutable { value.reset(); }); release.join();
        check(releasedPublication.expired(), "foreign-thread final publication release completes");
        expectedLayer[1] = pixels(8, 8, 67); expectedMultiply[1] = pixels(8, 8, 71);
        write(context, layer.tex.Get(), expectedLayer[1]); write(context, multiply.tex.Get(), expectedMultiply[1]);
        held[1] = adapter::capture(context, scene.tex.Get(), source, cache, &info);
        check(held[1] && held[1]->layer.Get() == releasedLayer.Get() && held[1]->multiply.Get() == releasedMultiply.Get(),
            "only released slot returns to capture");
        for (unsigned slot = 0; slot < held.size(); ++slot)
            check(readAll(device, context, held[slot]->layer.Get()) == expectedLayer[slot] &&
                readAll(device, context, held[slot]->multiply.Get()) == expectedMultiply[slot], "exhaustion and reuse preserve every held pixel");
        held[1].reset();
        auto singleSource = source; singleSource.useMult = false;
        auto single = adapter::capture(context, scene.tex.Get(), singleSource, cache, &info);
        check(single && !single->useMult && !single->multiply && !single->multiplySrv &&
            readAll(device, context, single->layer.Get()) == expectedLayer[1], "unused retained multiply is absent from fresh publication");
        single.reset();
        expectedMultiply[1] = pixels(8, 8, 79); write(context, multiply.tex.Get(), expectedMultiply[1]);
        single = adapter::capture(context, scene.tex.Get(), source, cache, &info);
        check(single && single->multiply.Get() == releasedMultiply.Get() &&
            readAll(device, context, single->multiply.Get()) == expectedMultiply[1], "returning multiply reuses storage with current pixels");
        single.reset();
        auto resizedScene = image(device, {}, false, 13, 9), resizedLayer = image(device, {}, false, 13, 9);
        auto resizedMultiply = image(device, {}, false, 13, 9);
        const auto resizedPixels = pixels(13, 9, 83), resizedTint = pixels(13, 9, 89);
        write(context, resizedLayer.tex.Get(), resizedPixels); write(context, resizedMultiply.tex.Get(), resizedTint);
        auto resizedSource = source; resizedSource.expectedFrame = resizedScene.tex.Get();
        resizedSource.layer = resizedLayer.tex.Get(); resizedSource.layerView = resizedLayer.srv.Get();
        resizedSource.multiply = resizedMultiply.tex.Get(); resizedSource.multiplyView = resizedMultiply.srv.Get();
        auto resized = adapter::capture(context, resizedScene.tex.Get(), resizedSource, cache, &info);
        check(resized && info.width == 13 && info.height == 9 && resized->layer.Get() != releasedLayer.Get() &&
            resized->multiply.Get() != releasedMultiply.Get() && readAll(device, context, resized->layer.Get()) == resizedPixels &&
            readAll(device, context, resized->multiply.Get()) == resizedTint, "resize rebuilds only available storage with exact pixels");
        check(!adapter::capture(context, resizedScene.tex.Get(), resizedSource, cache, &info), "resized leased slot also participates in bound");
        resized.reset();
        auto typedLayer = image(device, {}, false, 8, 8, DXGI_FORMAT_R8G8B8A8_TYPELESS);
        const auto typedPixels = pixels(8, 8, 97); write(context, typedLayer.tex.Get(), typedPixels);
        auto typedSource = source; typedSource.layer = typedLayer.tex.Get(); typedSource.layerView = typedLayer.srv.Get();
        auto typed = adapter::capture(context, scene.tex.Get(), typedSource, cache, &info);
        check(typed && readAll(device, context, typed->layer.Get()) == typedPixels, "texture format change rebuilds exact storage");
        const auto unormTexture = typed->layer;
        const auto unormView = typed->layerSrv;
        typed.reset();
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{}; typedLayer.srv->GetDesc(&sd); sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        ComPtr<ID3D11ShaderResourceView> srgb;
        hr(device->CreateShaderResourceView(typedLayer.tex.Get(), &sd, &srgb), "alternate typed source view");
        typedSource.layerView = srgb.Get();
        typed = adapter::capture(context, scene.tex.Get(), typedSource, cache, &info);
        check(typed && typed->layer.Get() != unormTexture.Get() && typed->layerSrv.Get() != unormView.Get() &&
            readAll(device, context, typed->layer.Get()) == typedPixels, "changed SRV interpretation cannot reuse stale view");
        typed->layerSrv->GetDesc(&sd);
        check(sd.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, "snapshot retains exact source view format");
        check(cache.resetOwned(), "pool reset drops cache ownership while old snapshots remain leased");
        auto newScene = image(otherDevice.Get(), {}, false, 17, 3), newLayer = image(otherDevice.Get(), {}, false, 17, 3);
        const auto newPixels = pixels(17, 3, 109); write(otherContext.Get(), newLayer.tex.Get(), newPixels);
        auto newSource = source; newSource.expectedFrame = newScene.tex.Get(); newSource.useMult = false;
        newSource.layer = newLayer.tex.Get(); newSource.layerView = newLayer.srv.Get();
        auto newSnapshot = adapter::capture(otherContext.Get(), newScene.tex.Get(), newSource, cache, &info);
        check(newSnapshot && newSnapshot->device.Get() == otherDevice.Get() && !newSnapshot->multiply &&
            readAll(otherDevice.Get(), otherContext.Get(), newSnapshot->layer.Get()) == newPixels, "new device captures independently after reset");
        check(!adapter::capture(context, scene.tex.Get(), source, cache, &info) &&
            info.refusal == edvr::UiLayerFgRefusal::ForeignOwner, "old device rejected after pool rebind");
        for (unsigned slot : {0u, 2u})
            check(readAll(device, context, held[slot]->layer.Get()) == expectedLayer[slot] &&
                readAll(device, context, held[slot]->multiply.Get()) == expectedMultiply[slot],
                "held old-device planes survive resize reset and device replacement");
        check(readAll(device, context, typed->layer.Get()) == typedPixels, "held typed plane survives device replacement");
        check(cache.resetOwned() && readAll(otherDevice.Get(), otherContext.Get(), newSnapshot->layer.Get()) == newPixels,
            "new-device held snapshot survives its own cache retirement");
    }
}
static void directCaptureCases(ID3D11Device* device, ID3D11DeviceContext* context, unsigned layerSize) {
    namespace adapter = edvr::ui_layer_fg;
    const Pixel hud{32, 48, 64, 128}, tint{64, 128, 192, 255}, changed{96, 80, 72, 200};
    const auto paint = [&](ID3D11Texture2D* texture, Pixel pixel) {
        write(context, texture, std::vector<Pixel>(static_cast<size_t>(layerSize) * layerSize, pixel));
    };
    for (const auto mode : {edvr::HudAaMode::kOff, edvr::HudAaMode::kSmaa, edvr::HudAaMode::kFxaa}) {
        const auto plane = [&](Pixel pixel = {}) {
            return image(device, pixel, false, layerSize, layerSize);
        };
        auto live = plane(hud), multiply = plane(tint), scene = image(device, {});
        auto otherEye = image(device, {});
        auto firstLayer = plane(), firstMult = plane();
        auto nextLayer = plane(), nextMult = plane();
        auto partialLayer = plane(), unusedMult = plane();
        adapter::Source source;
        source.facts.arguments = source.facts.owner = source.facts.available = source.facts.sequence = true;
        source.facts.eye = source.facts.size = source.facts.complete = source.facts.hasUi = true;
        source.info.eye = 1; source.info.sequence = 61; source.expectedFrame = scene.tex.Get();
        source.layer = live.tex.Get(); source.layerView = live.srv.Get();
        source.multiply = multiply.tex.Get(); source.multiplyView = multiply.srv.Get(); source.useMult = true;
        source.smooth = mode == edvr::HudAaMode::kSmaa;
        source.fxaa = mode == edvr::HudAaMode::kFxaa;

        adapter::CaptureCache cache;
        std::array<std::shared_ptr<const edvr::UiLayerFgSnapshot>, 3> references;
        for (auto& reference : references) {
            reference = adapter::capture(context, scene.tex.Get(), source, cache, nullptr);
            check(bool(reference), "retained slots accept supported HUD sizes independently of the scene");
        }
        const uint64_t allocations = cache.textureAllocations;
        const uint64_t reuses = cache.planeReuses, misses = cache.poolMisses;
        auto* preparedLayer = source.smooth ? cache.smaa.out.Get() :
            source.fxaa ? cache.fxaa.out.Get() : live.tex.Get();

        // This sink records the actual source identities and issues one
        // destination copy per accepted plane on the producer context.
        struct Sink {
            ID3D11DeviceContext* context;
            ID3D11Texture2D* layer;
            ID3D11Texture2D* multiply;
            ID3D11Texture2D* expectedLayer;
            ID3D11Texture2D* expectedMultiply;
            unsigned calls = 0, copies = 0;
            bool acceptMultiply = true;
            bool sourceMatches = false;
        };
        const auto submit = +[](void* cookie, const edvr::UiLayerFgPlanes& planes) noexcept {
            auto& sink = *static_cast<Sink*>(cookie);
            ++sink.calls;
            if (!planes.layer || !planes.multiply || !planes.useMult) return false;
            sink.sourceMatches = planes.layer == sink.expectedLayer && planes.multiply == sink.expectedMultiply;
            sink.context->CopyResource(sink.layer, planes.layer);
            ++sink.copies;
            if (!sink.acceptMultiply) return false;
            sink.context->CopyResource(sink.multiply, planes.multiply);
            ++sink.copies;
            return true;
        };
        Sink first{context, firstLayer.tex.Get(), firstMult.tex.Get(), preparedLayer, multiply.tex.Get()};
        edvr::UiLayerFgInfo info;
        check(!adapter::captureTo(context, otherEye.tex.Get(), source, cache, submit, &first, &info) &&
            info.refusal == edvr::UiLayerFgRefusal::EyeUnproven && !first.calls,
            "wrong-eye source never reaches an interop sink");
        auto wrongView = source;
        wrongView.multiplyView = live.srv.Get();
        check(!adapter::captureTo(context, scene.tex.Get(), wrongView, cache, submit, &first, &info) &&
            info.refusal == edvr::UiLayerFgRefusal::SizeMismatch && !first.calls,
            "wrong multiply view never reaches an interop sink");
        const unsigned otherSize = layerSize == 8 ? 10 : 8;
        const auto wrongSize = image(device, tint, false, otherSize, otherSize);
        auto mismatchedMultiply = source;
        mismatchedMultiply.multiply = wrongSize.tex.Get();
        mismatchedMultiply.multiplyView = wrongSize.srv.Get();
        check(!adapter::captureTo(context, scene.tex.Get(), mismatchedMultiply, cache, submit, &first, &info) &&
            info.refusal == edvr::UiLayerFgRefusal::SizeMismatch && !first.calls,
            "multiply must match both dimensions of the HUD");
        const auto wrongHud = image(device, hud, false, layerSize, otherSize);
        auto mismatchedHud = source;
        mismatchedHud.layer = wrongHud.tex.Get();
        mismatchedHud.layerView = wrongHud.srv.Get();
        mismatchedHud.useMult = false;
        check(!adapter::captureTo(context, scene.tex.Get(), mismatchedHud, cache, submit, &first, &info) &&
            info.refusal == edvr::UiLayerFgRefusal::SizeMismatch && !first.calls,
            "HUD cannot use different scale factors on each axis");

        Sink partial{context, partialLayer.tex.Get(), unusedMult.tex.Get(), preparedLayer, multiply.tex.Get()};
        partial.acceptMultiply = false;
        check(!adapter::captureTo(context, scene.tex.Get(), source, cache, submit, &partial, &info) &&
            partial.calls == 1 && partial.copies == 1 && !info.fullSupported &&
            info.refusal == edvr::UiLayerFgRefusal::CopyFailed,
            "refusal after one plane copy reports an incomplete publication to the caller");
        check(adapter::captureTo(context, scene.tex.Get(), source, cache, submit, &first, &info) &&
            first.calls == 1 && first.copies == 2 && info.fullSupported && !info.empty &&
            info.smoothingApplied == (source.smooth || source.fxaa) &&
            info.sequence == 61 && info.eye == 1 && info.width == 8 && info.height == 8 &&
            info.ownerThread == GetCurrentThreadId() && info.sourceDevice == reinterpret_cast<uintptr_t>(device) &&
            first.sourceMatches,
            "valid publication queues just one copy per actual final HUD or multiply source");

        // Reuse both live objects and the AA cache before reading back either
        // capture. Both destinations must retain the pixels at their door.
        paint(live.tex.Get(), changed);
        paint(multiply.tex.Get(), changed);
        ++source.info.sequence;
        Sink next{context, nextLayer.tex.Get(), nextMult.tex.Get(), preparedLayer, multiply.tex.Get()};
        check(adapter::captureTo(context, scene.tex.Get(), source, cache, submit, &next, &info) &&
            next.copies == 2 && info.sequence == 62 && next.sourceMatches,
            "next frame can reuse the exact producer texture after the copy is enqueued");
        check(cache.textureAllocations == allocations && cache.planeReuses == reuses && cache.poolMisses == misses,
            "direct capture never allocates, rewrites or acquires occupied retained slots");
        const auto referencePixels = readAll(device, context, references[0]->layer.Get());
        check(readAll(device, context, firstLayer.tex.Get()) == referencePixels &&
            readAll(device, context, firstMult.tex.Get()) == readAll(device, context, references[0]->multiply.Get()) &&
            readAll(device, context, partialLayer.tex.Get()) == referencePixels &&
            read(device, context, unusedMult.tex.Get()) == Pixel{},
            "accepted copies precede producer reuse and a declined second copy leaves its destination untouched");
        check(readAll(device, context, nextLayer.tex.Get()) == readAll(device, context, preparedLayer) &&
            read(device, context, nextMult.tex.Get()) == changed,
            "next frame contains the replacement source pixels");
    }
}

namespace joint_filter_test {
// A dense, small version of the 3560/5340 WARP counterexample. The OM draws
// use production blend conversion; the oracle integrates the rendered pixels
// on an integer subtexel grid, independently of the shader's float footprint.
constexpr unsigned width = 32, height = 24;
struct Surface : Image { ComPtr<ID3D11RenderTargetView> rtv; };

static Surface surface(ID3D11Device* device, ID3D11DeviceContext* context,
                       unsigned w, unsigned h, const float clear[4]) {
    Surface result;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    hr(device->CreateTexture2D(&d, nullptr, &result.tex), "joint filter render target");
    hr(device->CreateShaderResourceView(result.tex.Get(), nullptr, &result.srv), "joint filter SRV");
    hr(device->CreateRenderTargetView(result.tex.Get(), nullptr, &result.rtv), "joint filter RTV");
    context->ClearRenderTargetView(result.rtv.Get(), clear);
    return result;
}

// Only the fixture's raster shaders are compiled at runtime. All four tested
// composite variants below use the build-generated production bytecode.
static ComPtr<ID3DBlob> rasterShader(const char* source, const char* entry, const char* profile) {
    wchar_t path[MAX_PATH]{};
    check(GetSystemDirectoryW(path, MAX_PATH) && !wcscat_s(path, L"\\d3dcompiler_47.dll"), "system compiler path");
    // Blobs retain compiler-owned vtables, so keep their module resident.
    static HMODULE module = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto compile = module ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(module, "D3DCompile")) : nullptr;
    check(compile != nullptr, "system fixture compiler");
    ComPtr<ID3DBlob> code, errors;
    const auto result = compile(source, std::strlen(source), "joint filter raster fixture", nullptr, nullptr,
        entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(result) && errors) std::fprintf(stderr, "%s\n", static_cast<const char*>(errors->GetBufferPointer()));
    hr(result, "joint filter raster shader");
    return code;
}

struct Raster {
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11RasterizerState> state;
    ComPtr<ID3D11DepthStencilState> depth;
    explicit Raster(ID3D11Device* device) {
        const char source[] =
            "cbuffer C:register(b0){float4 colour;uint phase;uint3 pad;}"
            "float4 vs(uint i:SV_VertexID):SV_Position{return float4(i==2?3:-1,i==1?3:-1,0,1);}"
            "float4 ps(float4 at:SV_Position):SV_Target{uint2 p=uint2(at.xy);"
            "bool hit=p.x<8?((p.x+p.y)&1)==phase:p.y>=p.x/2+phase;"
            "if(!hit)discard;return colour;}";
        auto code = rasterShader(source, "vs", "vs_5_0");
        hr(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs), "joint fixture VS");
        code = rasterShader(source, "ps", "ps_5_0");
        hr(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps), "joint fixture PS");
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth = 32; cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr(device->CreateBuffer(&cb, nullptr, &constants), "joint fixture draw constants");
        D3D11_RASTERIZER_DESC rs{}; rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE;
        hr(device->CreateRasterizerState(&rs, &state), "joint fixture rasterizer");
        D3D11_DEPTH_STENCIL_DESC ds{};
        hr(device->CreateDepthStencilState(&ds, &depth), "joint fixture depth disabled");
    }
    void draw(ID3D11Device* device, ID3D11DeviceContext* context, const Surface& target,
              unsigned w, unsigned h, const edvr::UiBlendRt& blend, const float colour[4], unsigned phase) {
        struct Params { float colour[4]; unsigned phase, pad[3]; } params{};
        std::memcpy(params.colour, colour, sizeof(params.colour)); params.phase = phase;
        context->UpdateSubresource(constants.Get(), 0, nullptr, &params, 0, 0);
        const auto description = edvr::uiLayerBlendDesc(blend);
        ComPtr<ID3D11BlendState> stateObject;
        hr(device->CreateBlendState(&description, &stateObject), "joint production blend state");
        auto* rtv = target.rtv.Get(); auto* cb = constants.Get();
        context->OMSetRenderTargets(1, &rtv, nullptr); context->OMSetBlendState(stateObject.Get(), nullptr, UINT_MAX);
        context->OMSetDepthStencilState(depth.Get(), 0); context->RSSetState(state.Get());
        const D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1}; context->RSSetViewports(1, &vp);
        context->IASetInputLayout(nullptr); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs.Get(), nullptr, 0); context->PSSetShader(ps.Get(), nullptr, 0);
        context->PSSetConstantBuffers(0, 1, &cb); context->Draw(3, 0);
        context->OMSetRenderTargets(0, nullptr, nullptr);
    }
};

// Joint per-channel attenuation and layer colour, integrated with exact integer
// areas for the supported 1, 5/4 and 6/4 scales. No product of filtered means.
struct Expected { double light[3]{}, attenuation[3]{}, transmittance = 0, direct[3]{}; };
static Expected integrate(const std::vector<Pixel>& layer, const std::vector<Pixel>& mult,
                          const std::vector<Pixel>& direct, unsigned layerWidth,
                          unsigned x, unsigned y, unsigned numerator, bool useMult) {
    Expected result;
    const unsigned x0 = x*numerator, x1 = (x+1)*numerator;
    const unsigned y0 = y*numerator, y1 = (y+1)*numerator;
    for (unsigned sy = y0/4; sy < (y1+3)/4; ++sy) for (unsigned sx = x0/4; sx < (x1+3)/4; ++sx) {
        const unsigned wx = (std::min)(x1, (sx+1)*4) - (std::max)(x0, sx*4);
        const unsigned wy = (std::min)(y1, (sy+1)*4) - (std::max)(y0, sy*4);
        const double weight = double(wx*wy)/double(numerator*numerator);
        const auto i = size_t(sy)*layerWidth+sx;
        result.transmittance += weight*layer[i][3]/255.;
        for (unsigned c = 0; c < 3; ++c) {
            result.light[c] += weight*layer[i][c]/255.;
            result.attenuation[c] += weight*layer[i][3]/255.*(useMult ? mult[i][c]/255. : 1.);
            result.direct[c] += weight*direct[i][c]/255.;
        }
    }
    return result;
}
static int byte(double value) { return int(std::floor((std::max)(0., (std::min)(1., value))*255.+.5)); }

// Dispatch every native/debug twin and every export mode against the same
// finished layer. HDR twins receive deliberately stale LDR alpha, so equality
// requires them to use the per-tap HDR alpha rather than a filtered scalar.
static std::vector<Pixel> dispatch(ID3D11Device* device, ID3D11DeviceContext* context,
    ID3D11ComputeShader* shader, ID3D11Buffer* constants, unsigned variant, unsigned mode,
    unsigned lw, unsigned lh, bool useMult, Pixel world, ID3D11ShaderResourceView* layer,
    ID3D11ShaderResourceView* mult, ID3D11ShaderResourceView* hdr) {
    auto frame = image(device, world, false, width, height);
    auto output = image(device, world, true, width, height);
    edvr::UiLayerCompositeParams p{};
    p.region[2] = p.outSize[0] = width; p.region[3] = p.outSize[1] = height;
    p.uv[2] = p.uv[3] = 1; p.layerSize[0] = float(lw); p.layerSize[1] = float(lh);
    p.useMult = useMult ? 1u : 0u; p.mode = mode;
    context->UpdateSubresource(constants, 0, nullptr, &p, 0, 0);
    ID3D11ShaderResourceView* views[4] = {variant%2 ? nullptr : frame.srv.Get(), layer, mult, hdr};
    auto* uav = output.uav.Get(); context->CSSetShader(shader, nullptr, 0);
    context->CSSetConstantBuffers(0, 1, &constants); context->CSSetShaderResources(0, 4, views);
    context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    context->Dispatch((width+31)/32, (height+7)/8, 1);
    ID3D11ShaderResourceView* empty[4]{}; uav = nullptr;
    context->CSSetShaderResources(0, 4, empty); context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    return readAll(device, context, output.tex.Get());
}

static void run(ID3D11Device* device, ID3D11DeviceContext* context) {
    Raster raster(device);
    const struct { const void* bytes; size_t size; } shaders[] = {
        {edvr::kUiLayerCompositeBytecode, sizeof(edvr::kUiLayerCompositeBytecode)},
        {edvr::kUiLayerCompositeInPlaceBytecode, sizeof(edvr::kUiLayerCompositeInPlaceBytecode)},
        {edvr::kUiLayerCompositeHdrAlphaBytecode, sizeof(edvr::kUiLayerCompositeHdrAlphaBytecode)},
        {edvr::kUiLayerCompositeInPlaceHdrAlphaBytecode, sizeof(edvr::kUiLayerCompositeInPlaceHdrAlphaBytecode)},
    };
    ComPtr<ID3D11ComputeShader> cs[4];
    for (unsigned i = 0; i < 4; ++i)
        hr(device->CreateComputeShader(shaders[i].bytes, shaders[i].size, nullptr, &cs[i]), "joint production shader twin");
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(edvr::UiLayerCompositeParams); bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> constants; hr(device->CreateBuffer(&bd, nullptr, &constants), "joint composite constants");
    edvr::UiBlendRt opaque, multiply;
    multiply.enable = true; multiply.src = edvr::uiblend::kZero; multiply.dst = edvr::uiblend::kSrcColor;
    multiply.mask = edvr::uiblend::kWriteRgb;
    edvr::UiBlendRt overState, multiplyState, planeState;
    check(edvr::uiLayerConvertBlend(opaque, &overState) && edvr::uiLayerConvertBlend(multiply, &multiplyState) &&
        edvr::uiLayerMultiplyBlend(multiply, &planeState), "joint fixture accepted production blend shapes");
    const float black[4] = {0,0,0,1}, white[4] = {1,1,1,1};
    unsigned cases = 0, changed[3]{};
    for (unsigned numerator : {4u, 5u, 6u}) {
        const unsigned lw = width*numerator/4, lh = height*numerator/4;
        check(edvr::uiLayerFgSupportedSize(width, height, lw, lh), "joint native 100/125/150 dimensions");
        edvr::UiLayerSmaa smaa; edvr::UiLayerFxaa fxaa; edvr::UiLayerSmaaFail failure;
        check(edvr::uiLayerSmaaEnsure(smaa, device, lw, lh, &failure) == edvr::UiLayerSmaaState::kMade,
            "joint production SMAA resources");
        check(edvr::uiLayerFxaaEnsure(fxaa, device, lw, lh, &failure) == edvr::UiLayerSmaaState::kMade,
            "joint production FXAA resources");
        // Ordinary opacity, multiply only, coincident and offset overlaps,
        // coloured translucent/multiply overlap, and additive-only light.
        for (unsigned fixture = 0; fixture < 6; ++fixture) {
            const bool useMult = fixture != 0 && fixture != 5;
            auto layer = surface(device, context, lw, lh, edvr::kUiLayerClear);
            auto mult = surface(device, context, lw, lh, edvr::kUiLayerMultClear);
            auto direct = surface(device, context, lw, lh, white);
            if (fixture != 1) {
                edvr::UiBlendRt game = opaque, converted = overState;
                const float ink[4] = {16.f/255, 8.f/255, 4.f/255, 128.f/255};
                const float* colour = black;
                if (fixture >= 4) {
                    game.enable = true; game.src = edvr::uiblend::kOne;
                    game.dst = fixture == 4 ? edvr::uiblend::kInvSrcAlpha : edvr::uiblend::kOne;
                    check(edvr::uiLayerConvertBlend(game, &converted), "joint coloured or additive blend converts");
                    colour = ink;
                }
                raster.draw(device, context, layer, lw, lh, converted, colour, 0);
                raster.draw(device, context, direct, lw, lh, game, colour, 0);
            }
            if (useMult) {
                const unsigned phase = fixture == 3 ? 1 : 0;
                const float tint[4] = {64.f/255, 128.f/255, 192.f/255, 1};
                const float* colour = fixture == 4 ? tint : black;
                raster.draw(device, context, layer, lw, lh, multiplyState, colour, phase);
                raster.draw(device, context, mult, lw, lh, planeState, colour, phase);
                raster.draw(device, context, direct, lw, lh, multiply, colour, phase);
            }
            const auto original = readAll(device, context, layer.tex.Get());
            const auto multPixels = readAll(device, context, mult.tex.Get());
            const auto directPixels = readAll(device, context, direct.tex.Get());
            for (unsigned aa = 0; aa < 3; ++aa) {
                auto* filtered = aa == 1 ? edvr::uiLayerSmaaRun(smaa, context, layer.srv.Get()) :
                    aa == 2 ? edvr::uiLayerFxaaRun(fxaa, context, layer.srv.Get()) : layer.srv.Get();
                check(filtered != nullptr, "joint production smoothing output");
                ComPtr<ID3D11Resource> resource; ComPtr<ID3D11Texture2D> filteredTexture;
                filtered->GetResource(&resource); hr(resource.As(&filteredTexture), "joint finished layer texture");
                const auto pixels = readAll(device, context, filteredTexture.Get());
                if (pixels != original) ++changed[aa];
                // The AA algorithms intentionally remain unchanged. This
                // oracle starts AFTER they filter L/T, with M still separate;
                // it does not claim equivalence to smoothing the pre-AA affine
                // operator, which would require sharing the AA weights with M.
                auto stalePixels = pixels; for (auto& pixel : stalePixels) pixel[3] = 255;
                auto stale = image(device, {}, false, lw, lh);
                context->UpdateSubresource(stale.tex.Get(), 0, nullptr, stalePixels.data(), lw*sizeof(Pixel), 0);
                std::vector<Pixel> native;
                for (unsigned variant = 0; variant < 4; ++variant) for (unsigned mode = 0; mode < (variant ? 2u : 5u); ++mode) {
                    const auto got = dispatch(device, context, cs[variant].Get(), constants.Get(), variant, mode,
                        lw, lh, useMult, Pixel{255,255,255,173}, variant >= 2 ? stale.srv.Get() : filtered,
                        mult.srv.Get(), filtered);
                    if (!variant && !mode) native = got;
                    if (mode == 0) check(got == native, "joint native, in-place and HDR-alpha twins are byte-identical");
                    unsigned maxError = 0;
                    for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
                        const auto at = size_t(y)*width+x;
                        const auto expected = integrate(pixels, multPixels, directPixels, lw, x, y, numerator, useMult);
                        bool covered = false;
                        double minAttenuation = 1, meanAttenuation = 0;
                        for (unsigned c = 0; c < 3; ++c) {
                            covered = covered || expected.light[c] != 0 || expected.attenuation[c] < 1.-1e-12;
                            minAttenuation = (std::min)(minAttenuation, expected.attenuation[c]);
                            meanAttenuation += expected.attenuation[c]/3.;
                        }
                        const int alpha = covered ? (std::max)(1, int(std::ceil((1-minAttenuation)*255.-1e-10))) : 0;
                        for (unsigned c = 0; c < 3; ++c) {
                            const double colour = expected.light[c]+expected.attenuation[c];
                            int want = byte(colour);
                            if (mode == 1) want = byte(expected.light[c]+(c == 1 ? .08 : c == 2 ? .25 : 0)*(1-meanAttenuation));
                            if (mode == 2 && !covered) want = 0;
                            if (mode == 3) want = byte(expected.light[c]);
                            if (mode == 4) want = byte((std::min)(1., colour)-(1-got[at][3]/255.));
                            const unsigned error = unsigned(std::abs(int(got[at][c])-want));
                            maxError = (std::max)(maxError, error);
                            if (!aa && !mode) {
                                const int directError = std::abs(int(got[at][c])-byte(expected.direct[c]));
                                if (directError > 1) std::printf("joint direct quality=%u fixture=%u x=%u y=%u channel=%u got=%u want=%d\n",
                                    numerator*25, fixture, x, y, c, got[at][c], byte(expected.direct[c]));
                                check(directError <= 1, "joint actual converted draws equal direct rendering before area filtering");
                            }
                            if (mode == 4) check(std::abs(int(got[at][c])+255-int(got[at][3])-int(native[at][c])) <= 1,
                                "joint NVIDIA UI plus HUDless reconstructs native within one UNORM step");
                        }
                        const int wantAlpha = mode == 2 ? (covered ? 255 : 0) : mode == 3 ? byte(1-expected.transmittance) :
                            mode == 4 ? alpha : 173;
                        check(std::abs(int(got[at][3])-wantAlpha) <= (mode == 3 || mode == 4 ? 1 : 0),
                            "joint coverage, legacy alpha and NVIDIA alpha keep their respective contracts");
                        if (mode == 4 && !covered) check(got[at] == Pixel{}, "joint neutral export remains RGBA0");
                    }
                    if (maxError > 1) std::printf("joint filter quality=%u fixture=%u aa=%u variant=%u mode=%u max_error=%u\n",
                        numerator*25, fixture, aa, variant, mode, maxError);
                    check(maxError <= 1, "joint production sampling matches independent dense operator oracle within one UNORM step");
                    ++cases;
                }
            }
        }
        context->ClearState();
    }
    check(changed[1] && changed[2], "joint SMAA and FXAA controls actually change raster edges");
    std::printf("joint filter: %u shader cases, 100/125/150, raw/SMAA/FXAA, four native/debug twins and three exports; changed SMAA=%u FXAA=%u\n",
        cases, changed[1], changed[2]);
}
} // namespace joint_filter_test

static void gpu() {
    namespace adapter = edvr::ui_layer_fg;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, nullptr, &context), "WARP device");
    checks += native_hud_dxbc_cases::runGpu(device.Get(), context.Get());
    poolCases(device.Get(), context.Get());
    retirementCases(device.Get(), context.Get());
    for (unsigned layerSize : {8u, 10u, 12u})
        directCaptureCases(device.Get(), context.Get(), layerSize);
    joint_filter_test::run(device.Get(), context.Get());
    ComPtr<ID3D11ComputeShader> sentinelShader;
    hr(device->CreateComputeShader(edvr::kUiLayerCompositeInPlaceBytecode, sizeof(edvr::kUiLayerCompositeInPlaceBytecode),
        nullptr, &sentinelShader), "distinct sentinel CS");
    edvr::UiLayerCompositeParams p{};
    p.region[2] = p.region[3] = 8; p.uv[2] = p.uv[3] = 1;
    p.layerSize[0] = p.layerSize[1] = 8; p.outSize[0] = p.outSize[1] = 8; p.useMult = 1;
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(p); bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA initial{&p, 0, 0}; ComPtr<ID3D11Buffer> sentinelConstants;
    hr(device->CreateBuffer(&bd, &initial, &sentinelConstants), "sentinel constants");
    const Pixel hud{32, 48, 64, 128}, tint{64, 128, 192, 255}, world{80, 100, 120, 255};
    auto live = image(device.Get(), hud), liveMult = image(device.Get(), tint);
    auto scene = image(device.Get(), world), wrongEye = image(device.Get(), world);
    auto sent0 = image(device.Get(), {}), sent1 = image(device.Get(), {}), sent2 = image(device.Get(), {});
    auto sentOut = image(device.Get(), {}, true);
    ComPtr<ID3D11SamplerState> sampler;
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr(device->CreateSamplerState(&sd, &sampler), "sentinel sampler");
    const auto bindSentinels = [&] {
        ID3D11Buffer* cb = sentinelConstants.Get();
        ID3D11ShaderResourceView* inputs[3] = {sent0.srv.Get(), sent1.srv.Get(), sent2.srv.Get()};
        ID3D11UnorderedAccessView* target = sentOut.uav.Get();
        ID3D11SamplerState* samplers[2] = {sampler.Get(), sampler.Get()};
        context->CSSetShader(sentinelShader.Get(), nullptr, 0); context->CSSetConstantBuffers(0, 1, &cb);
        context->CSSetShaderResources(0, 3, inputs); context->CSSetUnorderedAccessViews(0, 1, &target, nullptr);
        context->CSSetSamplers(0, 2, samplers);
    };
    const auto sentinels = [&] {
        ComPtr<ID3D11ComputeShader> cs; ComPtr<ID3D11Buffer> cb; ComPtr<ID3D11UnorderedAccessView> uav;
        context->CSGetShader(&cs, nullptr, nullptr); context->CSGetConstantBuffers(0, 1, &cb);
        context->CSGetUnorderedAccessViews(0, 1, &uav);
        check(cs.Get() == sentinelShader.Get() && cb.Get() == sentinelConstants.Get() && uav.Get() == sentOut.uav.Get(),
            "actual adapter restores sentinel CS/CB0/UAV0");
        ID3D11ShaderResourceView* srvs[3]{}; context->CSGetShaderResources(0, 3, srvs);
        const bool same = srvs[0] == sent0.srv.Get() && srvs[1] == sent1.srv.Get() && srvs[2] == sent2.srv.Get();
        for (auto* view : srvs) if (view) view->Release();
        check(same, "actual adapter restores sentinel SRV0..2");
        ID3D11SamplerState* ss[2]{}; context->CSGetSamplers(0, 2, ss);
        const bool sameSamplers = ss[0] == sampler.Get() && ss[1] == sampler.Get();
        for (auto* state : ss) if (state) state->Release();
        check(sameSamplers, "actual adapter restores samplers0..1");
    };
    adapter::CaptureCache cache;
    adapter::Source source;
    source.facts.arguments = source.facts.owner = source.facts.available = source.facts.sequence = true;
    source.facts.eye = source.facts.size = source.facts.complete = source.facts.hasUi = true;
    source.info.sequence = 42; source.info.eye = 0; source.expectedFrame = scene.tex.Get();
    source.layer = live.tex.Get(); source.layerView = live.srv.Get();
    source.multiply = liveMult.tex.Get(); source.multiplyView = liveMult.srv.Get(); source.useMult = true;
    edvr::UiLayerFgInfo info;
    bindSentinels();
    auto snapshot = adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info);
    check(snapshot && info.fullSupported && !info.empty, "actual production capture"); sentinels();
    check(!adapter::capture(context.Get(), wrongEye.tex.Get(), source, cache, &info) &&
        info.refusal == edvr::UiLayerFgRefusal::EyeUnproven, "same-size same-device wrong-eye frame rejected"); sentinels();
    ComPtr<ID3D11DeviceContext> deferred; hr(device->CreateDeferredContext(0, &deferred), "deferred fixture");
    check(!adapter::capture(deferred.Get(), scene.tex.Get(), source, cache, &info) &&
        info.refusal == edvr::UiLayerFgRefusal::ForeignOwner, "deferred capture rejected"); sentinels();
    source.smooth = true;
    auto smooth = adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info);
    check(smooth && info.smoothingApplied, "actual production SMAA capture"); sentinels();
    check(cache.builderCalls == 1 && cache.reused == 0, "first smoothed capture builds once");
    const auto cachedShader = cache.smaa.edgesCs;
    const auto cachedLookup = cache.smaa.area;
    const auto cachedOutput = cache.smaa.out;
    const Pixel smoothFirst = read(device.Get(), context.Get(), smooth->layer.Get());
    const auto smoothPixels = readAll(device.Get(), context.Get(), smooth->layer.Get());
    std::array<Pixel, 64> newUi; newUi.fill(Pixel{96, 80, 72, 200});
    context->UpdateSubresource(live.tex.Get(), 0, nullptr, newUi.data(), 8 * sizeof(Pixel), 0);
    auto smoothNext = adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info);
    check(smoothNext && cache.builderCalls == 1 && cache.reused == 1, "same size reuses builder and resources"); sentinels();
    check(cache.smaa.edgesCs.Get() == cachedShader.Get() && cache.smaa.area.Get() == cachedLookup.Get() &&
        cache.smaa.out.Get() == cachedOutput.Get(), "SMAA shader LUT and target identities retained");
    check(smoothNext->layer.Get() != smooth->layer.Get() && smoothNext->layer.Get() != cache.smaa.out.Get() &&
        read(device.Get(), context.Get(), smoothNext->layer.Get()) != smoothFirst &&
        read(device.Get(), context.Get(), smooth->layer.Get()) == smoothFirst,
        "changed UI gets independent immutable smoothed pixels");
    smoothNext.reset(); // Leave a slot for the actual failure/exception calls.
    newUi.fill(hud); context->UpdateSubresource(live.tex.Get(), 0, nullptr, newUi.data(), 8 * sizeof(Pixel), 0);
    auto mismatched = source; mismatched.layerView = wrongEye.srv.Get();
    check(!adapter::capture(context.Get(), scene.tex.Get(), mismatched, cache, &info),
        "smoothed capture refuses SRV naming a different texture"); sentinels();
    check(!cache.bind(deferred.Get(), device.Get(), 0) && !cache.bind(context.Get(), device.Get(), 1),
        "cache refuses foreign context or eye");
    bool foreignBind = true, foreignReset = true;
    std::thread foreign([&] { foreignBind = cache.bind(context.Get(), device.Get(), 0); foreignReset = cache.resetOwned(); });
    foreign.join();
    check(!foreignBind && !foreignReset && cache.smaa.out.Get() == cachedOutput.Get(),
        "cache refuses foreign thread without clearing producer resources");
    static unsigned failedSmaaCalls = 0, threwSmaaCalls = 0;
    const auto failAfterSmaa = +[](edvr::UiLayerSmaa& smaa, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* layer) -> ID3D11ShaderResourceView* {
        ++failedSmaaCalls;
        edvr::uiLayerSmaaRun(smaa, ctx, layer); return nullptr;
    };
    check(!adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info, failAfterSmaa), "capture failure after actual SMAA"); sentinels();
    check(failedSmaaCalls == 1, "failure injection reached SMAA rather than pool exhaustion");
    const auto throwAfterSmaa = +[](edvr::UiLayerSmaa& smaa, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* layer) -> ID3D11ShaderResourceView* {
        ++threwSmaaCalls;
        edvr::uiLayerSmaaRun(smaa, ctx, layer); throw std::runtime_error("injected failure after SMAA");
    };
    check(!adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info, throwAfterSmaa), "capture exception after actual SMAA"); sentinels();
    check(threwSmaaCalls == 1, "exception injection reached SMAA rather than pool exhaustion");
    auto recoveredSmooth = adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info);
    check(recoveredSmooth && readAll(device.Get(), context.Get(), smooth->layer.Get()) == smoothPixels &&
        readAll(device.Get(), context.Get(), recoveredSmooth->layer.Get()) == smoothPixels,
        "SMAA failure storage recovers without changing held smoothed pixels"); sentinels();
    recoveredSmooth.reset();
    source.smooth = false;
    source.fxaa = true;
    auto fxaa = adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info);
    check(fxaa && info.smoothingApplied && fxaa->layer.Get() != cache.fxaa.out.Get(),
        "FXAA publishes an immutable copy"); sentinels();
    check(readAll(device.Get(), context.Get(), fxaa->layer.Get()) ==
          readAll(device.Get(), context.Get(), cache.fxaa.out.Get()), "published FXAA pixels match the filter output");
    fxaa.reset();
    source.fxaa = false;
    std::array<Pixel, 64> changed; changed.fill(Pixel{200, 0, 0, 0});
    context->UpdateSubresource(live.tex.Get(), 0, nullptr, changed.data(), 8 * sizeof(Pixel), 0);
    context->UpdateSubresource(liveMult.tex.Get(), 0, nullptr, changed.data(), 8 * sizeof(Pixel), 0);
    check(read(device.Get(), context.Get(), snapshot->layer.Get()) == hud &&
          read(device.Get(), context.Get(), snapshot->multiply.Get()) == tint,
          "native world and HUD can advance while the worker uses the saved UI planes");
    source.facts.hasUi = false; source.useMult = false;
    source.layer = nullptr; source.layerView = nullptr; source.multiply = nullptr; source.multiplyView = nullptr;
    auto empty = adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info);
    check(empty && info.empty && info.fullSupported, "actual authoritative empty capture"); sentinels();
    source.facts.complete = false;
    check(!adapter::capture(context.Get(), scene.tex.Get(), source, cache, &info), "missing publication is not empty"); sentinels();
    std::weak_ptr<const edvr::UiLayerFgSnapshot> lease = snapshot;
    auto retained = snapshot; snapshot.reset(); check(!lease.expired(), "consumer lease retains snapshot");
    retained.reset(); check(lease.expired(), "snapshot retires after final lease");
    check(cache.resetOwned() && !cache.smaa.ready() && !cache.fxaa.ready(), "owned lifecycle reset releases HUD antialiasing resources");
    check(readAll(device.Get(), context.Get(), smooth->layer.Get()) == smoothPixels, "snapshot survives cache reset");
    ComPtr<ID3D11Device> otherDevice; ComPtr<ID3D11DeviceContext> otherContext;
    hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &otherDevice, nullptr, &otherContext), "other lifecycle device");
    check(cache.bind(otherContext.Get(), otherDevice.Get(), 0), "owned reset permits new context/device binding");
    check(!cache.bind(context.Get(), device.Get(), 0), "wrong device/context rejected after rebind");
    check(cache.resetOwned(), "final owned cache retirement");
    check(read(device.Get(), context.Get(), scene.tex.Get()) == world, "source world unchanged");
}

int main(int argc, char** argv) {
    try {
        check(argc == 1 || (argc == 2 && !std::strcmp(argv[1], "--gpu")), "optional --gpu only");
        checks += native_hud_dxbc_cases::runCpu();
        contracts();
        sceneSafetyCases();
        sceneHistoryResetCases();
        temporalResetReceiptCases();
        if (argc == 2) gpu();
        std::printf("PASS ui_layer_fg_test: %u checks; WARP=%s; live calls=0\n", checks, argc == 2 ? "yes" : "not run");
        return 0;
    } catch (const std::exception& e) { std::fprintf(stderr, "FAIL ui_layer_fg_test: %s\n", e.what()); return 1; }
}
