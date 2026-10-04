# Native sidebar probes

Run on Windows with WinUI 3 and WebView2 installed:

```powershell
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-layout-probe --sidebar-layout-probe
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-icons-probe --icon-manager-probe
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-update-probe --startup-update-probe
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
A loopback server serves a synthetic ZIP to the real downloader. The probe verifies the
download, SHA-256 and extraction, then postpones the install confirmation; it never installs
or runs the fixture executable. Reminder screenshots remain in the isolated profile.
