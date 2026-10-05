# UA/session probe

Run `dotnet run --project tests/UserAgentSessionProbe` on Windows with .NET 10 and WebView2. An optional unpacked Switch UA PRO 1.0.1 folder enables the reproduction:

```powershell
dotnet run --project tests/UserAgentSessionProbe -- "D:\extensions\switch-ua-pro"
```

The supplied extension is copied unchanged to a temporary directory and configured only in a new isolated profile. The test uses an actual loopback HTTP server to observe document and fetch request headers. Only a synthetic, local HttpOnly cookie is used. No real login, account profile, game page, or credentials are used. The known extension storage keys are test setup, not production compatibility code.

Checks the real extension's frame-only UA override leaves fetch requests with a different identity, while cookies survive repeated navigation. The linked production native UA service is checked for consistent document/fetch/navigator identity, an actual `window.open` handoff using `AttachPopup`, the popup's first document request and navigator identity, fetch requests, shared cookies, preserved opener, server redirects and subsequent navigation, Android mode, and a fresh default view. Before the handoff fix, the actual window.open test fails: first document, navigator and fetch revert to desktop UA despite the pre-handoff setting. Setting changes in the application require a restart; this probe does not verify the restart UI, actual WinUI split click, live Mobage authentication, cross-site cookie policy, or browser-owned FedCM request headers. A successful local test does not establish the cause of the game's B-001-90586 response.

The WebView2 NuGet package emits a WindowsBase reference warning from its unused WPF assembly in this WinForms test; the production WinUI build does not emit this warning.
