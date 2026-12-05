# Native HUD with world-only frame generation

## Status

The latest December 5 flight uses `8fae2a776`; both log versions match. The
user confirms that ghosting is resolved, but the holo screen, an on-foot wall
advertisement and ED-UP's FPS/CPU/GPU readout move during head turns with frame
generation enabled. The readout itself shifts within the headset view, not only
relative to the game scene. UI stability is not fixed.

Request 3 removed copied native-world background from the HUD export. The
installed correction keeps the same independent alpha HUD for eligible native
endpoints, generated frames and retained repeats. Complete native fallback
remains available. Current work checks actual UI camera provenance, readout
placement and submission transitions. Neither a HUD camera mismatch nor a
runtime compositor defect is proved. World-generation math is unchanged.

Fourteen desktop OpenXR assertions failed before the installed correction,
including native HUD pixels/pose and FPS slot continuity, and passed afterward.
Full Windows validation passed in 206.7 seconds, including 6,452 desktop OpenXR
checks and 4,623 FG policy checks. The sanctioned installation and verification
preserved all 95 protected settings paths. No new diagnostic configuration key
has been added.

The installed diagnostic adds read-only evidence at the final `xrEndFrame`
dispatch and HUD draw bindings. The user reports unchanged motion and confirms
the test was at the concourse advertisement. Its full Windows validation passed
in 209.8 seconds (6,850 OpenXR and 226 UI-world checks); all 95 protected
settings paths were unchanged by installation.

Across 5,593 FPS-bearing submissions, the quad's placement-change count is
zero. Changing raster width moves the fixed-center readout's leading edge: 1152
to 1300 pixels shifts it by 40.254 mm. This explains one text-layout defect,
not the advertisement. The sampled camera families consume b0 clip constants,
while the diagnostic captured b1; no effective HUD-camera mismatch has been
proved. The on-foot world-screen route is inactive in this flight.

The next candidate stabilizes the measured compact readout layout and makes one
request for existing eye capture per graphics device/runtime generation after
new generated delivery. This temporary instrument saves raw, model, pre-UI and
final images plus the draw census to identify the advertisement's ownership.
Optional input 19 adds the separate FG physical-motion guide at the same source
frame's handoff; it does not prove backend acceptance. No diagnostic key or
menu setting changes. The advertisement is not fixed. Full Windows validation
including the FG motion capture passes in 178.8 seconds (402 menu raster, 909
menu layout, 230 UI-world and 6,851 OpenXR checks). Headset evidence from this
candidate is pending.

NVIDIA UI Recomposition stays disabled. It would interpolate HUD and world
separately; the current investigation retains the native HUD overlay.

Earlier flights established the strict optical-center capture blocker on
`d9bd140c2`, followed by worse world/HUD doubling on `6e214ff8c`. The
`b925efa28` HUD-only export removed native-world backing and passed full
Windows validation in 174.2 seconds (326 provider and 6,377 desktop OpenXR
checks). Its focused publisher run passed 2,721,505 checks with synthetic NGX
admission, including the world-dependent HUD regression that failed before
correction. Those checks did not establish headset stability. A separate 6x
late-delivery issue remains; see Remaining delivery issue and Offline NVIDIA
geometry check below.

## Evidence and ruled-out causes

- In the actual GDI raster/metadata regression, 240 checks run with eight
  failures before the layout correction. Keeping the FPS value at 90 while
  changing CPU time from 1.4 to 11.4 ms changes width 1274 to 1300 and moves
  the common prefix by 7.072 mm at the configured 1.4 m distance. FG state
  changes produce larger shifts. This establishes text placement, not a change
  in the quad's physical pose or depth.
- A read-only OpenVR background client captured both eyes from the live SteamVR
  mirror, including the readout and concourse panels. A second capture overlaps
  a 23.56-degree turn from its initial pose; the user confirms the
  advertisement jumped. The sparse mirror pairs do not isolate an ad-only
  displacement, contain some mixed/stale image bands, and read the two eyes
  20-29 ms apart. They are not proof of a stereo or runtime compositor bug.
- Ruled out in source: feeding SR history-invalidated UI vectors directly to
  FG. `FGPhysicalMotion` is a separate plane written before SR's `hidden`
  history invalidation. This does not establish the actual advert's vectors.
- Existing eye input `MV` saves SR vectors, not the separate FG plane. Optional
  input 19, `FGPhysicalMotion`, now copies the fresh guide immediately before
  FG handoff for internal eye 0 on that capture's source frame. The
  availability log names its anatomical eye; absent data is explicit. Existing
  indices stay unchanged. The reader preserves signed RG16F values and FG's
  65504 sentinel, distinct from SR's history rejection. This records an offered
  guide, not successful backend consumption or a diagnosis of the
  advertisement.
