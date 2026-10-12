# Chrome extension compatibility probe

Run on Windows with .NET 10 and the WebView2 runtime:

```powershell
dotnet run --project tests/ChromeExtensionCompatibilityProbe
```

The probe links the production manifest policy, authenticated userScripts bridge and isolated-world runtime. It creates an unpacked fixture and an independent browser profile under a unique temporary directory. Mock HTTP(S) responses serve the permitted and rejected origins without real network content or account cookies. Temporary artifacts remain for diagnosis.

It verifies actual native loading and permissions, unchanged source files, stable extension identity, popup API availability, toolbar action callbacks, registry persistence, registration/update/removal, separate worlds, configured eval, both messaging directions, long-lived ports, immediate execution by native tab ID, background relative imports, website denial, experiment disable, permission revocation and native disable/removal.

The production `ExtensionService` is also exercised against the native profile: add, re-enable after editing permissions while disabled, experimental master switch, reload and removal. UI popup cleanup is recorded by a test adapter; toolbar persistence and localization are covered by `ProfileLocalizationProbe`.

The worker matrix also loads and restores classic/module service workers at the extension root and in a nested directory, each with a relative dependency and independent extension identity. This checks the production wrapper import paths and preserves the registered worker URL and original source files.

The independent side-panel fixture checks default/true/false action behavior, dynamic global and per-tab paths, disabled panels, persisted action behavior across restore, native option reset and explicit open context. To also verify the real arcarum plugin without modifying its source:

```powershell
dotnet run --project tests/ChromeExtensionCompatibilityProbe -- --side-panel "C:\Users\taki\Desktop\arcarum3-ext-main\arcarum3-ext"
```

Optionally add an unpacked **Tampermonkey 5.4.1** directory:

```powershell
dotnet run --project tests/ChromeExtensionCompatibilityProbe -- "D:\extensions\tampermonkey"
```

This additionally loads an immutable copy of the real plugin, installs a userscript through its own background handler, and checks page execution with `GM_setValue` / `GM_getValue`. It checks that `GM_registerMenuCommand` appears in Tampermonkey's popup tree and that selecting it invokes the script callback. A fresh host service must restore registrations and a new bridge endpoint using the same installed directory. The lifecycle fixture also checks that startup does not repeat `runtime.onInstalled`. The supplied plugin directory is not modified; other GM APIs and plugin versions still require verification.

User-facing behavior and compatibility limits are documented in [Chrome-Extensions-Experimental.md](../../docs/Chrome-Extensions-Experimental.md).
