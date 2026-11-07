# Battle rendering investigation and fixes (2026-11-06)

The rewrite no longer polls game geometry every 500 ms. ResizeObserver and
container style/class changes schedule a single requestAnimationFrame pass.
DOM child mutations only schedule layout work when relevant containers appear
or disappear, so ordinary battle-effect nodes do not force geometry reads.
Navigation, visibility restoration, game Size changes and explicit refit remain
supported. This does not change game animation timing or disable GPU features.

Environment reports now query browser-level SystemInfo.getInfo asynchronously,
separately from the saved backend preference. Reports include GPU compositing,
Canvas, WebGL, rasterization and GL renderer. Missing information and software
renderers produce WARN, not an assumed hardware PASS. Collection failure does
not prevent report generation or block the CEF/Qt UI thread.

The existing 4 ms CEF pump remains in place because changing its thread model
would also change callback/thread ownership. Five-second aggregated diagnostics
now distinguish slow CEF calls (>16 ms) from delayed Qt dispatch (>32 ms).
These measure scheduling, not game FPS; long-standing >500 ms logs remain.

Validation:

- Qt/CEF application built successfully with the existing MinGW toolchain.
- Core harness including GPU preference persistence and switch precedence:
  259 tests pass, zero failures.
- `probe_battle_layout.py harness/out/grancypher_qt.exe`: zero geometry reads
  during 1.6 seconds of idle and 1.6 seconds of simulated battle DOM churn;
  width changes, CSS zoom, container replacement and explicit refit pass.
- `probe_resize_reload.py harness/out/grancypher_qt.exe`: ordinary resize,
  explicit reload, fit, native corners and maximize/restore pass.
- This run's actual renderer is Intel Iris Xe ANGLE D3D11, with GPU compositing,
  2D Canvas, WebGL and rasterization enabled. Earlier software-fallback records
  are historical evidence, not proof of a current failure on all machines.
- The production asynchronous collector reports PASS for Intel D3D11 and WARN
  for an explicitly GPU-disabled run (Microsoft Basic Render Driver), with
  heartbeat events continuing during both queries. Missing-port query also
  returns WARN. The layout regression passes in software mode as well.

No real-account battle FPS comparison was performed. Driver-specific failures
and reports from affected users still require their runtime GPU report and a
matched battle recording; these changes do not claim to fix every GPU driver.

The Performance / Graphics page also exposes a restart-required high-performance
GPU preference, backed by Chromium's `--force-high-performance-gpu` switch.
It is opt-in, independent of the ANGLE backend, and suppressed while hardware
acceleration is disabled. The preference survives that toggle and restart.
This requests the high-performance adapter rather than promising a particular
device on every machine; the environment report records the actual renderer.
Upstream switch: https://chromium.googlesource.com/chromium/src/+/main/gpu/config/gpu_switches.cc

The same isolated fixture with `--high-performance` changes the actual renderer
from Intel Iris Xe to NVIDIA GeForce RTX 3060 Laptop GPU (ANGLE D3D11), with
Canvas/WebGL/compositing enabled. The layout regression and asynchronous
production GPU collector pass in this configuration as well.

Follow-up: the GPU toggle has been replaced with a Rendering GPU dropdown:
automatic, high-performance preference, and enumerated DXGI hardware adapters.
Settings persist a hardware identity instead of a boot-dependent LUID; startup
resolves it to the current adapter and passes `--use-adapter-luid` to CEF.
Exact adapter selection uses D3D11 and takes priority over the old preference.
Unavailable saved devices are retained and explicitly fall back to automatic.
The setting controls CEF content; the CPU-painted Qt Widgets shell and Windows
desktop compositor do not become GPU-selected renderers through this switch.
Core settings/precedence validation: 260 tests pass.
The exact NVIDIA adapter selection was verified against runtime SystemInfo:
RTX 3060 D3D11, GPU compositing/Canvas/WebGL enabled, layout regression passing.
