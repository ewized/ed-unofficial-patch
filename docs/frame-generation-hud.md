# Native HUD composition for NVIDIA frame generation

## Status

Before this change, baseline `294c8525c` resolved the reported head-shake
dropout, according to the user, but game HUD blur remains. The earlier separate
HUD projection also failed the headset test because elements moved relative to
the scene. Neither approach is established as a complete fix.

The current local implementation registers the production geometry callback by
default. It verifies original bound constant-buffer ranges, current projection,
original draw arguments and input-layout evidence. On-foot pool draws
additionally require current HRC placement tickets for the actual instance
records. Coherent CPU mirrors avoid GPU reads when current bytes are known;
unknown bytes use the ordered GPU fallback. Actual world-draw camera captures
now join the same source pair; a matching FOV alone cannot qualify a different
camera. The original depth coefficient rejects image-equivalent clip scaling
while permitting model scaling.

Build `11298b526` retargeted the native path to 337337 and passed 221
scheduled Windows test jobs. The cockpit run requested 2x and presented
zero generated frames. The renderer rejected a world candidate's projection
and later could not join a world-camera pair for the normal-space dust draw.
December 11 diagnostics show that CB1's separate view rows can lag the
shader-bound projection. The candidate reconstructs the camera from that
projection and its bound origin. Headset validation remains pending.

HUD Panels at 100% and above selects the native route for 2x/3x: interpolate
the world alone, then compose supported native HUD geometry at the generated
phase's pose. HUD Panels Off retains the existing behavior; forced extraction
while Off was canceled. Any unsupported taken material or spatial path, missing
placement ticket, or inconsistent source evidence refuses the whole source. No
all-UI coverage claim follows from the supported shader pairs.

The `dca4111b2` cockpit capture proves that the first-world-draw latch selects
camera rows different from the HUD's, with identical selected rows for both
eyes. Build `ecd984351` checks the advertised eye projection and retries later
draws without replacing legacy provenance, but still generates no frames.
Read-only inspection of its exact loaded code and camera state found both
eyes' current and previous native samples invalid, with completed capture
attempts. Bounded rejection diagnostics now record the already-read matrices
and expected frustum. A888 still needs its own proven camera basis.

The separate world-quality fixture passes 2x but fails 3x: two one-pixel
texture registration cases and one anchor at 451 pixels outside the unchanged
expected 454.666667 +/-3.166667 interval. The same inputs and raw NGX outputs
reproduce on the merged baseline before HUD composition. Across 537,062,549
uncovered published pixels, publication changes no RGBA byte. This localizes
the residual to the existing world-generation path without establishing a
vendor root cause or qualifying the failed 3x fixture. No oracle or tolerance
is relaxed.

The canonical key is now `fix.nvidia_frame_generation`, with no old-key alias.
Development configs using the old key need the same rename, preserving its
value and all other settings. The earlier history, head-motion and
color-filtering corrections remain. GPU-dependent limits, Auto thresholds and
explicit higher config multipliers are retained; the new native HUD route is
limited to 2x/3x. No screenshot is used as proof.

## Evidence and ruled-out causes

- December 11, 337337, `b457ef2c4`: the installed 2x cockpit run reports GPU
  maximum 6, `source_pairs=0`, `generated_pairs=0` and UI refusal 7. Both eyes'
  world candidate matrices have shader-bound lenses within 1.7e-7 of the
  advertised frusta and their clip columns reconstruct orthonormal cameras.
  The bound rebase values place the two eyes about 6.4 cm apart. At sample 11,
  CB1's view rows point far from that projection, so the old decoder refuses
  before publishing a world-camera pair; the normal-space dust then refuses
  with `geometry=world_camera_pair`. Ruled out: GPU limit, Auto threshold, a
  stale DLL, and missing guide capture. A regression using those exact matrix
  values fails the old native HUD rig. The replacement decodes the shader's
  clip columns and retains the origin from the same bound snapshot; live
  activation and HUD placement still require a headset run.