- Ruled out in the verified `8fae2a776` flight: the application changing the
  FPS quad's pose or reference space during the reported movement. All 5,593
  observed FPS submissions retain its pose and `VIEW` handle; 264 sampled quads
  retain flags, eye visibility and backing too. Text width still varies.
- Ruled out in that flight: the legacy on-foot world-screen route causing the
  current mismatch. Its reports show `state=observing`, `gate=no`, zero frames,
  injections, ownership and eye takes while the journal says on foot.
- Not established by camera sampling: the effective draw transform. All 384
  samples cover the dust/flight-HUD shader families, whose owner recipes read
  VS b0 constants 4-7. The sampled b1 rows and announced head pose are not that
  effective clip transform. Family labels alone do not identify scene content.
- Ruled out as a complete explanation: alternating native/generated HUD blend
  models. The verified `cccd3935a` flight retains independent alpha composition
  while generated and native counters advance, yet head-turn movement remains.
- Ruled out in desktop submission tests: changing the FPS quad to world space,
  varying its configured pose with scene poses, duplicate quad submission, and
  using the source endpoint's time for `xrEndFrame`. The quad stays in `VIEW`
  space and frame end uses the current runtime time. These tests do not prove
  the physical compositor's behavior or dynamic raster metadata in flight.
- Unresolved camera attribution: the verified flight reports multiple head pose
  samples per native frame (up to 11, angular p95 1.522 degrees). The UI
  capture has no measured draw-camera orientation, so those samples alone do
  not establish which pose rasterized the hologram.
- Observed separately: by 19:31 UTC the generated counter stalls while native
  presentation continues and `images_behind` increases. Complete-native
  fallback occurs; its relationship to the reported movement is unproved.
- Ruled out: Auto never requesting generation. The graphics log records
  `effective=2x reason=sustained load` at 09:13:12 and again at 09:22:19.
- Ruled out: the F8 menu being the sustained blocker. Runtime samples with
  `menu=0` still report `last_failure=65538` (native HUD coverage),
  `active_multiplier=0` and `generated_pairs=0`.
- The provider's `known_blocked` counter is incremented after complete
  bilateral coverage observation fails `captureMayInterpolate`. On this
  world-only route, that calls the exact-center test in `native_fg_coverage.h`.
- Scaling pixel dimensions cannot supply a missing view translation. The old
  compositor maps rays by relative rotation and cannot claim a general
  translational mapping without geometry or depth.
- Ruled out: the original capture blocker persists on `6e214ff8c`. Its latest
  flight records more than 22,000 capture sources and 1,056 cumulative
  generated presentations with translated optical centers.
- Ruled out: the sampled 6x interval demonstrates bad 6x intermediates. From
  18:14:37.719 through 18:15:07.690 UTC, `generated_presented` stays at 1,056,
  while native presentations increase by 735 and repeated presentations by
  292. Provider synthesis and consumer presentation are different evidence.
- `kUiLayerCompositeHlsl` mode 2 exports `layer.rgb + nativeWorld.rgb * layer.a
  * multiply.rgb` with alpha 1 wherever any HUD operator is present. The
  resulting independent layer contains native world, not just HUD pixels. This
  is a concrete second world contribution wherever HUD is translucent.
