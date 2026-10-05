using System.Text.Json;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private WebView2? _notificationAudioView;
    private readonly SemaphoreSlim _notificationAudioGate = new(1, 1);

    private async void OnTarouNotificationSound(Uri url, double volume)
    {
        await _notificationAudioGate.WaitAsync();
        try
        {
            if (_extensionHostClosed) return;
            if (_notificationAudioView is null)
            {
                var player = new WebView2 { Width = 1, Height = 1, Opacity = 0, IsHitTestVisible = false, IsTabStop = false };
                RootGrid.Children.Add(player);
                try
                {
                    await player.EnsureCoreWebView2Async(await AppServices.BrowserEnvironment.GetAsync());
                    var loaded = new TaskCompletionSource<bool>();
                    void Complete(Microsoft.Web.WebView2.Core.CoreWebView2 sender, Microsoft.Web.WebView2.Core.CoreWebView2NavigationCompletedEventArgs args) => loaded.TrySetResult(args.IsSuccess);
                    player.CoreWebView2.NavigationCompleted += Complete;
                    try
                    {
                        player.CoreWebView2.Navigate("about:blank");
                        if (!await loaded.Task.WaitAsync(TimeSpan.FromSeconds(10))) throw new InvalidOperationException("Notification player failed to load.");
                    }
                    finally { player.CoreWebView2.NavigationCompleted -= Complete; }
                    if (_extensionHostClosed) throw new ObjectDisposedException(nameof(MainWindow));
                    _notificationAudioView = player;
                }
                catch { player.Close(); RootGrid.Children.Remove(player); throw; }
            }
            // This dedicated audio view is deliberately outside the website mute registry.
            await _notificationAudioView.CoreWebView2.ExecuteScriptAsync(NotificationAudioPlayerScript.Create(url, volume));
        }
        catch (Exception ex) { AppServices.Log($"Tarou notification audio failed: {ex.Message}"); }
        finally { _notificationAudioGate.Release(); }
    }
}
