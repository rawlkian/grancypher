# Game window audio probe

Run on Windows with .NET 10 and WebView2:

```powershell
dotnet run --project tests/GameWindowAudioProbe -- "D:\Program Files (x86)\Chrome-Extension-Tarou"
```

Links the production game mute registry, Tarou notification function patch and relay, and independent player script. Uses a unique browser profile, locally mapped game fixture, a synthetic native extension caller and intercepted silent WAV audio. No account cookies or live game are used. The optional installed Tarou folder is read only to obtain its real notification playback function; its files are not modified. This is not a full Tarou notification-window or live notification trigger test.

Checks default off, both panes, new second pane, immediate changes, prevention of conflicting unmute, preservation of an existing tab mute, unaffected unregistered popup/player views, actual Tarou function patch idempotence and token refresh, execution through native `chrome.scripting.executeScript` in an isolated world, host relay and independent audio decoding while the game remains muted, and rejection of unrelated audio URLs. Silent PCM avoids audible test tones; successful decoding and advancing playback does not replace a user listening test.

The WinForms probe has the WebView2 package's existing unused WPF/WindowsBase reference warning. Production WinUI builds are checked separately.
