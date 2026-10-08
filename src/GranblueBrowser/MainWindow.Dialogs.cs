using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private async Task<ContentDialogResult> ShowBrowserDialogAsync(ContentDialog dialog)
    {
        // Keep native browser surfaces out of the modal's composition layer.
        // Hide only the views, preserving pane sizes and the current navigation.
        var primary = PrimaryBrowser.SetPageVisibility(Visibility.Collapsed);
        var secondary = SecondaryBrowser.SetPageVisibility(Visibility.Collapsed);
        try { return await dialog.ShowAsync(); }
        finally
        {
            if (!_extensionHostClosed)
            {
                PrimaryBrowser.SetPageVisibility(primary);
                SecondaryBrowser.SetPageVisibility(secondary);
            }
        }
    }
}