- The direct-NGX guide specifies previous-minus-current motion in input pixels
  with unity scale. A reciprocal-resolution scale change is not supported by
  its detailed parameter contract; see the pinned [NVIDIA FG
  guide](https://raw.githubusercontent.com/NVIDIA/DLSS/374959484e79a640feaba44c93ac8cfb0a03f5b5/doc/DLSS-FG%20Programming%20Guide.pdf).
- Ruled out in the desktop host fixture: generated frames change the FPS quad's
  pose, physical distance, VIEW space, eye visibility, crop or backing.
  Forty-two added checks pass on the unfixed source. Its layer slot changes
  because an independent HUD projection is inserted ahead of it.
- The verified `b925efa28` flight's sampled HUD window reports zero classified
  UI left in the scene, swapped eyes, smoothing faults and world-marker draws.
  This does not exclude unnamed UI shaders. The source still deliberately
  leaves some world-marker, sphere/corona and on-foot text families in the
  scene; that separate classification gap is not established as this flight's
  cause.

## Head-turn diagnostics

The December 5 still/moving screenshots identify a cyan advertisement on the
concourse wall behind an NPC at the bar. It should remain attached to the wall
as the viewpoint changes. These images do not identify its shader or prove that
this material was extracted as HUD. That distinction matters: world-anchored
content and the head-locked FPS readout require different placement rules.

The diagnostic records final, sanitized `xrEndFrame` arguments immediately
before runtime dispatch, after FPS preparation. `native_ui_submit` records quad
space, pose, size, crop, backing, revision, ordering and current display time.
The accompanying `native_ui_projection` rows copy both eyes' actual projection
views. `ui_sequence` and `ui_time` identify the independent HUD's native
source; the separately labelled phase/source hints are not frame-end times.
Kind 0 denotes the ordinary boundary; other values are the existing
`NativePresentationKind` plus one. Counts observe every submission; detailed
samples are limited to four per ten seconds to preserve the native flight log's
8 MB capacity. The diagnostic changes no layer, pose, image, source admission
or setting.

The graphics-side camera probe records actual VS/PS b1 bindings and exact
buffer-matched CPU writes. It never borrows the latest unrelated buffer or
performs synchronous GPU readback. Measured view rows and known clip-column
recipes are labelled separately from the announced temporal head pose; unknown
shader layouts, stale writes and unavailable evidence stay explicit. The probe
announces arming and expiry and is limited to 128 samples over at most 60
seconds after new generated output. It can rearm on a new activation or runtime
generation. There is no new diagnostic configuration key.

The new final-dispatch regression fails when its observer is not called.
Additional WARP cases exercise real projection rendering, head and seated
rotation, raster dimensions crossing small/full/medium backing tiers, and
upload timeouts. The first expanded run exposed a test-fixture mistake:
readback selected the latest acquired image during a timeout, while OpenXR
composition uses the [last successfully released
image](https://registry.khronos.org/OpenXR/specs/1.1-khr/html/xrspec.html#xrReleaseSwapchainImage).
Tracking the released index corrects that model and retains the exact pixel
assertion; it does not establish a production rendering fault.

Missing `state=armed` means that camera sampling was not established, not that
the cameras matched. Missing advertisement records cannot establish whether
that material was extracted as HUD: unknown HDR shaders before UI watching
begins can bypass these hooks. Shader/family throttling is selective.

## Projection contract

OpenXR permits projection views with independently specified poses and fields
of view. The runtime maps each submitted projection to the display. A separate
HUD projection retains its own source poses rather than inventing a mapping
into the generated world's projection. This does not claim per-pixel HUD depth
or a portable guarantee of depth-aware positional reprojection. See the
[projection view
contract](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrCompositionLayerProjectionView.html)
and [composition alpha
flags](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrCompositionLayerFlagBits.html).

Request 3 negotiates `NATIVE_ALPHA_PROJECTION`: layer RGB with alpha equal to
one minus layer transmittance. The export does not depend on native world RGB.
Request 1/2 consumers retain their original contracts, and a request-3 consumer
rejects the older background-bearing flags. NGX still receives only world
images. A colored multiply cannot be encoded by scalar XR alpha, so both eyes
use the complete original native endpoint for that source while world-only NGX
history continues.

The native HUD uses premultiplied transparency after the world layer. Both
eyes, their swapchain ownership, the reference space and the runtime's layer
budget must be valid before submission. Fade and unavailable-layer routes
retain the complete native image. A failed end-frame call is never retried with
a different list of layers.

When HUD-only alpha planes are available, native endpoints and retained repeats
use the same world/HUD projections as generated frames. Native world is kept
separate so the HUD is applied exactly once. Equal world content and poses now
have equal HUD edge filtering across phases, including stereo disparity. The
older background-bearing coverage contracts keep their complete native image.
Fade, unavailable HUD, plugin ordering and colored multiply also retain
complete native presentation. These fallback routes do not claim a separate HUD
plane. The HUD layer budget stays reserved throughout negotiated FG, so a
runtime limited to two layers does not flash the optional FPS overlay on
native-only endpoints. Three-layer runtimes retain the world/HUD/FPS order.

## Remaining delivery issue

A deterministic desktop reproduction uses 6x output, native sources 20 ms
apart, and batches ready 20 ms after their B endpoint. Cold, established and
recovery schedules all advance the native watermark before the intermediates
arrive. The separate regression patch preserves the failing reproduction.
Removing native background from the HUD does not repair this delivery policy; a
bounded playback timeline is separate work, not a claimed result of the
composition candidate.

## Offline NVIDIA geometry check

An isolated RTX 5090 probe exercises the production NGX backend with three
textured depths, asymmetric stereo frusta, translation and yaw. Each 2x/6x run
produces 55 ready pairs and five suppressed history seeds. Static checks pass,
and all 180 sampled depth/eye/phase regions select zero integer shift against
intermediate-camera reference images. In the larger combined-motion 2x case,
sampled RGB error is 1.99/255 against the midpoint camera and 9.49/255 against
B. This argues against relabeling every generated image with B's pose.

The probe measures one final pair per case at 640x640, with 416x416 guides. It
does not establish subpixel or general projective equivalence, binocular
disparity, jittered SR behavior, full-resolution Elite inputs or headset
reprojection quality. The game's 3560x3560 world and 2314x2314 guide sizes have
the same ratio. No game attachment, XR session or settings change is involved.