- Desktop submit checks covered two ways provider history could change while
  an imported image was being submitted. A cut inside the status getter could
  mix the old READY state with a new history. A cut from synchronous end-frame
  tracing could also follow the last check and precede the runtime call. The
  getter now snapshots admission fields under the same lock as the history cut.
  It rechecks the first batch's expiry after acquiring the queue.
  The owner checks that snapshot at dispatch, then traces the sanitized call
  after it returns. Refusal leaves the slot available for the existing native
  recovery. The provider lock is released before the runtime call. Prepared
  frame timing measures dispatch itself.
- WARP reproduced a game predicate suppressing geometry and tonemap draws
  while both generated HUD paths counted those draws. The generated paths now
  decline before issuing the draw and preserve the game's pending native tone
  and pipeline bindings. Indexed triangle-strip validation now skips the
  restart marker before applying the base vertex. The re-issued draw keeps
  the original index buffer and draw arguments.
- Both target-hologram materials previously refused phase replay at their
  immediate constant buffer declaration. Replay now recognizes the exact
  vertex and pixel shader pairs, preserves their relative palette lookup,
  and uses the original source-B depth lookup. The Sobel radius keeps the
  game's scene constant and scales with the phase layer's raster density.
  WARP compares the original and replayed shaders at matching poses for
  every 2x/3x phase, using translated cameras and fixed source-B material
  inputs. It checks RGBA at common pixel centers, depth coverage, directional
  normal shading, and eight-tap relief. At triple raster density, the
  uncorrected control produces one third of native relief alpha. The
  correction restores the expected alpha within 0.002 in the fixture.

- Desktop regressions from the December 10 follow-up cover a coverage-only cut
  during native second-eye completion, hard and pending OpenXR loss, and
  D3D12 NGX capability queries overlapping frame evaluation. Failed publication
  and enqueue retire the producer's unpublished work, and refusing a phase
  tonemap preserves the game's bound output-merger UAV. A concurrent settings
  change rejects an incomplete provider status snapshot. Auto keeps its
  saved selection on ordinary session restart, includes GPU query delay in
  sample age, and starts a new streak after invalid timing or an observation
  gap longer than 1.5 seconds.
  The panel diagnostic now accepts fresh occupied status without `LoadGame`
  and preserves the panel's replay refusal. Effective world origin, stereo
  camera matching, and the additional material paths still need game evidence.

- December 10, 337337, `11298b526`: SteamVR/OpenXR on Bigscreen Beyond at
  90 Hz, with 3560 × 3560 output per eye, DLSS, HUD Panels at 150%, and 2x
  selected. Standalone NGX moving-edge fixtures passed at 2x and 3x at that
  resolution. The game reported 2,638 refused source pairs and zero
  generated presentations. The draw-time projection rejection and the
  later missing camera pair leave the world camera basis unresolved. No
  `LoadGame` marker was present in that capture, so the detailed world probe
  discarded its already-read snapshot. A live seated or on-foot status
  update can now admit a bounded diagnostic in that case. A missing pair
  records the requested sequences and skips projection and input readbacks.
  A one-time line identifies an unconfirmed session without spending the
  matrix sample quota. The desktop rigs verify that staging faults restore
  both draw-hook flags and that a missing camera pair issues no projection
  readback. The OpenXR owner rechecks the producer epoch just before submit,
  including when it repeats a retained imported endpoint. Frame-generation
  pacing starts only after both native seed images are available.

- December 8 `ecd984351` cockpit test: requested 2x, active 0, and no source
  or generated pairs. The HUD refusal is `world_camera_pair`. Read-only
  process inspection matched the loaded function bytes to the exact DLL and
  derived state addresses from that build's COFF relocations. Current and
  previous samples are invalid for both eyes; stable completed attempts at
  frame 26449, sequence 24365 have `attempted=true`. Ruled out: a delay joining
  two accepted samples. The current CPU shadow is invalid, so its remaining
  storage bytes were not used as camera evidence. The once-per-reason
  `scene_projection` line cannot identify every later rejection.
- The original EB5234 world VS reads CB1[270..273] for projection and
  subtracts CB1[275] from its world position. It never reads CB1[233..235].
  The E904 dust VS instead projects its expanded position with CB0[4..7].
  Ruled out: treating row 233 as universally authoritative merely because
  the world shader binds the same constant-buffer object. Actual rejected
  matrices and each shader's coordinate convention must establish a camera
  before changing the current qualification checks.
