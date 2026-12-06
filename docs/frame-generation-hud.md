# NVIDIA UI Recomposition for native frame generation

## Status

The user reports game-HUD ghosting with NVIDIA UI Recomposition and considers
the replacement a failed headset test on December 6. Both latest available
flight logs match installed `57aa4974c`; they show 2x, requested
`ui_recomposition=1`, qualified stereo and generated delivery. This proves
generation ran, rather than that every UI pixel was handled correctly. The
coverage correction passes full native Windows validation in 260.0 seconds,
with 302 named checks; it does not establish game-HUD stability. Live
full/HUDless/UI ownership remains unproved. The current source does not remove
HUD from the captured world plane; it assumes the earlier redirect/temporal
path excluded it. The current candidate corrects the UI export's documented
alpha contract; this does not establish the cause of the reported ghosting. No
game setting is changed.

The shared HUD Panels path includes ship and on-foot families at 100%, 125% and
150%. Its old export used one minus layer transmittance as UI alpha; additive
light retained nonzero RGB with zero alpha. That violates NVIDIA's
nonzero-alpha requirement for UI pixels. Numeric production-shader regression
fails on the old source. NVIDIA-recomposed generated pixels are copied once,
without separate HUD textures or another projection.

The candidate encodes a whole RGBA8 alpha step for additive light and rounds
ordinary/multiply attenuation upward. It compensates UI RGB against clamped
native color, preserving the full/UI/HUDless identity and neutral RGBA0.
Additive coverage carries at most one byte of world per channel, instead of the
complete opaque world patch. Ordinary opacity changes by at most one byte. This
is an input-contract correction; the numeric thin-HUD comparison does not
establish a headset improvement.

Across 5,593 FPS-bearing submissions, the quad's placement-change count is
zero. Changing raster width moves the fixed-center readout's leading edge: 1152
to 1300 pixels shifts it by 40.254 mm. This explains one text-layout defect,
not the advertisement. The sampled camera families consume b0 clip constants,
while the diagnostic captured b1; no effective HUD-camera mismatch has been
proved. The on-foot world-screen route is inactive in this flight.

The measured compact readout layout correction is retained. Automatic eye-run
requests are removed; optional input 19 remains available through the normal
manual capture. No diagnostic key or menu setting changes. GPU-determined
hardware multiplier limits and Reflex integration are retained. Menu choices
are temporarily capped at the verified 2x/3x modes; Auto stays within that
range. These modes qualify every generated phase in both eyes, then reset and
seed native history before publication. Higher multipliers explicitly entered
in the config are honored within the driver's limits, with UI Recomposition but
without the optional image-quality qualification. Their status is logged
internally, without an extra UI warning. This exception is explicitly requested
by the user. No saved setting is clamped or rewritten.

NVIDIA UI Recomposition is explicitly authorized by the user. Its synthetic
qualification does not establish that the game's HUD was excluded from the
world input or that the affected element reached the UI input.

Earlier flights fixed doubled world backing and HUD ghosting but did not solve
head-turn instability. Their desktop assertions did not establish headset
stability. A separate 6x late-delivery issue remains; see Remaining delivery
issue and Offline NVIDIA geometry check below. See Evidence for the failed
projection path and unresolved camera attribution.

## Evidence and ruled-out causes

- Source proof, December 6: `uiLayerLiveFor` enables the layer for every
  positive quality target, including 100%; `uiLayerFamilyEnabled` and
  `uiLayerFamilyTakesHdr` include both ship and on-foot HUD families.
  `uiLayerFgSource` exports that same completed layer, with matching eye,
  sequence, dimensions and HDR tonemap completion. The NGX adapter supplies it
  as `pUI`, supplies the immutable world as `pHudless`, and requests UI
  Recomposition at feature creation. No cockpit-only classifier is added.
