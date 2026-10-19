# Native sidebar probes

Native browser zoom is the default in v0.5.1. Run without any zoom override:
`--profile codex-extension-host-native-host-zoom-probe --native-host-zoom-probe`.
Repeat with `--restore-native-zoom` to check saved factors in a new process.
This checks real Chromium per-tab zoom, independent same-origin primary/secondary
panes, reload and cross-origin navigation, Ctrl+wheel, document replacement,
crop measurements and retained resource-cache registration, without the map patch.
`--native-zoom-probe` independently checks extension API support in a fresh WinUI
control/profile. See [trial details](../../docs/Native-Browser-Zoom-Trial.md).
For real mouse input, use the existing crop input probe
and local original engine/touch module paths; it also asserts no CSS page zoom or
map boundary interceptor is active.

Silent-debugger startup comparison: use the same isolated native-host profile.
Run normally, then with `--restore-native-zoom --silent-debugger-disabled`,
then `--restore-native-zoom`, and finally
`--restore-native-zoom --silent-debugger-enabled`. Each run checks the actual
browser command line against the saved setting without printing the raw line.
Only the selected setting is changed in restore runs; existing WebView2/cache
directories are retained. The local fixture has third-party extensions disabled,
so passing this does not exclude interactions with affected users' extensions
or persistent cache state.

Persistent cache startup regression (all requests answered locally):

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-cache-startup-on-probe --cache-startup-probe --requirejs-path <require.js> --jquery-path <common.js> --touch-module-path <locallib.js>
```

Requires locally supplied game loader/dependency files; no files are downloaded or
bundled. Reuse the same isolated profile on later invocations to test real process
restart with retained HTTP, Code Cache and host-managed resource files. Each run
checks startup, three normal-cache reloads and two reloads with native HTTP cache
disabled to force verified managed-cache hits. Use separate isolated profiles for
initial cold enabled/disabled runs, then an enabled-profile disabled run to test
cache carry-over. This fixture does not reproduce the entire live game startup.

Renderer failure diagnostics (isolated profile, intentionally crashes only its blank-page renderer):

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-renderer-failure-probe --renderer-failure-probe
```

Checks the production failure handler's reason, decimal/hex exit code, runtime,
dump directory, environment log and status without Debug mode, then explicitly
reloads to verify recovery. This tests diagnostics, not the cause of user crashes.

Keyboard shortcut focus regression (isolated profile, actual mouse and keyboard input):

```powershell
dotnet run --project tests/ExtensionHostProbe -p:Platform=x64 -- --profile codex-extension-host-keyboard-focus-probe --keyboard-focus-probe
```

Checks refresh, back and bookmark shortcuts after clicking the title/sidebar, sidebar
button focus, active secondary pane targeting, webpage input protection, single
dispatch, and button right-click menus with Mouse2 bound. Uses local web fixtures.
The probe temporarily foregrounds its window to send input.

Crop input investigation (isolated profile, real mouse clicks on a local canvas):

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-crop-input-probe --crop-input-probe
```

Uses the production WinUI MainWindow and WebView2 with 130% page zoom. Tests the
high-DPI setting on/off, game CSS zoom 1/1.5, fitted width/32 physical pixels of extra
width, and clicks at 50/75/90/98% of the canvas width. It prints the actual monitor DPI
and runtime version; it does not change Windows display settings. Optional
`--createjs-path <local createjs-shell-amd-nocache.js>` adds the locally supplied game
engine with touch enabled and checks engine click coordinates too. The fixture
uses the desktop-to-touch bridge, including its input boundary guard, rather than
calling the engine pointer handler directly. Optional `--touch-module-path <locallib.js>`
uses a locally supplied original util/touch factory instead of the reduced model.
The engine file is read only and is not bundled or downloaded. This fixture does
not reproduce the live map DOM or prove correctness at a different monitor DPI.
Input is refused when the target is covered or the left mouse button is held, and
the original cursor position is restored.

Memo regression and real WebView screenshots (isolated profile only):

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-memo-probe --memo-probe
```

Checks Markdown blocks and raw HTML escaping, MD/TXT import, source export, save failure rollback,
profile backup/restore and legacy backup preservation, live preview, formatting selection,
list visibility, minimal mode and Escape restoration, archive/restore, locking, independent pinning,
new/delete, and the final edit on close.
Light/dark/compact screenshots are saved inside the probe profile. Memo uses the checked-in Sky Journal CSS.

Solomonis and generic window API regression (requires an unpacked plugin directory):

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-solomonis-probe --solomonis-probe "D:\extensions\gbf-solomonis-helper"
```

Uses the production MainWindow, toolbar, popup service and extension loader. Covers the real menu and map, root module worker, native window/tab identities, current/last-focused windows, bounds persistence and reload, mocked MAIN fetch/XHR → isolated relay → background → rendered party UI, session storage, mocked CDN icon encoding, and guidebook temporary-window cleanup. Two independent standard extensions verify callback/Promise errors, type filters, minimize/restore, lifecycle events and disabled-extension cleanup of about:blank windows. Game and CDN responses are mocked in an isolated profile; source plugin files are preserved. See [compatibility report](../../docs/Solomonis-Extension-Compatibility.md) for scope and limits.

Run on Windows with WinUI 3 and WebView2 installed:

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-layout-probe --sidebar-layout-probe
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-icons-probe --icon-manager-probe
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-update-probe --startup-update-probe
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-dialog-bookmark-probe --browser-dialog-bookmark-probe
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-cursor-probe --custom-cursor-probe
```