- December 8 `dca4111b2` cockpit capture: all 12 selected world cameras equal
  the opposite eye's selected camera exactly. Their rotation differs from the
  directly read HUD camera by 0.05 to 179.23 degrees; several consecutive world
  samples differ by 90, 120 or 180 degrees. All share the same CB1 object and
  full binding range, so object identity alone does not establish camera
  identity. The first-world-draw capture only checked finite camera rows and
  stopped after the first draw, before checking the projection. The candidate
  reuses the existing projection decoder and advertised frustum/jitter, and
  leaves downstream camera equality and source-reference checks in place.
  The CPU-shadow-versus-GPU interpretation remains separately unproved.
- The same capture supplied A888/9107, not the earlier A888/015E pair. All
  12 A888 samples use CB0 spatial terms equal to the transposed CB1 clip terms;
  CB0 X/Y/W translation is within 8e-9 of zero while CB1[233..235] remains
  constant and the shader-used projection changes. Its view-row forward axis
  is 116.69 to 132.28 degrees from the shader-used clip-W direction. Ruled out:
  treating those view rows as A888's projection camera. The original shader
  subtracts CB1[275], so zero clip translation places the projection centre at
  that subtracted origin for these samples; this does not prove its relation
  to the runtime reference space or another A888 material. The captured
  A888/9107 pair passes patching, WARP shader creation and 2,425 controlled
  material comparisons at 2x/3x, with maximum RGBA error 1.83e-7. The absent
  015E bytecode and native camera join remain unqualified.
- December 8 live `1361aef34`, graphics log `edvr_gfx_20261208_120232.log`:
  at 12:05:44 the E904/0950 normal-space dust draw gets reason 16,
  `geometry=bound_camera_differs`, after passing the original read-only
  stencil contract. At 20:05:45 UTC the matching runtime reports requested 2x,
  active 0, source pairs 0, generated pairs 0, menu 0 and scene ready 1. The
  scalar comparison does not establish which camera is wrong; the diagnostic
  records both copied row sets and their buffer, range, sequence and draw
  identities before selecting a correction. The stencil gate is ruled out
  for this observed refusal.
- December 8 panel follow-up: the same `5d9c89406` flight refuses
  `A888D51024D9798E/015EF9349EC097E8` at 11:37:58 and 11:38:00, six indices
  and one instance, reason 3. The exact-pair admission regression fails three
  checks before adding the route. A provisional route passes the synthetic
  phase pixels but incorrectly accepts missing rebase data and independently
  rotated or translated CB0 cameras: 12 negative assertions fail. That route
  is not enabled. The original VS subtracts CB1[275] before CB0[4..7] DP4s;
  neither these instructions nor a matching lens establishes CB0's relation
  to the CB1[233..235] camera. CB1[241] is an additional historical world-position
  candidate. The next diagnostic collects all five ranges from one original
  binding snapshot, up to 12 samples two seconds apart after a current-process
  LoadGame, plus the original VS/PS bytes through the existing exclusive dump
  writer. No screenshot or guessed camera transform is used as proof.
- December 8 exact cockpit state: build `5d9c89406`, normal-space dust
  `E904D334BC8B11EA/095030F27D2C362A`, triangle list, one sample, no GS/HS/DS,
  solid fill, depth clip on, no bias or line flags. Depth is read-only
  GREATER_EQUAL; both stencil faces use EQUAL/KEEP with read mask `0x80`,
  reference `0`, and write mask `0`. This identifies stencil rejection as the
  failing predicate, not merely the presence of a stencil-capable texture. The
  candidate snapshots both planes before native writeback, preserves the masked
  comparison at the original source pixel and retains refusals for unsupported
  stencil writes or comparisons. All 17 original game shader pairs patch and
  create on WARP with the stencil variant. The integrated stencil fixture
  passes 387,205 checks in the narrowed D32/D32S8 scope, including alternating
  stencil-on/off cache variants and explicit D24 refusals. The old rejection
  fails the positive cases. Full native validation passes 307 named checks in
  199.3 seconds with unchanged before/after fingerprint
  `ccded0f9f5867661bbc5067cf1500c00c8981cad7f31bb41163a9f5e2800705d`.
