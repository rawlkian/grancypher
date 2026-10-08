using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Automation.Provider;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunBrowserDialogBookmarkProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false }));
        await AppServices.InitializeAsync();
        _window = new MainWindow(); _window.AppWindow.Show(false);
        var root = Field<Grid>(_window, "RootGrid");
        var primary = Field<BrowserPane>(_window, "PrimaryBrowser");
        var secondary = Field<BrowserPane>(_window, "SecondaryBrowser");
        var view = (WebView2)primary.FindName("GameView");
        var other = (WebView2)secondary.FindName("GameView");
        await Until(() => Task.FromResult(Field<bool>(primary, "_initialized") && root.XamlRoot is not null));
        const string target = "about:blank#current-route";
        view.Source = new Uri(target);
        await Until(() => Task.FromResult(primary.CurrentUri?.AbsoluteUri == target));
        void Check(bool value, string message) { if (!value) throw new Exception(message); Console.WriteLine("PASS: " + message); }
        var flags = BindingFlags.NonPublic | BindingFlags.Instance;
        var show = typeof(MainWindow).GetMethod("ShowBrowserDialogAsync", flags)!;
        var dialog = new ContentDialog { XamlRoot = root.XamlRoot, Title = "Modal layer fixture", CloseButtonText = "Close" };
        var pending = (Task<ContentDialogResult>)show.Invoke(_window, [dialog])!;
        await Task.Delay(200);
        Check(view.Visibility == Visibility.Collapsed && other.Visibility == Visibility.Collapsed, "modal covers both browser surfaces");
        dialog.Hide(); await pending;
        Check(view.Visibility == Visibility.Visible && other.Visibility == Visibility.Visible && primary.CurrentUri?.AbsoluteUri == target,
            "dismissing modal restores both views without navigation");
        other.Visibility = Visibility.Collapsed;
        dialog = new ContentDialog { XamlRoot = root.XamlRoot, CloseButtonText = "Close" };
        pending = (Task<ContentDialogResult>)show.Invoke(_window, [dialog])!;
        await Task.Delay(200); dialog.Hide(); await pending;
        Check(other.Visibility == Visibility.Collapsed, "modal preserves a previously hidden view");
        other.Visibility = Visibility.Visible;

        var bookmark = new Bookmark { Title = "Keep title", Url = "https://previous.test/", IconSource = "custom-icon", ParentId = "folder", ShowInSidebar = true };
        var folder = new Bookmark { Id = "folder", Title = "Folder", IsFolder = true };
        AppServices.Settings.Current.Bookmarks = [folder, bookmark];
        var create = typeof(MainWindow).GetMethod("CreateBookmarkContextMenu", flags)!;
        foreach (var mode in Enum.GetValues<BookmarkBarMode>())
        {
            AppServices.Settings.Current.BookmarkBarMode = mode;
            bookmark.Url = "https://previous.test/";
            var menu = (MenuFlyout)create.Invoke(_window, [bookmark, null])!;
            var action = menu.Items.OfType<MenuFlyoutItem>().Single(item => item.Text == "以当前网址替换书签地址");
            Check(action.IsEnabled, "replacement available in " + mode);
            menu.ShowAt(root);
            await Task.Delay(100);
            var peer = FrameworkElementAutomationPeer.CreatePeerForElement(action);
            ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
            await Until(async () => bookmark.Url == target && (await File.ReadAllTextAsync(AppServices.Settings.BookmarksPath)).Contains(target));
            menu.Hide();
            Check(bookmark.Title == "Keep title" && bookmark.IconSource == "custom-icon" && bookmark.ParentId == "folder" && bookmark.ShowInSidebar,
                "replacement persists URL and preserves bookmark metadata in " + mode);
        }
        secondary.Visibility = Visibility.Visible;
        other.Source = new Uri("about:blank#secondary");
        typeof(MainWindow).GetField("_activePane", flags)!.SetValue(_window, secondary);
        await (Task)typeof(MainWindow).GetMethod("ReplaceBookmarkAddressAsync", flags)!.Invoke(_window, [bookmark])!;
        Check(bookmark.Url == "about:blank#secondary", "replacement uses the active split pane");
        var folderMenu = (MenuFlyout)create.Invoke(_window, [folder, null])!;
        Check(!folderMenu.Items.OfType<MenuFlyoutItem>().Any(item => item.Text == "以当前网址替换书签地址"), "folders have no address replacement");
        await (Task)typeof(MainWindow).GetMethod("ReplaceBookmarkAddressAsync", flags)!.Invoke(_window, [folder])!;
        Check(folder.Url == string.Empty, "folders cannot be modified by address replacement");
        typeof(MainWindow).GetField("_activePane", flags)!.SetValue(_window, primary);
        var savedAddress = bookmark.Url;
        using (var locked = new FileStream(AppServices.Settings.BookmarksPath, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            var failedSave = (Task)typeof(MainWindow).GetMethod("ReplaceBookmarkAddressAsync", flags)!.Invoke(_window, [bookmark])!;
            IEnumerable<DependencyObject> Nodes(DependencyObject node)
            {
                yield return node;
                for (var i = 0; i < VisualTreeHelper.GetChildrenCount(node); i++)
                    foreach (var descendant in Nodes(VisualTreeHelper.GetChild(node, i))) yield return descendant;
            }
            ContentDialog? ErrorDialog() => VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot)
                .SelectMany(popup => Nodes(popup.Child)).OfType<ContentDialog>().FirstOrDefault();
            await Until(() => Task.FromResult(ErrorDialog() is not null));
            Check(bookmark.Url == savedAddress, "failed bookmark write rolls back the in-memory address");
            ErrorDialog()!.Hide(); await failedSave;
        }
        Check((await File.ReadAllTextAsync(AppServices.Settings.BookmarksPath)).Contains(savedAddress), "failed replacement preserves the stored bookmark");
        await NativeDialogLayerProbe.RunAsync();
        _window.Close(); Exit();
    }
}
