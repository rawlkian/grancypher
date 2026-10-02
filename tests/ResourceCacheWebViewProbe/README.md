# Cache and userscript integration probe

Run `dotnet run --project tests/ResourceCacheWebViewProbe -c Release -r win-x64` on Windows with the application runtimes installed. Userscript tests are opt-in with `-- --gesture`; default runs cover cache only.

This creates an isolated temporary WebView2 profile. It never opens a game page, sends an account/game API request, or dispatches mouse, keyboard or click events.

Checks:

- Sidecar version preview, file counts, bytes and last-used retention recommendations.
- Empty selection does not delete resources; deletion is restricted to previewed selected files.
- Files added or accessed after the preview are retained; a different cache root rejects the preview.
- A second cache instance performs cleanup through the shared generation and directory lock.
- Index rows and capacity update; lifetime hit/write counters are preserved.
- Malformed metadata is excluded from the preview.
- A single public CDN require.js is captured through an iframe and locally served on repeat loading.
- Optional RAM defaults off. Explicit enable admits the verified small file; a repeat serves a RAM response. Disabling releases retained bytes; clearing from another instance invalidates the warmed RAM before the next request.
- Scheduler fixture checks queued/active pause and resume, yielding to foreground requests, shared-directory media single-flight across two service instances, duplicate counts and dead-resource cooldown.
- A native WebView follower waits for a fixture publisher to commit the sidecar/body and uses the local response; slow capture waits fall back within a bounded timeout.
- Real WebView2 fetches from a local media fixture: closed/open/suffix ranges, full 200, unsatisfiable 416, multipart bypass and CORS preflight. No live media is fetched.
- A generated 124 MiB media fixture is streamed through a fake HTTP transport, hashed, indexed and reused; memory use does not grow with body size.
- Rejects redirects, Set-Cookie, encoded/partial/truncated responses and low disk space; clear-during-download cancels the commit and temporary files are removed.
- Downloads the current Greasy Fork mouse gesture script 565480, reports its SHA-256, and registers it through the actual UserScriptService.
- Intercepts synthetic HTTPS hosts locally: checks initialization, canvas, two menu registrations, opening the settings panel via its public API and same-origin configuration persistence.
- Confirms the present per-origin GM storage limitation on a second synthetic host.

No gesture recognition or live game interaction is tested. Popup/close and iframe-menu limitations are also inspected in the host source, not tested by clicking.
