# Tarou contribution compatibility probe

Run on Windows with the WebView2 runtime and a Tarou 3.7.1 unpacked directory:

```powershell
dotnet run --project tests/TarouCompatibilityProbe -- "D:\Program Files (x86)\Chrome-Extension-Tarou"
```

The probe copies the extension into a unique temporary folder and uses a fresh browser profile.
It does not load real game content or use account cookies. A virtual game host serves the local
fixture, which connects to a loopback WebSocket server. The server sends an MVP contribution
snapshot. The production CDP receiver filters the message and forwards it to the real Tarou
background handler through the extension page. Success requires both an acknowledged message
and the expected contribution value in Tarou's local storage.

The probe also records debugger targets and extension contexts. WebView2 pages already report
`attached: true` before the extension attaches its debugger. Tarou's `/socket/uri/raid` handler
uses `tabId === activeTab && attached` as a reason to skip attaching and enabling Network.
This conflates the host's CDP session with the extension's own subscription, losing the
`Network.webSocketFrameReceived` events used by `mvpUpdate` and `memberJoin.mvpList`.

The app installs an inert runtime message listener into Tarou's background script, saving
`background.js.grancypher-backup` beforehand. Keeping the original extension path preserves its
ID and storage. The original Chrome debugger path is unchanged. Only contribution snapshots
are forwarded by the host; chat and other additive events are not forwarded twice.

The integration probe verifies the data chain, not a real account's battle or visual layout.
The temporary extension and test profile remain under the temporary folder for diagnosis.