Each probe requires its own `codex-extension-host-*-probe` profile and only writes that profile.
The layout probe uses real mouse input in its own foreground window. It checks all six section
orders, both dividers and the navigation minimum, navigation sorting, bookmark sorting under
layout lock, independent bookmark disabling, persistence, and the actual settings controls.
It aborts before mouse injection if another window covers the target or a button is held,
and releases the mouse and restores the cursor after each gesture.

The icon manager probe checks startup visibility, transactional save/cancel, complete hiding
from More, show all, overflow actions, and light/dark/localized/compact dialog layouts.
Both probes save screenshots into their isolated profile directories for visual review.

The startup update probe checks the About switch, no-update behavior, persistent version skipping,
newer-version reminders, acknowledgement without saving, manual updating of skipped versions,
light/dark/compact localization, dialog sequencing, and browser closure.
It also checks browser surface hiding and restoration around the reminder.
The dialog/bookmark probe checks modal surface restoration, persisted address replacement in all
four bookmark modes, preservation of bookmark metadata, active split-pane selection, folder
exclusion, and preservation of memory/disk addresses when saving fails. Synthetic native Chromium-class popups verify owner-chain filtering, temporary raising,
restoration, and cleanup. These fixtures do not perform a real account login; the account chooser
still needs confirmation against the user's login provider and installed WebView2 runtime.
The `--bookmark-text-icons-probe` checks the real bookmark manager's window ownership in normal
and always-on-top modes, one-to-four-character layouts in both themes, visible-character limits,
resizing at narrow and wide widths, reachable Save actions, maximization/restoration,
cancel/save behavior, preset and custom colors, persistence, and switching between icon modes.
Run it with its own `--profile codex-extension-host-text-icons-probe` profile.
A loopback server serves a synthetic ZIP to the real downloader. The probe verifies the
download, SHA-256 and extraction, then postpones the install confirmation; it never installs
or runs the fixture executable. Reminder screenshots remain in the isolated profile.

The Custom Cursor probe reads only the installed extension source path from the default profile,
then loads that extension into an isolated profile. It verifies root-relative manifest icons,
the actual Windows cursor bitmap, normal/hover cursor switching, hotspots, disable/restore,
generic CSS cursors, fallback images, SVG, child frames, caching and navigation reset. It restores the mouse position after its
display check and refuses to move the cursor when the fixture page is covered.
# Side panel actions

The `--code-cache-compatibility-probe` uses an isolated `--profile codex-extension-host-<name>-probe`.
The default fixture has background JS optimization off. Add `--background-js-enabled` to check the enabled state.
Background resource loading retains its runtime default and has no settings toggle.
The fixture seeds the retired resource option as false and checks that it no longer adds a disabling flag.
It checks actual WebView2 process arguments, retained resource cache registration, JavaScript/cookies/storage,
the single settings toggle, saving it, removal of the retired preference, and restart prompts.
All page responses are local fixtures.

`--floating-bookmark-corners-probe` checks actual outer-window and WinUI child
clipping for three bookmark scales, free-floating/left/right docking and
solid/Mica/acrylic materials, including runtime size and docking transitions.

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-sidepanel-probe --side-panel-probe --real-extension "C:\Users\taki\Desktop\arcarum3-ext-main\arcarum3-ext"
```

Uses an isolated profile and production toolbar dispatch/window services. Checks the independent fixture's manifest path, repeated-click reuse, tab-specific path, disabled state, callback and popup branches, then opens the real extension's panel from its action. No account game state is used. Ends the test process after closing windows to avoid the existing WinUI exit issue.

# Settings while the renderer is blocked

Run `ExtensionHostProbe.exe --profile codex-extension-host-settings-probe --settings-loading-probe`.
The probe uses the production MainWindow and Settings window with isolated storage. It occupies the fixture renderer with a script loop through CDP and verifies that script execution is blocked, then checks that Apply and Apply and close both finish, persist settings, and close the window when requested. The loop has a fixed time limit; the probe verifies that serialized browser updates apply the latest saved interaction setting after recovery. It does not reproduce the user's native crash or claim to fix it.

## Webpage scrollbars

Run `ExtensionHostProbe.exe --profile codex-extension-host-scroll-probe --page-scrollbars-probe`.
Uses the real appearance toggle and both browser panes with isolated storage. Verifies the default, settings persistence, native wheel scrolling while hidden, and reload behavior. Screenshots of a fixture with red scrollbars are decoded to check actual painting: visible by default, absent after enabling and refreshing (including during scrolling), and restored after disabling and refreshing. Images are saved under `artifacts/page-scrollbars-probe`. Production uses `Emulation.setScrollbarsHidden`, without injecting JavaScript or modifying page CSS; existing documents must be refreshed after changing the preference.

## Application runtime logging

Run `ExtensionHostProbe.exe --profile codex-extension-host-<unique>-probe --runtime-log-probe` with a fresh isolated profile. To test enabled startup, prepare that profile's settings.json with `RuntimeLogEnabled: true` and add `--logging-enabled`.
Checks the preference before AppServices.InitializeAsync, verifies constructor logging only when enabled, uses the real experimental toggle to enable and disable logging, reloads the saved settings, and checks that disabled logging leaves the existing app log unchanged even when the window closes. Uses a separate temporary cache. The existing manually enabled Debug mode is independent of the app-YYYYMMDD.log preference.
