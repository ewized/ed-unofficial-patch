# Native HUD with world-only frame generation

## Status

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

The `6e214ff8c` source passed the full Windows build in 174.1 seconds, including
320 provider admission checks and 6,243 desktop OpenXR checks. Actual WARP
readbacks verify world pixels, native HUD pixels and transparent background
before submission, with distinct stereo poses at 2x, 5x and 6x. The separate
publisher GPU run passed 1,493,232 checks; NGX admission is synthetic in that
test, and no real headset session runs in the validation suite.

The GPU-aware multiplier change is committed separately as `17e067196`. The
local RTX 5090/NGX capability query reports a maximum of 6x. That change passed
the full Windows build and 853,685 GPU publisher checks, including 5x and 6x.
It does not resolve the HUD alignment failure by itself.

The latest reproduced flight used `6e214ff8c`; both graphics and OpenXR log
versions match. The user confirms that Off removes the doubling. A later 2x
interval records 45 generated presentations per second, so the sampled 6x
starvation does not describe every part of the flight.

The next candidate negotiates HUD-only transparency, with no native-world
backing, and presents native endpoints/repeats as one complete original frame.
Colored multiply uses complete native presentation. This changes the blend
model on generated frames: native layer RGB is retained, but XR blends in
linear light rather than the game's stored color space. Translucent HUD
brightness and edge filtering can differ. The final candidate passed full
Windows validation in 174.2 seconds, including 326 provider checks and 6,377
desktop OpenXR checks. The focused publisher GPU run passed 2,721,505 checks
with synthetic NGX admission. Its world-dependent HUD regression failed on
the previous shader and passes after correction. A new headset comparison
remains necessary; no game settings have been changed.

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

Native endpoints and repeated native frames use their original complete
projection, including the game's exact HUD blend. This preserves the Off
path's native pixels. Independent generated-frame HUD filtering can differ at
subpixel edges from filtering an already combined native image; matching the
native fallback to Off takes priority over the former uniform split topology.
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
