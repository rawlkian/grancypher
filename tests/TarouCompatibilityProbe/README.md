# Tarou realtime compatibility and API probe

Run on Windows with the WebView2 runtime and a Tarou 3.7.1 unpacked directory:

```powershell
dotnet run --project tests/TarouCompatibilityProbe -- "D:\Program Files (x86)\Chrome-Extension-Tarou"
```

The probe copies the extension into a unique temporary folder and uses a fresh browser profile.
It does not load real game content or use account cookies. A virtual game host serves the local
fixture, which connects to a loopback WebSocket server. The server sends contribution, Boss HP,
status, special gauge and battle-finish snapshots without player input. The production CDP receiver filters the messages and forwards them to the real Tarou
background handler through the extension page. Success requires both an acknowledged message
and the expected state changes in Tarou's local storage. Registering the receiver twice must not
duplicate forwarding. Malformed packets and append-only events are also checked.

After the idle tests, a synthetic right-click verifies that the host removes Tarou's
side-panel and window-panel menu entries. The probe records actual tabs,
debugger targets, contexts, script injection, notification permission and window information.
Namespace existence and `sidePanel.setOptions` success do not prove full native UI support.

The probe also records debugger targets and extension contexts. WebView2 pages already report
`attached: true` before the extension attaches its debugger. Tarou's `/socket/uri/raid` handler
uses `tabId === activeTab && attached` as a reason to skip attaching and enabling Network.
This conflates the host's CDP session with the extension's own subscription, losing the
`Network.webSocketFrameReceived` events used by `mvpUpdate` and `memberJoin.mvpList`.

The app installs an inert runtime message listener into Tarou's background script, saving
`background.js.grancypher-backup` beforehand. Keeping the original extension path preserves its
ID and storage. The v3 adapter detects WebView2 in the game tab's main world and avoids native
extension debugger attach/Network.enable there, independently of the silent-debugger switch.
Ordinary Chrome still delegates to the original debugger API; failed host detection never
falls back to a native attach. The probe checks real host detection, native Chrome delegation,
and failure handling. Only overwrite-style battle
snapshots and validated member joins are forwarded by the host; chat is not replayed.
Member joins use Tarou's user-ID deduplication and are processed separately so duplicate
members cannot block HP or contribution updates in the same packet. The probe verifies
late participants appear without a refresh and repeated joins do not add duplicate rows.
The v3 listener replaces previous Grancypher v1/v2 listeners on startup.
The production forwarding currently requires an open Grancypher Tarou panel.

The integration probe verifies the data chain, not a real account's battle or visual layout.
The temporary extension and test profile remain under the temporary folder for diagnosis.