- The stencil fix admits only the existing D32 path and D32/S8. D24 remains
  refused: its incoming depth must be rounded to buffer precision before
  comparison, while the current shader compares floating-point values. Passing
  separated-depth fixtures did not cover that boundary. This follows [Direct3D
  depth
  comparison](https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm),
  and avoids claiming support beyond the observed cockpit format.
- December 8 refusal diagnostics: the unchanged admission path now records the
  original shader pair, draw family, pipeline state and geometry stage at the
  existing two-second log limit. Full native validation passes 307 named checks
  in 220.7 seconds, including the unchanged 1,036,256 HUD checks and expected
  5,288-failure depth-order control. This diagnoses the live blocker; it does
  not establish a functional fix.
- December 8 live failure on `9b08eaca2`: both DLL version records match, the
  active key is `fix.nvidia_frame_generation = 2x`, and the coordinator reports
  `requested=2 auto=0`. At 11:20:29, `capture_sources=5439`,
  `guide_captures=2620`, but `source_pairs=0` and `generated_pairs=0`. UI
  capture failure 7 follows the native HUD's unsupported-route/state refusals.
  The GPU capability query reports maximum multiplier 6. Ruled out: stale
  binaries, an ignored config key, Auto thresholds and missing 2x GPU
  capability. The grouped refusal message cannot identify the offending shader
  or individual raster/depth/stencil predicate; these remain open.
- December 8 full native validation: absolute `build.bat --wait-lock` passes
  307 named checks in 256.0 seconds with matching before/after fingerprint
  `d6b08bb1b619308feeb48ff57675ece4719a1f550d7eac1938cd57c9f6e4d1bc`. The HUD
  module passes 1,036,256 checks and its intentional wrong-order control fails
  5,288 checks. The unit-position-W fixture passes 126 checks, including
  882-vertex draws; its weakened control fails five. Optional FSR3/FSR4 SDKs,
  archived builds 332841/334473, debug-layer linkage and the symlink-privilege
  fixture are skipped for unavailable dependencies or host capabilities. The
  separate baseline 3x world-quality failure remains.
- December 8 admission review: the old callback accepted a 100x homogeneous
  clip scale at both 2x and 3x. Requiring the original matrix depth coefficient
  rejects it while preserving uniform model scaling. The connected module
  passes 1,036,227 checks, including the rotated-camera negative and 146 camera
  checks. The old camera proof fails its dedicated negative control. Camera
  capture reuses the temporal owner's first recognized world draw and does not
  enable anti-aliasing. An unknown change in body/reference motion refuses the
  source rather than inventing a camera transform.
- December 8 production callback: `ui_layer.cpp` now registers
  `nativeHudLiveGeometry` as the default geometry provider. It checks the exact
  original CB ranges, measured scene/draw projection, current source pair,
  instance inputs and current HRC placement ticket where required.
  `native_hud_constants.h` uses one locked multi-range copy of known original
  bytes, with ordered GPU capture on a miss; it does not activate flat
  rendering. The `hud-live-52a47a38e7/focused.log` run passes 1,036,073 checks
  with zero failures, including 216,820 live-callback checks on synthetic
  original GPU inputs, 177 draw-provenance checks and 141 constant-mirror
  checks. Moving replay after depth writeback still fails 5,288 checks. This
  exercises the production callback and replay path, not every live game
  material or spatial route. Subsequent owner-lifecycle corrections and the
  complete candidate pass the full build recorded above.
- December 8 raw shader admission: `hud-all-raw-72d7cba9/green-all.log` records
  successful patching and WARP VS/PS creation for all 17 actual game pairs,
  with `RAW_PAIR_FAILURES=0`. The F8D8 icon and B932 radar SINCOS paths are
  pinned to their known recipes. VR VS/PS creation now uses the existing
  original-bytecode cache even with FG initially Off, within its unchanged
  2,048-blob and 16 MiB limits; this enables later lookup without shader dumps.
  This establishes raw-bytecode admission and shader creation; it does not
  prove complete in-game pixel coverage or clear the independent 3x
  world-quality failure.
