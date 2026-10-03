# Built-in userscript isolation probe

Run on Windows with WebView2 installed:

```powershell
dotnet run --project tests/UserScriptIsolationProbe -c Release -- 'C:\path\raid-filter.user.js'
```

Pass the original Less01 raid filter 0.1.2 script. The probe copies it to a temporary directory, downloads its declared jQuery dependency through the production loader, and runs it with an independent WebView2 profile against local HTML fixtures. It does not access a real game account or modify the input script.

Checks cover unchanged page jQuery/$, no accidental AMD module registration, unchanged CommonJS exports, actual raid filtering and GM control-panel invocation. Additional fixtures verify that other dependency variables and page APIs remain accessible, failed dependencies restore page globals, and execution/menu errors reach the native diagnostic channel.

These fixtures reproduce a dependency compatibility failure. They do not establish the full game's exact failure stack or replace testing the reported Now loading problem on the affected computer.
