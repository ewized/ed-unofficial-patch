# NVIDIA Reflex in native VR

## Status

Native VR Reflex supports game build 337337. The engine checks the executable
identity, hook entries, callsites and scheduler protocol before using its frame
hooks. An unrecognized build leaves Reflex unavailable. The [settings
menu](settings-menu.md#nvidia-low-latency) documents mode selection and driver
status. [PR
271](https://github.com/characterecho-sean/ed-unofficial-patch/pull/271)
records the Reflex headset validation and historical software latency measurements.

## Reflex frame timing

The native VR session calls NVIDIA's Sleep once at the guarded application
iteration boundary, before input, when Reflex is enabled. Starting native VR
with both NVIDIA low latency and frame generation Off leaves the Reflex hooks,
PCL statistics and NVAPI mode control inactive. Saving an enabled choice from
that state takes effect after restarting Elite. Native frame generation
requests at least On while preserving the saved low latency preference.

The normal update's return ends the simulation region. The retained render-job
ticket identifies the HMD pose returned to that job and its submitted eye
textures. The first tracked immediate-context command entry after pose receipt
begins the CPU render-submission region. ED-UP may subsequently suppress that
draw; this timestamp identifies CPU submission work, not the first forwarded
driver command or GPU execution. Its end waits for both the render job and the
successfully drawn eye mirror. Simulation, rendering and Present can overlap.

The optional source capability is shared by the graphics and native runtime
modules. It checks device, session, job, pose sequence and actual acceptance of
both eyes. The finished texture carries that source into the desktop mirror.
Mixed, reused, backward or unqualified sources emit no Present markers. Present
markers surround the first real DXGI call on its calling thread. Failed or
occluded Presents cannot certify completion. A successful same-source retry can
publish CPU completion without repeating those markers; its driver timing is
not paired to the retry. The game's original mirror route has no qualified
source yet.

PCL statistics are optional and start with an enabled Reflex session. Removed
PCL ping messages wait for the next actual InputManager boundary. Session
shutdown stops the SDK worker outside loader teardown, with a bounded wait;
resources remain owned if a worker has not exited. Passive message observation
does not enable keyboard suppression when `advanced.input_gate = 0`. The pinned
NVIDIA SDK license ships with binaries using its statistics header. Removed
game-window left-button presses, including double-clicks, also queue the SDK
flash marker for the next actual InputManager boundary, independently of a
flash-indicator setting.

With `advanced.app_gpu_timing = on`, the graphics log's `native_reflex_frame`
rows use QPC for the interval from the game's HMD pose receipt to desktop
Present return. This is a CPU interval. `native_reflex_latency` rows retain
NVIDIA's separate microsecond clock for simulation-to-GPU completion. Neither
is physical head-motion-to-photon latency. Detailed frame rows and driver
timing reads are off otherwise; baseline SDK markers, availability and
aggregate health remain active while Reflex is enabled. The integration follows
the [native Reflex SDK
guide](https://github.com/NVIDIA-RTX/REFLEX/blob/main/NVIDIA%20Reflex%20SDK%20Integration%20Guide.pdf)
and [NVAPI interfaces](https://docs.nvidia.com/nvapi/group__dx.html).