- The HeadLocked arithmetic fixture passes 2,036,921 checks with maximum error
  0.00208 pixels. Head attachment now has its own generated-phase transform
  that preserves its temporal policy relative to the head. These arithmetic
  checks do not substitute for a current per-draw HRC ticket or complete live
  coverage.
- Earlier backend-only validation: the real D3D12 publisher passes 3,643,445
  checks with synthetic backend input, and interop passes 4,714. A separate
  real NVIDIA run passes native HUD composition at 2x/3x over 1,307,443,200
  channel comparisons, with maximum RGB error one byte. Those inputs use
  analytically generated phase HUD planes; they do not establish complete
  actual game shader, depth or draw coverage.
- December 7 native composition: the new projection arithmetic uses the same
  per-eye SLERP, position interpolation and FOV-angle interpolation as the
  publisher. Game head/eye transforms are kept distinct from physical XR poses.
  A constant seated/natural reference transform is permitted; absolute pose
  equality was wrong. The historical comparison fails 1,922 assertions in the
  gated geometry fixture; the correction passes 793,194. An independent review
  also passes 19,728 cases using the runtime's geometry and seated-space
  helpers.
- The earlier source-pair bridge passes 906 CPU assertions, with negative
  controls for translated views and stale temporal generations. Together with
  the 793,194-assertion geometry fixture and its maximum projection error of
  0.001201 pixels at 3560 pixels, this establishes metadata and projection
  arithmetic, not live game draw coverage.
- The UI-module fixture issues the actual production replay bracket on WARP
  with overlapping premultiplied, additive and colored-multiply draws, HDR
  tone, source-B screen reads and read/write D32 depth. Source depth must be
  sampled before native depth writeback; the opposite order fails 5,288 pixel
  checks. Synthetic geometry evidence and shader programs delimit this result;
  it is not a claim about complete live shader coverage.
- Existing structured draw snapshots contain 1,203 flight-HUD draws and 1,710
  cockpit-panel draws. Their eye identifiers are unknown and their render-frame
  and pose/source stamps are zero. They cannot establish the current draw's
  projection or attachment. Near-unit projection rows alone also cannot supply
  that proof. Raw game shaders establish denominator paths, not the identity or
  content of a currently bound constant-buffer range.
- The on-foot placement owner conditionally composes a head transform, with
  smoothing and optional shifts. Current HRC instance, applied transform,
  source sequence and submitted pool record must be joined to the exact draw,
  including its start-instance argument. A shader-family label or the saved
  head-follow setting is insufficient. The current production callback checks
  that placement ticket for the bound pool and actual record index; unknown
  attachment refuses the whole source. Owner-lifecycle validation remains
  pending.
- The existing UI layer also takes orbit lines, dust and weapons effects.
  Omitting those from phase planes would omit visible scene content because the
  captured world does not contain it. Those effects require their own proven
  phase geometry or an explicitly complete separation into the world input. The
  route refuses the whole source when a taken draw lacks that proof or
  separation. The supported pairs do not establish coverage of every effect.
- The earlier ordinary HUD parser regression established balanced VS/PS
  material loops and restricted relative constant-buffer reads. All 11
  then-tested raw game shader combinations patched and passed WARP shader
  creation. The shared operand parser retains its strict default; the HUD path
  explicitly opts into a direct TEMP component as the second CB index. Unsafe
  nested indices and dynamic ports still refuse. The skin-clone regression
  passes 256 checks; the integrated UI FG rig passes 384 CPU and 783,582 WARP
  checks. These results establish shader admission and synthetic material
  execution, not live geometry ownership.
- Native replay passes the original draw arguments to its geometry provider.
  Matching shaders and buffers cannot identify an instanced object without its
  start-instance offset. The gated module checks that provenance and rejects
  invalid arguments before calling the provider. Source-pair comparison also
  ignores structure tail padding while comparing every declared temporal field;
  the old padding comparison fails its positive control.