- Documented input violation: additive ONE/ONE and SRC_ALPHA/ONE blends retain
  transmittance 1 while adding RGB. Old shader mode 3 therefore exports visible
  UI RGB with alpha 0. The pinned [Streamline v2.14.16 guide, section
  5.1](https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.16/docs/ProgrammingGuideDLSS_G.md#51-required-and-optional-resources)
  requires nonzero alpha at UI pixels, neutral RGBA elsewhere, and the stated
  full/UI/HUDless blend identity. This is a proved contract violation, not a
  proved cause of headset ghosting.
- Candidate encoding: with native world `F`, additive/over layer `L`, stored
  transmittance `T` and RGB multiply `M`, native color is `C = clamp(L +
  F*T*M)`. At non-neutral pixels, use `A = max(1, ceil(255*(1-T*min(M))))/255`
  and `UI.rgb = C-F*(1-A)`. This chooses scalar attenuation at least as strong
  as every multiply channel, leaving nonnegative UI RGB. It also compensates
  alpha quantization and native saturation. Neutral pixels export RGBA0. The
  private output and published native frame remain RGBA8; the immutable HUDless
  world is unchanged.
- Colored multiply limitation: its scalar-alpha representation can carry
  substantial world color in the less-attenuated channels. The one-byte world
  contribution bound applies only to additive light. Matching native blend
  arithmetic does not prove the multiply representation is harmless in motion.
- A preparation-only 150% regression places filtered opacity at 4/9 and 5/9 of
  one RGBA8 step. The initial opaque-only-when-rounded-zero candidate still
  exported alpha 0 for the 5/9 case and fails at check 3,110,131. Explicit
  whole-step coverage passes both cases, ordinary-opacity preservation,
  saturation, bilateral empty peers and active colored multiply. Existing
  lease, producer fence, consumer retirement and publication tests are
  retained.
- Focused native validation of the final candidate passes 3,264,652 production
  output-shader pixel and lifetime checks, including 100%/150%, supersampled
  colored multiply, additive alpha exactly one byte and the unclamped NVIDIA
  blend identity within one byte. NGX admission is synthetic in this rig; it
  performs no vendor evaluation or OpenXR presentation. The prepared Python
  packages match pinned NumPy 2.5.5, Pillow 13.0.0 and Capstone 5.0.9 metadata;
  all their hashed installed RECORD entries verify.
- Ruled out as causal proof: a channel-separated, additive moving-bar fixture
  passes both zero-alpha and opaque-native-coverage encodings on real NVIDIA at
  2x/3x. Full/HUDless inputs are identical; 460,800 CPU blend equations and 90
  reference/negative-control cases pass. Ordinary FG without auxiliary UI
  inputs also passes 2x and misses one HUD edge at 3x. A passing broad-bar test
  alone cannot prove UI Recomposition repaired additive UI.
- Thin-HUD rotation reproduction: independent projected polygons and physical
  rays agree exactly, while endpoint copies and crossfades fail fixed bounds.
  All tested 2x yaw phases pass; three of four 3x yaw phases fail those bounds
  with both zero-alpha and opaque coverage. Translation fails in both modes at
  both multipliers. Weighted-centroid errors include uneven stroke loss; these
  numbers do not establish moved geometry or a doubled game HUD.
- Minimal additive coverage comparison: both 2x yaw phases pass; only one of
  four 3x yaw phases passes, and translation still fails. These match the
  zero-alpha and opaque-coverage pass counts; metric changes are small and
  mixed. CPU identity error stays below half a byte and the additive world
  contribution is at most one byte. No quality or headset-fix claim follows.
- The NGX ticket's `uiRecomposed` field records the requested configuration and
  successful evaluation. It is not a driver-mode query; NVIDIA's pinned header
  permits a user override. No driver settings have been changed.
- Failed on headset: `57aa4974c` still ghosts game HUD elements with FG
  enabled, according to the user. The verified logs establish requested
  recomposition and active 2x generated presentation, not correct ownership of
  every HUD pixel.
- Failed on headset: the independent native-HUD projection and compact readout
  layout candidate `5deebe603`; the user reports the issue remains. The layout
  regression proves a text-width defect, not a solution to head-turn
  instability.
- Full Windows validation of the replacement passes in 180.1 seconds, including
  402 raster, 1,818 menu layout, 890 coordinator, 73,030 FG policy and 6,810
  desktop OpenXR checks. The GPU publisher passes 2,799,421 pixel and lifetime
  checks. An unchanged skin-join counter check failed once, then passed
  unchanged in isolation and in both runs of the successful full build. No test
  oracle or tolerance was weakened for that intermittent result.
- Real NVIDIA execution on the RTX 5090 qualifies 2x and 3x, including the
  headset's 3560x3560 outputs and 2314x2314 guides: two complete stereo phase
  sets pass, followed by the guarded history reset and drain. At 4x, world and
  world-through-HUD observations pass but HUD placement fails at phase 3 in
  both eyes. At 1280x720, eye 0 expects HUD left 285.5 and measures 293; eye 1
  expects 289.5 and measures 293. Opaque and neutral-UI controls retain that
  failure. The 5x/6x qualification also fails its pixel witness. This is not a
  proved vendor defect; higher modes remain an explicit config-only experiment
  rather than offered menu choices. Pixel tolerances are unchanged.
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
