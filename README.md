# Smooth Blood 0.7-alpha — native Windows safe preview

A Blood-first Windows overlay inspired by the open-source [Smooth](https://github.com/fursonek/smooth), pinned upstream commit `78153780636aaa78c11f034c7f5f90a358471987` (v0.4.1+). GPL-3.0-only. Not affiliated with Smooth or Microsoft.

**Preview, not a Windows shell replacement.** The Windows taskbar remains untouched and usable. The app never changes startup, registry, Explorer, system components, or other applications' settings. It requires no administrator privileges. It does not yet implement a GPU renderer: its own overlay uses GDI compositing with native software Direct2D cached material tiles, and Windows supplies DWM live previews. No claim of native GUI/FPS performance is made before a real Windows run.

## What it implements

- Blood-controlled layout, stable app hit slots, independent interruptible critically damped icon springs (28→54 logical pixels at the reference viewport), preview positioning and aspect-fit, reduced-motion mode, and app switching reducer.
- Win32 host enumerates up to eight visible, unowned, non-cloaked top-level windows, obtains native class icons (generic fallback), and displays genuine registered DWM thumbnails. Explicit click commits only after snapshot validation; focus denial and thumbnail denial are handled. No injection, taskbar hiding, global hooks, clipboard capture or telemetry.
- Native clock, battery, window list, Exit, Escape and Enter controls; idle refresh interval 1 second and active target timer 16 ms. Active motion uses an unnamed high-resolution waitable timer when supported, otherwise native WM_TIMER; idle uses the 1s timer. A monotonic QPC clock drives native motion. These are timer settings, not achieved FPS claims. No system timer-resolution change.
- v0.3-alpha adds PMv2 thread DPI context, coherent logical-to-physical window/pointer/drawing/DWM-region geometry, reflow on DPI and display changes, and a real Windows source-build workflow. v0.4-alpha adds a capped reusable GDI backbuffer, bounded font caching, stock DC brushes/pens, suppression of redundant self-resize events, and an isolated sustained native hover benchmark. v0.5-alpha redesigns the dock layout into centered content-sized island groups, reduces visual noise, adds clear running-window indicators, dark cool material-inspired styling and more deliberate live-preview hierarchy. Native GDI rounded gradient surfaces add restrained depth; these are opaque and are not true transparent blur or acrylic. v0.6-alpha reduces three separate utility controls into one shared outline capsule, improves contrast and active states, and frames the genuine native preview surface. v0.7-alpha adds native Direct2D per-primitive antialiasing (a narrow SDK C++ adapter behind a C ABI) for cached opaque capsule material tiles, keeping the GDI host and original DWM window-preview lifecycle. Eight retained 32-bit tiles are bounded to 16MiB (+one temporary miss/renderer surface), with GDI fallback on unsupported/failed rendering, including device-target failure. This does not add desktop blur or per-pixel transparent silhouette; DWM composition and GPU performance are unproven. Real window icons are queried with a bounded timeout and copied, with native class/default fallbacks. Current design uses a single overlay on the selected monitor; simultaneous multi-monitor overlays remain future work.

## Build on Windows x64

Install Visual Studio x64 C++ Desktop Build Tools, the Windows SDK, Clang/LLD 19+, and official [Blood 0.0.22](https://github.com/anomalyco/blood/releases/tag/v0.0.22). In the **x64 Native Tools Command Prompt**, launch PowerShell in this source directory and run:

```powershell
.\Build-Windows.ps1
```

The build checks the compiler version and source, links the native `SmoothBlood-preview.exe`, and prints the executable checksum. This is an **unsigned** preview, not an installer. Test first in a disposable Windows 10/11 x64 environment. Do not turn off SmartScreen or security protections. The GitHub Actions workflow is provided for repeatable native builds and synthetic acceptance; no existing personal desktop should be used for its automated screenshot harness.

## Verification

- Linux `blood check`, 17 Blood native core tests, and five deterministic host journeys cover normal, focus denial, DWM denial, both denial and render-begin denial. These journeys exercise the real Blood app logic with simulated OS results; they do not prove Windows drawing.
- Native C DPI regression checks the exact shared coordinate implementation at 96, 120, 144, 168, 192, 240, 288, 384 and 768 DPI (`cc -std=c11 -Wall -Wextra -Werror -O2 tests/dpi_math.c platform/dpi_math.c -o dpi-test`).
- The Windows source uses documented Win32 APIs through a narrow C adapter. The host may be compiled into a COFF object on Linux using compatible Windows headers; this does not prove MSVC SDK linkage or real Windows runtime behavior.
- The CI-only acceptance driver spawns a synthetic fixture, limits app discovery to that fixture PID, targets only its own HWND, checks DWM registration/update/unregister, explicitly closes the test app, and checks that the native taskbar's visibility remains unchanged. It records GDI-only owned-window screenshots, a 16-cycle real Win32 hover/leave benchmark with at least 300 active draw samples after two warmup cycles, resource allocation checks, a separate four-window synthetic screenshot comparison and actual inactive-divider click acceptance, a CI-only forced-GDI fallback run, and actual Direct2D cold-tile/warm-cache acceptance, and render-to-BitBlt CPU timings plus active completion gaps (not display frames); no physical input, composited thumbnail pixels, GPU timings, hardware FPS or multi-monitor claim. Run only in an isolated Windows CI desktop; the harness refuses ordinary local invocations.

## Source

- `src/core.blood`, `src/hover.blood`, `src/main.blood`: Blood app, motion and typed UI control.
- `platform/win32.c`: native OS/drawing host and synthetic-only QA diagnostics.
- `platform/material_d2d.cpp`: narrow Direct2D C++ SDK/COM adapter, no app or animation logic; cached surfaces are owned by the C host.
- `platform/dpi_math.c`: shared testable integer DPI transformations.
- `platform/test_host.c`: deterministic Linux-only test adapter, not a GUI.
- `tests/`: DPI regression and isolated Windows acceptance.
- `.github/workflows/ci.yml`: source-based CI; no compiler, native dependencies, binaries or user-specific files included.

## Remaining gates

Native Windows build and actual GUI acceptance, high-DPI/multi-monitor hardware, losing/recreating source windows, focus/reduced-motion/accessibility, physical input, supported GPU compositor renderer and frame-pacing measurement. No real Windows 120Hz/60Hz performance promise. Native taskbar replacement, registry settings, persistent startup and auto-install are explicitly out of scope for this safe preview.

## Attribution

Overall GPL-3.0-only, original Smooth license preserved. Critical damping spring formula adapted from Smooth's MIT/Apache-2.0 motion crate; MIT notice retained. Blood standard runtime and bundled toolchain licenses are preserved in `licenses/`; no compiler/runtime binaries or original Rust binaries are distributed in this source tree. No proprietary assets or code from Bloodforge or other third-party projects have been copied.
