# Native title-bar input regression probe

This isolated WinUI window uses the production `WindowSnapController`, the same
hidden-title-bar OverlappedPresenter configuration, and 26px/19px title/button geometry.
It does not open a browser or read or write user profiles.

Run on an interactive Windows desktop:

```powershell
dotnet run --project tests/WindowSnapProbe/WindowSnapProbe.csproj -c Release -r win-x64
```

The probe takes control of the mouse for about ten seconds and places its own
window on the foreground window's virtual desktop. It checks a real
single click, a held-button drag, release followed by pointer movement, the arrow
cursor, native move-loop entry/exit, double-click maximize, and maximize-button
hit testing and activation. It also verifies continuous movement at intermediate
points and repeats rapid drag/release to detect a latched move loop.
A successful build alone cannot verify these behaviors.
FancyZones zone assignment still requires PowerToys with FancyZones enabled.
