using System.Text.Json;
using System.Text.RegularExpressions;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        var result = 1;
        using var form = new Form { Width = 600, Height = 500, Text = "Isolated game audio probe" };
        using var main = new WebView2 { Dock = DockStyle.Fill };
        using var second = new WebView2 { Width = 1, Height = 1 };
        using var popup = new WebView2 { Width = 1, Height = 1 };
        using var player = new WebView2 { Width = 1, Height = 1 };
        using var extensionView = new WebView2 { Width = 1, Height = 1 };
        foreach (var view in new[] { main, second, popup, player, extensionView }) form.Controls.Add(view);
        form.Shown += async (_, _) =>
        {
            try
            {
                var root = Path.Combine(Path.GetTempPath(), "Grancypher-GameAudio-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(root);
                File.WriteAllText(Path.Combine(root, "game.html"), "<!doctype html><title>Local game audio fixture</title>");
                var env = await CoreWebView2Environment.CreateAsync(userDataFolder: Path.Combine(root, "profile"), options: new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true });
                foreach (var view in new[] { main, second, popup, player, extensionView }) await view.EnsureCoreWebView2Async(env);
                var core = main.CoreWebView2;
                core.SetVirtualHostNameToFolderMapping("game.granbluefantasy.jp", root, CoreWebView2HostResourceAccessKind.DenyCors);
                var mute = new BrowserAudioService();
                mute.Register(core);
                await Navigate(core, "https://game.granbluefantasy.jp/game.html");
                Check(!core.IsMuted, "Default game window is audible");
                mute.SetMuted(true);
                Check(core.IsMuted && !popup.CoreWebView2.IsMuted && !player.CoreWebView2.IsMuted, "Existing game mutes while popup and notification channel remain unmuted");
                mute.Register(second.CoreWebView2);
                Check(second.CoreWebView2.IsMuted, "New second pane inherits game mute");
                core.IsMuted = false;
                await Task.Delay(100);
                Check(core.IsMuted, "Another audio API cannot unmute a game while the setting is on");
                mute.SetMuted(false);
                Check(!core.IsMuted && !second.CoreWebView2.IsMuted, "Turning mute off restores both panes immediately");
                core.IsMuted = true;
                mute.SetMuted(true);mute.SetMuted(false);
                Check(core.IsMuted, "Existing independent tab mute is preserved when global mute is disabled");
                core.IsMuted = false;mute.SetMuted(true);

                var original = "function playNotice(url,volume){let audio=new Audio(url);audio.volume=volume,audio.play()}";
                if (args.Length > 0)
                {
                    foreach (var path in Directory.EnumerateFiles(Path.Combine(args[0], "assets"), "*.js"))
                    {
                        var originalPath = path + ".grancypher-backup";
                        var source = File.ReadAllText(File.Exists(originalPath) ? originalPath : path);
                        var match = Regex.Match(source, @"function [\w$]+\([\w$]+,[\w$]+\)\{(?:let|const|var) [\w$]+=new Audio\([^{}]*?\.play\(\)\}");
                        if (!match.Success) continue;
                        original = match.Value;break;
                    }
                    Check(original != "function playNotice(url,volume){let audio=new Audio(url);audio.volume=volume,audio.play()}", "Actual installed Tarou notification playback function found without modifying its files");
                }
                var entry = new BrowserExtensionEntry { Name = "Tarou", Enabled = true, NotificationAudioToken = "isolated-notification-token" };
                AppServices.Settings.Current.Extensions.Add(entry);
                var patched = TarouNotificationAudioPatch.PatchSource(original, entry.NotificationAudioToken);
                Check(patched != original && TarouNotificationAudioPatch.PatchSource(patched, entry.NotificationAudioToken) == patched, "Actual playback function patch is idempotent");
                Check(TarouNotificationAudioPatch.PatchSource(patched, "replacement-token").Contains("replacement-token"), "Notification token can be refreshed without stacking patches");
                var extension = Path.Combine(root, "extension");Directory.CreateDirectory(extension);
                File.WriteAllText(Path.Combine(extension, "manifest.json"), "{\"manifest_version\":3,\"name\":\"Isolated notification caller\",\"version\":\"1.0\",\"permissions\":[\"scripting\",\"tabs\"],\"host_permissions\":[\"<all_urls>\"]}");
                File.WriteAllText(Path.Combine(extension, "page.html"), "<!doctype html><title>Local extension fixture</title>");
                var installed = await core.Profile.AddBrowserExtensionAsync(extension);
                await Navigate(extensionView.CoreWebView2, $"chrome-extension://{installed.Id}/page.html");
                await Navigate(player.CoreWebView2, "about:blank");
                player.CoreWebView2.AddWebResourceRequestedFilter("https://prd-game-a5-granbluefantasy.akamaized.net/*", CoreWebView2WebResourceContext.All);
                player.CoreWebView2.WebResourceRequested += (_, request) => request.Response = env.CreateWebResourceResponse(new MemoryStream(SilentWave()), 200, "OK", "Content-Type: audio/wav");
                var received = new TaskCompletionSource<bool>();
                TarouNotificationAudio.PlayRequested += async (url, volume) =>
                {
                    await player.CoreWebView2.ExecuteScriptAsync(NotificationAudioPlayerScript.Create(url, volume));
                    received.TrySetResult(true);
                };
                await TarouNotificationAudio.RegisterAsync(core);
                var sound = "https://prd-game-a5-granbluefantasy.akamaized.net/assets/sound/se/chat_se_1.mp3";
                var expression = "(async()=>{const tabs=await chrome.tabs.query({url:'https://game.granbluefantasy.jp/*'});await chrome.scripting.executeScript({target:{tabId:tabs[0].id},func:(" + patched + "),args:[" + JsonSerializer.Serialize(sound) + ",0.02]});return true})()";
                await extensionView.CoreWebView2.CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new { expression, awaitPromise = true, returnByValue = true }));
                Check(await received.Task.WaitAsync(TimeSpan.FromSeconds(10)), "Actual Tarou function called in native extension isolated world reaches independent player");
                Check(core.IsMuted && !player.CoreWebView2.IsMuted, "Game remains muted during independent notification playback");
                var deadline = DateTime.UtcNow.AddSeconds(10);
                var advanced = false;
                while (!advanced && DateTime.UtcNow < deadline)
                {
                    advanced = await player.CoreWebView2.ExecuteScriptAsync("[...globalThis.__tarouNotificationSounds].some(audio=>!audio.paused&&audio.currentTime>0)") == "true";
                    if (!advanced) await Task.Delay(50);
                }
                Check(advanced, "Independent notification audio decodes and advances despite game mute (silent local WAV)");
                using var invalid = JsonDocument.Parse("{\"url\":\"https://example.com/anything.mp3\",\"volume\":1}");
                Check(!TarouNotificationAudio.TryReadSound(invalid.RootElement, out _, out _), "Notification channel rejects arbitrary audio URLs");
                result = 0;
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); }
            finally { form.Close(); }
        };
        Application.Run(form);return result;
    }
    private static byte[] SilentWave()
    {
        using var stream = new MemoryStream();using var writer = new BinaryWriter(stream);
        var bytes = 16000 * 2 * 2;
        writer.Write("RIFF"u8);writer.Write(bytes + 36);writer.Write("WAVEfmt "u8);writer.Write(16);writer.Write((short)1);writer.Write((short)1);
        writer.Write(16000);writer.Write(32000);writer.Write((short)2);writer.Write((short)16);writer.Write("data"u8);writer.Write(bytes);writer.Write(new byte[bytes]);return stream.ToArray();
    }
    private static async Task Navigate(CoreWebView2 core, string url)
    {
        var ready = new TaskCompletionSource<bool>();
        void Done(object? sender, CoreWebView2NavigationCompletedEventArgs e)=>ready.TrySetResult(e.IsSuccess);
        core.NavigationCompleted += Done;
        try { core.Navigate(url);if(!await ready.Task.WaitAsync(TimeSpan.FromSeconds(15)))throw new Exception("Local navigation failed"); }
        finally { core.NavigationCompleted -= Done; }
    }
    private static void Check(bool condition,string message) { if(!condition)throw new Exception(message);Console.WriteLine("PASS: "+message); }
}
