# Offline zoom regression

Run `dotnet run --project tests/BrowserZoomProbe -c Release` on Windows.
Uses an isolated temporary WebView2 profile, about:blank fixtures, and locally
intercepted game-domain fixtures. No game account or remote game content is loaded.
Checks missing initial injection, loaded-document repair, repeated installation,
preserved zoom, navigation and document replacement. DOM WheelEvent is dispatched
only inside the fixture; no operating-system inputs or real game pages are used.
This exercises the shared production script, not manual physical-wheel routing.

Also reproduces the live game's desktop-to-touch boundary mismatch from the
reported 130% sample: root CSS zoom shows a point beyond the unzoomed container
width, but the bridge compares clientX against width times only the container's
own zoom. A native WebView2 zoom comparison checks coordinate consistency. This
models the boundary expression. The production response correction is then tested
with the bridge across 50%–250% page zoom, game Size 1/1.5/2, horizontal offsets,
Mobage/GREE containers, unrelated AMD modules and navigation (90 input positions).
Also checks global define/jQuery identity, scoped/idempotent source edits, ambiguous
revision bypass and continuation of unknown or failing responses. The response
correction uses the native Fetch protocol; no AMD globals or factories are wrapped.

Optional `--touch-module-path <locallib.js>` reads the named util/touch factory from
a locally supplied file instead of the reduced offline model. Optional
`--jquery-path <common.js>` uses the supplied jQuery section instead of the minimal
dependency harness. Supplied game files are read only, not bundled or downloaded.
Optional `--requirejs-path <require.js>` runs the supplied real AMD loader too.
The native WinUI host and operating-system input checks are in ExtensionHostProbe.