- Manual ordinary-HUD capture now runs after owner stamps are collected. The
  existing format records available frame/eye/join fields for ship and on-foot
  HUD families and preserves unknown values. Because ordinary records do not
  serialize CB binding ranges, nonzero or insufficient ranges refuse before
  copying. The earlier short-range case fails on the old code. The complete
  snapshot fixture and ten Windows Python checks pass with the prepared pinned
  dependencies. No new trigger, automatic capture or setting is introduced.
- December 7 native pipeline validation runs the absolute `build.bat` entry
  with `--wait-lock` and passes in 170.2 seconds. The full-pass receipt and
  both source snapshots share fingerprint
  `f521955135734bb24437f3f85c332fa60ddbb2aa4f014f222fa918cf149ba4d7`. FSR3/FSR4
  SDK cases, archived game builds 332841/334473, debug-layer linkage and the
  symlink-privilege case remain skipped for unavailable dependencies or host
  capabilities. This validates the pipeline, not live HUD admission.
- Static executable inspection establishes the HRC instance's synchronous
  append, payload-preserving full-node merges, partial-node relocation, masked
  span trimming and the source-to-slot mapping at the existing pool copier.
  `object_record_writer_probe.cpp`, `kinematic_eval_hook.cpp` and
  `engine_velocity_primary_copy.h` own those boundaries. The queued span's
  scheduler lifetime and its complete draw ticket were not proved by that
  inspection alone; an address observed after a copy cannot establish the
  earlier queued identity. The current callback additionally requires the
  propagated placement ticket, with owner-lifecycle correction still pending.
- Projection equality cannot distinguish a body-fixed panel from a panel that
  follows the head when both occupy the same position at source B. Replaying
  realized B geometry as fixed points is a different temporal policy from
  preserving head attachment at generated phases. The latter still requires
  actual placement evidence; no saved setting or family hash substitutes for
  it. The production provider is now registered and checks placement evidence
  in addition to projection; missing or inconsistent evidence refuses the
  source.
- Earlier full native validation of the head-motion and color-filtering
  corrections passed all 302 named checks in 302.6 seconds, including the gated
  HUD WARP regression and temporal arithmetic. Optional FSR3/FSR4 SDK cases,
  archived game builds 332841/334473, D3D debug-layer linkage and the
  symlink-privilege fixture are skipped for the same unavailable
  dependencies/host capabilities as the baseline. The settings audit and full
  check/skip names are retained with the local install record. No screenshots
  or new vendor-interpolation quality claim are used as proof.
- The 3-degree limit is ED-UP's camera-selection/ownership heuristic,
  documented in `temporal_math.h` with its stale/parked-camera history. It is
  not a numeric requirement found in NVIDIA's pinned [DLSS-G integration
  guide](https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.16/docs/ProgrammingGuideDLSS_G.md).
  The candidate corrects which motions and bases are compared; it retains the
  existing limit on disagreement with measured head motion.
- December 6 head-motion proof on `982bbf473`: the complete production chooser,
  extracted unchanged into a native MSVC CPU harness, fails 41 of 45
  assertions. The candidate passes the same 45. Fast yaw/pitch with stale,
  twin, auxiliary, and wrong-camera competitors retain the current measured
  camera. Another camera more than 3 degrees from the head remains excluded;
  missing head metadata and null deltas retain legacy behavior. Separate
  physical canted-eye poses with a 12-degree pitch produce a false 6.201-degree
  residual in the old comparison; mapping both endpoints to the actual treated
  eye reduces it to 0.000000214 degrees and all four ownership checks pass at
  the unchanged 3-degree limit. The shared arithmetic passes 563 assertions,
  including stale cameras, invalid poses, ambiguous canted switches and the
  existing parked-camera controls. This proves selection/basis defects, not the
  exact timestamp or all causes of the reported head-shake dropout. Historical
  `d07840883` geometry reports parallel eyes; the canted cases protect other
  eye geometry and do not establish that flight's cause.
