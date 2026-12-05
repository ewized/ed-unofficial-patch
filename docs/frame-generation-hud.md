# Native HUD with world-only frame generation

## Status

The December 5 flight on `d9bd140c2` reproduces a capture-admission failure:
Auto selects 2x, but more than 36,000 adjacent stereo pairs are blocked, with
zero capture sources and zero generated frames. The original single-projection
HUD path requires coincident optical centers. Normal tracked head translation
does not meet that condition.

The correction negotiates an independent native HUD projection with the XR
owner. Generated world images keep their original phase poses, and native HUD
coverage keeps its original endpoint poses. Consumers using the older combined
projection retain the existing alignment restriction.

The combined source passed the full Windows build in 174.1 seconds, including
320 provider admission checks and 6,243 desktop OpenXR checks. Actual WARP
readbacks verify world pixels, native HUD pixels and transparent background
before submission, with distinct stereo poses at 2x, 5x and 6x. The separate
publisher GPU run passed 1,493,232 checks; NGX admission is synthetic in that
test, and no real headset session runs in the validation suite.

The GPU-aware multiplier change is committed separately as `17e067196`. The
local RTX 5090/NGX capability query reports a maximum of 6x. That change passed
the full Windows build and 853,685 GPU publisher checks, including 5x and 6x.
It does not resolve the HUD alignment failure by itself.

The reproduced flight used `d9bd140c2`. No game settings have been changed for
this diagnosis. An in-headset flight is still required before claiming that the
independent HUD route resolves the observed session.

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

The native HUD uses premultiplied coverage after the world layer. Both eyes,
their swapchain ownership, the reference space and the runtime's layer budget
must be valid before submission. Fade and unavailable-layer routes retain the
complete native image. A failed end-frame call is never retried with a
different list of layers.
