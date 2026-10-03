using System.Text.Json;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Storage.Streams;
using Windows.UI;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private sealed record ExtensionActionVisualTag(string Signature);
    private DispatcherTimer? _extensionVisualTimer;
    private readonly Dictionary<string, JsonElement> _extensionVisualStates = [];

    private void StartExtensionVisualUpdates()
    {
        if (_extensionVisualTimer is not null) return;
        _extensionVisualTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(750) };
        _extensionVisualTimer.Tick += async (_, _) =>
        {
            if (_extensionHostClosed) { _extensionVisualTimer.Stop(); return; }
            var source = ActiveBrowser.CurrentUri?.AbsoluteUri ?? string.Empty;
            foreach (var entry in AppServices.Settings.Current.Extensions.Where(ExtensionService.IsEffective).ToArray())
            {
                if (!_extensionControllers.TryGetValue(entry.Id, out var controller)) continue;
                try { await controller.View.CoreWebView2.ExecuteScriptAsync(ExtensionActionStateScript.Build(source, entry.ActionToken)); }
                catch (Exception ex) { AppServices.Debug($"Action state unavailable: {entry.Name}: {ex.Message}"); }
            }
        };
        _extensionVisualTimer.Start();
    }

    private async Task ApplyExtensionVisualAsync(BrowserExtensionEntry entry, JsonElement state)
    {
        if (entry.ExtensionId == "jlgkpaicikihijadgifklkbpdajbkhjo" && state.TryGetProperty("cursorUrl", out var cursor))
            await ActiveBrowser.SetExtensionCursorAsync(cursor.GetString() ?? "", _hwnd);
        if (_extensionVisualStates.TryGetValue(entry.Id, out var previous) && previous.GetRawText() == state.GetRawText() &&
            _toolButtons.TryGetValue("extension:" + entry.Id, out var existing) && existing.Tag is ExtensionActionVisualTag rendered && rendered.Signature == state.GetRawText()) return;
        _extensionVisualStates[entry.Id] = state.Clone();
        if (!_toolButtons.TryGetValue("extension:" + entry.Id, out var button)) return;
        UIElement icon = BookmarkVisuals.Create(new Bookmark { Title = entry.Name, IconSource = entry.IconPath }, 14);
        var iconUrl = state.GetProperty("iconUrl").GetString() ?? string.Empty;
        if (iconUrl.StartsWith("data:image/", StringComparison.Ordinal))
        {
            try
            {
                using var stream = new InMemoryRandomAccessStream();
                using var writer = new DataWriter(stream);
                writer.WriteBytes(Convert.FromBase64String(iconUrl[(iconUrl.IndexOf(',') + 1)..]));
                await writer.StoreAsync(); stream.Seek(0);
                var bitmap = new BitmapImage(); await bitmap.SetSourceAsync(stream);
                icon = new Image { Source = bitmap, Width = 14, Height = 14 };
            }
            catch (Exception ex) { AppServices.Debug($"Action icon decode failed: {ex.Message}"); }
        }
        var grid = new Grid { Width = 20, Height = 20 };
        grid.Children.Add(icon);
        var text = state.GetProperty("text").GetString() ?? string.Empty;
        if (text.Length > 0)
        {
            grid.Children.Add(new Border
            {
                Background = ActionColor(state.GetProperty("background")), CornerRadius = new CornerRadius(3),
                HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Bottom,
                Padding = new Thickness(2, 0, 2, 0),
                Child = new TextBlock { Text = text, FontSize = 8, FontWeight = Microsoft.UI.Text.FontWeights.Bold,
                    Foreground = ActionColor(state.GetProperty("foreground")) }
            });
        }
        // Keep the overlay in the same scale coordinate system as toolbar icons.
        if (!_toolButtons.TryGetValue("extension:" + entry.Id, out var currentButton) || currentButton != button ||
            _extensionVisualStates[entry.Id].GetRawText() != state.GetRawText()) return;
        button.Content = new Viewbox { Child = grid, Width = 20 * SidebarScale, Height = 20 * SidebarScale };
        button.Tag = new ExtensionActionVisualTag(state.GetRawText());
        var title = state.GetProperty("title").GetString();
        ToolTipService.SetToolTip(button, string.IsNullOrEmpty(title) ? $"{entry.Name} {entry.Version}" : title);
    }

    private static SolidColorBrush ActionColor(JsonElement rgba)
        => new(Color.FromArgb(rgba[3].GetByte(), rgba[0].GetByte(), rgba[1].GetByte(), rgba[2].GetByte()));
}