- December 6 UI sampling proof on `982bbf473`: the actual production blend
  conversion and WARP shader produce RGB 50 instead of 113 at coincident opaque
  coverage and multiply edges when downsampling 5340 to 3560. The old shader
  computes `mean(T)*mean(M)` instead of `mean(T*M)`. Its 100% unsmoothed
  control and full/UI/HUDless identity pass, so identity alone cannot certify
  native color correctness. The candidate must cofilter the attenuation in
  native, in-place, HDR-alpha and NVIDIA export twins. This fixture does not
  establish the affected game's pixel ownership or eliminate NVIDIA
  interpolation error. The same full-extent witness passes after correction:
  170,963 checks, RGB 113, no differing sampled channels. The gated dense WARP
  suite covers 100/125/150%, raw/SMAA/FXAA, four native/debug twins and three
  exports; native/export identity and original error bounds remain enforced.
  Its oracle begins after the existing Layer L/T smoothing, with Mult separate.
  Equivalence to smoothing the pre-AA joint operator is unproved; the AA
  algorithms and vendor interpolation behavior are unchanged.
- Ruled out as an independent clean-input recovery deadlock: the unchanged
  coordinator passes 890 existing plus 632 added scratch checks, recovering
  within four clean sources after camera aborts, generic invalidation, split
  eye resets, sequence gaps and long door refusal. The historical 70-second
  ARMING interval also recovers without a configuration change; unknown
  coverage rises by 5,586 while refused/busy counts stay flat. Exact upstream
  UI-door admission remains unproved. Keep recovery policy unchanged on this
  negative evidence; log the actual UI refusal and per-source camera verdict
  rather than interpreting generic failure 3 as an unsupported engine.
- December 6 `d07840883` flight: SteamVR/OpenXR, 90 Hz, 1780x1780 source and
  3560x3560 output per eye. Sequence 9481 logs camera refusal `0x31`, followed
  by source refusal 5 and native fallback. Provenance lacks `g_rowsDeltaOwn`:
  the temporal ownership gate short-circuits guide construction, so the two
  zero-matrix refusal bits do not prove malformed game matrices or a wrong
  anatomical eye. The ownership alternatives are Another (camera/head delta
  disagreement above 3 degrees) and Parked; the log lacks the verdict/residual
  to distinguish them. This is not a proven angular-speed cutoff. History
  invalidation, bilateral SR HUD-history reset and native seeding precede new
  generated pairs. The exact original HUD contamination trigger is unlogged.
  The only logged Auto-off event is waiting for measurements while the overlay
  is visible. A later logged user selection changes Auto to fixed 2x.
  Persistent fallback samples retain request 2x, ARMING and no ready source;
  they do not identify the producer admission blocker. Head-shake timing and
  the cause of remaining blur are not established. Keep camera safety checks
  intact; the next probe needs ownership verdict/residual and producer
  plane/admission facts from the same source.
- Native-size numeric check: 3560x3560 full/UI/HUDless inputs and 2314x2314
  world guides complete 12 yaw sources in both eyes at 2x and 3x. All six
  warmed eye/phases retain existing image-quality failures. The local stroke
  detector flags no displacement at 2x but five at 3x, with 15 and 12
  unobserved stroke observations respectively; unobserved is not passing.
  Maximum registered normal shift is 4.25 pixels at 3x. Endpoint support alone
  does not establish duplicated geometry. This is a clean synthetic input test,
  not a measurement of the affected game HUD or the history correction's
  effect. The earlier native attempts are incomplete: diagnostic hashing read
  mapped write-combined upload memory byte by byte. Hashing identical cached
  RAM bytes before copying to the upload heap fixes the harness stall. Original
  120-second case budget, 5-second backend limit, inputs and error bounds
  remain unchanged; new GPU runs complete in 42.0 and 46.2 seconds.
- December 6 installation: `d07840883` passes the owner's dry run, install and
  verify-only routes, the matching clean full-build receipt, and a
  byte/identity audit of 98 protected settings and original-runtime paths.
  Current Auto, HUD Panels 150% and sharp HUD antialiasing remain unchanged.
  Optional FSR3/FSR4 SDKs and archived builds 332841/334473 are unavailable;
  debug-layer linkage controls and the symlink-privilege fixture are skipped
  for host capability. The complete check names and skip reasons are retained
  with the installation verification record.
