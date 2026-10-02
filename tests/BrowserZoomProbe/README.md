# Offline zoom regression

Run `dotnet run --project tests/BrowserZoomProbe -c Release` on Windows.
Uses an isolated temporary WebView2 profile and local about:blank fixtures only.
Checks missing initial injection, loaded-document repair, repeated installation,
preserved zoom, navigation and document replacement. DOM WheelEvent is dispatched
only inside the fixture; no operating-system inputs or real game pages are used.
This exercises the shared production script, not manual physical-wheel routing.
