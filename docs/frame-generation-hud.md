# Native HUD with world-only frame generation

## Status

The latest December 5 flight uses `b925efa28`; the native log version matches.
The user reports that the world now looks correct, but HUD elements ghost and
jump in apparent world position on generated frames. ED-UP's FPS/CPU/GPU
readout in the left eye also jumps between near and world positions. The user
explicitly limits these defects to active frame generation and generated
frames. The UI is not fixed.

Request 3 removed copied native-world background from the HUD export. Native
frames still use a complete combined projection, while generated frames use
an independent native HUD projection and a separate FPS quad. Current work
checks UI pixel ownership, source poses, disparity and overlay placement across
those routes. Neither a HUD leak into NGX nor a runtime compositor defect is
proved yet. The world-generation math stays unchanged during this diagnosis.

The candidate keeps HUD-only alpha in the same independent projection for
generated frames, native endpoints and retained repeats. This removes the
confirmed change in filtering/composition and keeps the FPS quad in the same
layer slot. Fourteen desktop OpenXR assertions fail before that correction,
including native HUD pixels/pose and FPS slot continuity, and pass afterward.
Full Windows validation passes in 206.7 seconds, including 6,452 desktop
OpenXR checks and 4,623 FG policy checks. Headset UI stability remains
unverified; installation is deferred.

NVIDIA UI Recomposition stays disabled, deferred by the user as a fallback if
the next native-HUD test fails. It would interpolate HUD and world separately.

The December 5 flight on `d9bd140c2` reproduces a capture-admission failure:
Auto selects 2x, but more than 36,000 adjacent stereo pairs are blocked, with
zero capture sources and zero generated frames. The original single-projection
HUD path requires coincident optical centers. Normal tracked head translation
does not meet that condition.

The subsequent December 5 flight on `6e214ff8c` reports worse doubled images
in both the world/cockpit and HUD. Independent HUD projection removed the
capture blocker, but did not establish acceptable presentation quality. It is
not a verified correction for the observed session.

Two separate problems need distinguishing. The HUD coverage export includes
opaque native-world pixels under translucent HUD, while the generated world
uses an earlier phase. Also, during the sampled 6x interval, generated batches
arrive behind the displayed native watermark and no new generated frames are
presented. Interpolating a physical camera pose for NGX's generated pixels is
an additional unverified assumption. Offline composition, delivery and actual
NGX geometry checks precede another headset build.

The `b925efa28` candidate negotiates HUD-only transparency, with no native-world
backing, and presents native endpoints/repeats as one complete original frame.
Colored multiply uses complete native presentation. This changes the blend
model on generated frames: native layer RGB is retained, but XR blends in
linear light rather than the game's stored color space. Translucent HUD
brightness and edge filtering can differ. The final candidate passed full
Windows validation in 174.2 seconds, including 326 provider checks and 6,377
desktop OpenXR checks. The focused publisher GPU run passed 2,721,505 checks
with synthetic NGX admission. Its world-dependent HUD regression failed on
the previous shader and passes after correction. Those checks did not establish
in-headset HUD stability. No game settings have been changed.

## Evidence and ruled-out causes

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
  flight records more than 22,000 capture sources and 1,056 cumulative generated
  presentations with translated optical centers.
- Ruled out: the sampled 6x interval demonstrates bad 6x intermediates. From
  18:14:37.719 through 18:15:07.690 UTC, `generated_presented` stays at 1,056,
  while native presentations increase by 735 and repeated presentations by
  292. Provider synthesis and consumer presentation are different evidence.
- `kUiLayerCompositeHlsl` mode 2 exports `layer.rgb + nativeWorld.rgb *
  layer.a * multiply.rgb` with alpha 1 wherever any HUD operator is present.
  The resulting independent layer contains native world, not just HUD pixels.
  This is a concrete second world contribution wherever HUD is translucent.
- The direct-NGX guide specifies previous-minus-current motion in input
  pixels with unity scale. A reciprocal-resolution scale change is not
  supported by its detailed parameter contract; see the pinned
  [NVIDIA FG guide](https://raw.githubusercontent.com/NVIDIA/DLSS/374959484e79a640feaba44c93ac8cfb0a03f5b5/doc/DLSS-FG%20Programming%20Guide.pdf).
- Ruled out in the desktop host fixture: generated frames change the FPS
  quad's pose, physical distance, VIEW space, eye visibility, crop or backing.
  Forty-two added checks pass on the unfixed source. Its layer slot changes
  because an independent HUD projection is inserted ahead of it.
- The verified `b925efa28` flight's sampled HUD window reports zero classified
  UI left in the scene, swapped eyes, smoothing faults and world-marker draws.
  This does not exclude unnamed UI shaders. The source still deliberately
  leaves some world-marker, sphere/corona and on-foot text families in the scene;
  that separate classification gap is not established as this flight's cause.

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
one minus layer transmittance. The export does not depend on native world
RGB. Request 1/2 consumers retain their original contracts, and a request-3
consumer rejects the older background-bearing flags. NGX still receives only
world images. A colored multiply cannot be encoded by scalar XR alpha, so
both eyes use the complete original native endpoint for that source while
world-only NGX history continues.

The native HUD uses premultiplied transparency after the world layer. Both eyes,
their swapchain ownership, the reference space and the runtime's layer budget
must be valid before submission. Fade and unavailable-layer routes retain the
complete native image. A failed end-frame call is never retried with a
different list of layers.

When HUD-only alpha planes are available, native endpoints and retained repeats
use the same world/HUD projections as generated frames. Native world is kept
separate so the HUD is applied exactly once. Equal world content and poses now
have equal HUD edge filtering across phases, including stereo disparity. The
older background-bearing coverage contracts keep their complete native image.
Fade, unavailable HUD, plugin ordering and colored multiply also retain complete
native presentation. These fallback routes do not claim a separate HUD plane.
The HUD layer budget stays reserved throughout negotiated FG, so a runtime
limited to two layers does not flash the optional FPS overlay on native-only
endpoints. Three-layer runtimes retain the world/HUD/FPS order.

## Remaining delivery issue

A deterministic desktop reproduction uses 6x output, native sources 20 ms
apart, and batches ready 20 ms after their B endpoint. Cold, established and
recovery schedules all advance the native watermark before the intermediates
arrive. The separate regression patch preserves the failing reproduction.
Removing native background from the HUD does not repair this delivery policy;
a bounded playback timeline is separate work, not a claimed result of the
composition candidate.

## Offline NVIDIA geometry check

An isolated RTX 5090 probe exercises the production NGX backend with three
textured depths, asymmetric stereo frusta, translation and yaw. Each 2x/6x
run produces 55 ready pairs and five suppressed history seeds. Static checks
pass, and all 180 sampled depth/eye/phase regions select zero integer shift
against intermediate-camera reference images. In the larger combined-motion
2x case, sampled RGB error is 1.99/255 against the midpoint camera and 9.49/255
against B. This argues against relabeling every generated image with B's pose.

The probe measures one final pair per case at 640x640, with 416x416 guides.
It does not establish subpixel or general projective equivalence, binocular
disparity, jittered SR behavior, full-resolution Elite inputs or headset
reprojection quality. The game's 3560x3560 world and 2314x2314 guide sizes have
the same ratio. No game attachment, XR session or settings change is involved.
