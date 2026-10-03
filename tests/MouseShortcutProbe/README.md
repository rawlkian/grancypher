# Native mouse shortcut probe

Run `dotnet run --project tests/MouseShortcutProbe -c Release -- --thread-stall`
for the unattended UI-stall regression. It installs both production listeners and
observes native messages removed by each listener's actual message pump while
the calling UI thread does not pump messages. This injects no desktop input,
does not move or click the pointer, change focus, or access account data.

Run `dotnet run --project tests/MouseShortcutProbe -c Release` on Windows x64.
The probe briefly opens two isolated test windows and injects actual Windows mouse
input only after checking the test window is foreground. It links the production
listener and gesture service, verifies right/middle/Button 4/Button 5 recognition,
Ctrl modifiers, down/up suppression, exactly one callback per click, unbound
pass-through, foreground scoping, disposal, aliases and validation conflicts.
It also initializes a real WebView2 with a fresh temporary profile and local HTML,
verifies that bound right/Button 4/Button 5 input is captured above the browser,
and checks that only unbound clicks reach the DOM. No game/account data is loaded.
It restores the cursor position and releases Ctrl even if a test fails.

This verifies native messages rather than simulated DOM pointer events. Actual
WinUI settings recording and game actions still need a physical mouse
smoke test. Windows exposes XBUTTON1/2; additional vendor buttons must emit these
or keyboard keys through their driver.
