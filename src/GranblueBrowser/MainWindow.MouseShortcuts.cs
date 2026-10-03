using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private readonly Microsoft.UI.Dispatching.DispatcherQueue _mouseShortcutDispatcher;
    private HashSet<string> _mouseShortcutGestures = new(StringComparer.OrdinalIgnoreCase);
    private MouseShortcutTarget[] _mouseShortcutTargets = [];
    private sealed record MouseShortcutTarget(BrowserPane Pane, double X, double Y, double Width, double Height);

    private void UpdateMouseShortcutBindings()
    {
        // Publish a new immutable snapshot; the hook never enumerates settings
        // while the UI is editing or restoring them.
        Volatile.Write(ref _mouseShortcutGestures, AppServices.Settings.Current.ShortcutBindings
            .Where(x => x.Action != ShortcutActions.BossKey)
            .Select(x => ShortcutService.Normalize(x.Gesture))
            .Where(ShortcutService.IsMouseGesture).ToHashSet(StringComparer.OrdinalIgnoreCase));
        UpdateMouseShortcutTargets();
    }

    private void UpdateMouseShortcutTargets()
    {
        if (_mouseShortcutGestures.Count == 0)
        {
            if (_mouseShortcutTargets.Length != 0) Volatile.Write(ref _mouseShortcutTargets, []);
            return;
        }
        var targets = new List<MouseShortcutTarget>(2);
        foreach (var pane in new[] { PrimaryBrowser, SecondaryBrowser })
        {
            if (pane.Visibility != Visibility.Visible || pane.ActualWidth <= 0 || pane.ActualHeight <= 0) continue;
            var origin = pane.TransformToVisual(RootFrame).TransformPoint(new Windows.Foundation.Point());
            targets.Add(new(pane, origin.X, origin.Y, pane.ActualWidth, pane.ActualHeight));
        }
        if (!targets.SequenceEqual(_mouseShortcutTargets))
            Volatile.Write(ref _mouseShortcutTargets, targets.ToArray());
    }

    private bool QueueMouseShortcut(string gesture, double x, double y)
    {
        if (!Volatile.Read(ref _mouseShortcutGestures).Contains(gesture)) return false;
        var target = Volatile.Read(ref _mouseShortcutTargets).FirstOrDefault(t =>
            x >= t.X && x < t.X + t.Width && y >= t.Y && y < t.Y + t.Height);
        if (target is null) return false;
        // Native controls retain their mouse actions. The worker only reads
        // bounds; XAML and browser actions are accessed inside the queued work.
        return _mouseShortcutDispatcher.TryEnqueue(() =>
        {
            if (!_mouseShortcuts.IsDisposed && target.Pane.Visibility == Visibility.Visible &&
                ContainsClientPoint(target.Pane, x, y)) OnShortcutPressed(target.Pane, gesture);
        });
    }
}