- Ruled out as a complete clean-input fix: in four private RTX 5090 runs,
  disabling the UI Recomposition create flag while keeping identical UI and
  HUDless inputs reduces displaced-stroke observations from 13 to 5 for the
  production minimal-alpha encoding, and from 4 to 0 for ordinary-alpha inputs.
  The SDK accepts both 2x/3x cases. Existing moving intensity bounds still
  fail; one formerly displaced minimal-alpha observation becomes unobserved,
  not a pass. Input fingerprints and all 180 fixed CPU detector controls match.
  Proper-alpha RGB differs between all three tested routes (recomposition on
  with auxiliaries, off with auxiliaries, off without auxiliaries), so the
  requested flag and auxiliary presence each affect this fixture. Neither
  effective driver override state nor game-HUD stability is established.
- Cross-frame ownership regression: installed `2bf062c49` passes its original
  138 CPU checks but fails the new fallback-then-clean-redirect assertion. A
  coordinator abort does not guarantee SR reset: the runtime invalidation path
  depends on an outstanding native credit. A completed stereo credit need not
  take it. Successful extraction on the next sequence therefore cannot certify
  the SR history has stopped containing HUD.
- Focused history correction passes 246 CPU and 1,220 WARP checks, including
  wrong-source/eye/sequence/revision/reset receipts, pending draws, failed
  acknowledgement, new contamination, activation and independent-eye recovery.
  Production UI-resolve WARP passes 47,139 checks: raw `(0,128,0)` and trained
  `(8,128,0)` retain the eight-step red residual while influence clears to 0,
  including the following dispatch with that released influence. Supplying
  clean trained color produces no residual. The 12/255 tolerance and shader are
  unchanged; generated bytecode matches fresh production compilation. This is
  an executed admission-risk witness, not a run of NVIDIA SR or proof that the
  affected game pixels contain the supplied residual.
- The complete production UI-module bridge also passes on WARP: 250 checks,
  including 20 added exact-source/owner/receipt checks with DrawJitter disabled
  as it is inside native treat. Both eyes recover independently, once, only
  after a matching reset acknowledgement. The full-build link failure from the
  rig's missing frame-sequence stub is corrected in that rig; production DLL
  compilation had already succeeded. Existing rendering assertions remain.
- Ruled out as a quality fix: NVIDIA's preferred R8 UIAlpha route produces
  byte-identical red output to RGBA UI for all 18 tested eye/phases at 2x/3x
  (7,372,800 samples), with identical per-stroke measurements and matching
  full/HUDless/alpha/depth/motion inputs. Both routes are accepted by the SDK.
  Clean synthetic yaw still has localized normal offsets up to 3.25 pixels at
  2x and 2.25 at 3x. These are local stroke-support observations, not global
  intensity centroids or proof of the affected game's cause. No SDK input route
  change is adopted from this comparison.
- The candidate retains per-eye contamination revisions until the matching
  submitted source successfully evaluates NVIDIA SR with reset enabled. A
  failed evaluation, new recognized scene write, wrong eye/sequence or stale
  revision cannot clear it. The query is independent of FG capture admission to
  avoid recovery deadlock. It uses the existing lock-free native frame
  sequence: `nativeTemporalDrawJitter` deliberately refuses calls inside SR's
  held native-temporal treat scope. With FG manually Off, no extra SR reset is
  requested; switching extraction back on marks earlier history untrusted.
- Ruled out as a guide-unit/matrix-contract mismatch: the pinned [direct NGX FG
  guide](https://raw.githubusercontent.com/NVIDIA/DLSS/374959484e79a640feaba44c93ac8cfb0a03f5b5/doc/DLSS-FG%20Programming%20Guide.pdf),
  printed pages 19 and 21, specifies current-to-previous displacement in guide
  pixels, unity scale for those units, and row-major post-multiplication camera
  matrices. The current producer and physical fixture use those conventions.
  This establishes their contract, not proprietary interpolation correctness.
- Ruled out as a general invalid-premultiplication diagnosis: RGB greater than
  alpha is permitted for additive light. Microsoft's [DXGI alpha
  contract](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/ne-dxgi1_2-dxgi_alpha_mode)
  explicitly describes this additive case. The current export's low alpha could
  still affect NVIDIA's motion inference, but the inequality alone is not
  evidence of a broken input contract or a cause of ghosting.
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
