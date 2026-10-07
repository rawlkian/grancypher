# Extension popup regression probe

Run on Windows with .NET 10, Windows App SDK and WebView2:

```powershell
dotnet run --project tests/ExtensionPopupProbe -r win-x64
```

Links the production WinUI popup service and layout script. An unpacked fixture and browser profile are created in a unique temporary directory; game pages and account data are not used. Appearance, cache and userscript services are adapters. A 300 ms initialization delay widens the new-window race.

Also verifies Tarou windows preserve both short bounds and full work-area bounds after closing and reopening, with DPI optimization enabled and disabled.

Verifies the loading popup has zero opacity and is revealed only after initial layout, an initially empty async menu settles at its complete size, nested scrolling content updates the window even when the body remains unchanged, and both `window.open` and `chrome.tabs.create` load a dashboard while their opener closes during initialization. Four successive popup cycles must complete without a crash.
