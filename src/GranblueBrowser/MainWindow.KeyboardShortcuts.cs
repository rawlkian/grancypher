using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.System;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private bool TryHandleWindowShortcut(VirtualKey pressedKey)
    {
        if (RootGrid.XamlRoot is null) return false;
        if (pressedKey is VirtualKey.Control or VirtualKey.Menu or VirtualKey.Shift or
                VirtualKey.LeftWindows or VirtualKey.RightWindows) return false;

        // Web content already dispatches shortcuts through its DOM listener,
        // which also protects editable fields. Keep native editors and menus
        // in charge of their own keyboard input without moving their focus.
        var focused = FocusManager.GetFocusedElement(RootGrid.XamlRoot) as DependencyObject;
        for (var element = focused; element is not null; element = VisualTreeHelper.GetParent(element))
        {
            if (element is BrowserPane or WebView2 or TextBox or PasswordBox or
                RichEditBox or AutoSuggestBox or ComboBox or ContentDialog) return false;
        }
        if (VisualTreeHelper.GetOpenPopupsForXamlRoot(RootGrid.XamlRoot).Count > 0) return false;

        var key = pressedKey.ToString();
        if (key.StartsWith("Number", StringComparison.Ordinal)) key = key[6..];
        // Read the state associated with this UI input message, rather than
        // asynchronous physical state (the modifier may already be released).
        var gesture = string.Join('+', new[] { VirtualKey.Control, VirtualKey.Menu, VirtualKey.Shift }
            .Where(modifier => (Microsoft.UI.Input.InputKeyboardSource.GetKeyStateForCurrentThread(modifier) &
                Windows.UI.Core.CoreVirtualKeyStates.Down) != 0)
            .Select(modifier => modifier switch { VirtualKey.Control => "Ctrl", VirtualKey.Menu => "Alt", _ => "Shift" })
            .Append(key));
        if (!AppServices.Settings.Current.ShortcutBindings.Any(binding =>
                binding.Action != ShortcutActions.BossKey &&
                gesture.Equals(ShortcutService.Normalize(binding.Gesture), StringComparison.OrdinalIgnoreCase))) return false;

        OnShortcutPressed(ActiveBrowser, gesture);
        return true;
    }
}
