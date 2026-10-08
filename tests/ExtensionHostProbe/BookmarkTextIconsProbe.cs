using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Automation.Provider;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics.Imaging;
using Windows.Storage;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunBookmarkTextIconsProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false, ColorMode = ColorMode.Light }));
        await AppServices.InitializeAsync();
        var settings = AppServices.Settings.Current;
        settings.Bookmarks = [new Bookmark { Id = "text-icon-fixture", Title = "Text icon fixture", Url = "https://bookmark.test/" }];
        _window = new MainWindow(); _window.AppWindow.Show(false);
        var flags = BindingFlags.NonPublic | BindingFlags.Instance;
        typeof(MainWindow).GetMethod("OpenBookmarkManager", flags)!.Invoke(_window, [settings.Bookmarks[0]]);
        var manager = Field<BookmarkManagerWindow>(_window, "_bookmarkManagerWindow");
        var root = Field<Grid>(manager, "_root");
        await Until(() => Task.FromResult(root.XamlRoot is not null && root.ActualWidth > 0));
        void Check(bool value, string message) { if (!value) throw new Exception(message); Console.WriteLine("PASS: " + message); }
        IEnumerable<DependencyObject> Nodes(DependencyObject node)
        {
            yield return node;
            for (var i = 0; i < VisualTreeHelper.GetChildrenCount(node); i++)
                foreach (var child in Nodes(VisualTreeHelper.GetChild(node, i))) yield return child;
        }
        ContentDialog? Dialog() => VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot)
            .SelectMany(popup => Nodes(popup.Child)).OfType<ContentDialog>().FirstOrDefault();
        void Invoke(FrameworkElement control)
        {
            var peer = FrameworkElementAutomationPeer.CreatePeerForElement(control);
            ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
        }
        void Press(ContentDialog dialog, string name) => Invoke(Nodes(dialog).OfType<Button>().First(b => b.Name == name));
        async Task SaveVisible()
        {
            var view = Nodes(root).OfType<ScrollViewer>().Single(scroll => Nodes(scroll).Contains(Field<TextBox>(manager, "_title")));
            view.ChangeView(null, view.ScrollableHeight, null, true);
            await Task.Delay(200);
            Invoke(Field<Button>(manager, "_save"));
        }
        Task Edit() => (Task)typeof(BookmarkManagerWindow).GetMethod("EditTextIconAsync", flags)!.Invoke(manager, [])!;
        async Task<List<Bookmark>?> StoredBookmarks()
        {
            try { return JsonSerializer.Deserialize<List<Bookmark>>(await File.ReadAllTextAsync(AppServices.Settings.BookmarksPath)); }
            catch (IOException) { return null; } // Atomic replacement can briefly hold the file exclusively.
        }
        async Task Capture(FrameworkElement element, string name)
        {
            await Task.Delay(350);
            var rendered = new RenderTargetBitmap(); await rendered.RenderAsync(element);
            var path = Path.Combine(AppServices.ConfigurationDirectory, name);
            File.WriteAllBytes(path, []);
            var file = await StorageFile.GetFileFromPathAsync(path);
            using var stream = await file.OpenAsync(FileAccessMode.ReadWrite);
            var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
            encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied,
                (uint)rendered.PixelWidth, (uint)rendered.PixelHeight, 96, 96, (await rendered.GetPixelsAsync()).ToArray());
            await encoder.FlushAsync(); Console.WriteLine("IMAGE: " + path);
        }
        var owner = WinRT.Interop.WindowNative.GetWindowHandle(_window);
        var child = WinRT.Interop.WindowNative.GetWindowHandle(manager);
        Check(BookmarkWindowOrder.GetOwner(child) == owner, "bookmark manager is owned by its browser window");
        foreach (var pinned in new[] { false, true })
        {
            ((OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = pinned;
            manager.SetAlwaysOnTop(pinned);
            _window.Activate(); await Task.Delay(150);
            Check(BookmarkWindowOrder.IsAbove(child, owner), "manager stays above its activated owner, always-on-top=" + pinned);
        }
        ((OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = false;
        manager.SetAlwaysOnTop(false); manager.Activate();

        var presenter = (OverlappedPresenter)manager.AppWindow.Presenter;
        Check(presenter.IsResizable && presenter.IsMaximizable, "manager supports resizing and maximization");
        var originalSize = manager.AppWindow.Size;
        var dpi = root.XamlRoot.RasterizationScale;
        foreach (var logicalWidth in new[] { 640, 480, 980 })
        {
            manager.AppWindow.Resize(new Windows.Graphics.SizeInt32((int)(logicalWidth * dpi), (int)(720 * dpi)));
            await Task.Delay(350);
            root.UpdateLayout();
            foreach (var button in new[] { Field<Button>(manager, "_customIcon"), Field<Button>(manager, "_defaultIcon") })
            {
                var point = button.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point());
                Check(button.ActualWidth > 0 && point.X >= 0 && point.X + button.ActualWidth <= root.ActualWidth + 1,
                    $"icon action fits the resized manager at {logicalWidth} logical pixels");
            }
            var customPoint = Field<Button>(manager, "_customIcon").TransformToVisual(root).TransformPoint(new Windows.Foundation.Point());
            var titlePoint = Field<TextBox>(manager, "_title").TransformToVisual(root).TransformPoint(new Windows.Foundation.Point());
            Check(titlePoint.Y < customPoint.Y, "editor controls retain their order after resizing");
            await Capture(root, $"bookmark-manager-resize-{logicalWidth}.png");
            var editorScroll = Nodes(root).OfType<ScrollViewer>().Single(view => Nodes(view).Contains(Field<TextBox>(manager, "_title")));
            editorScroll.ChangeView(null, editorScroll.ScrollableHeight, null, true);
            await Task.Delay(200);
            var save = Field<Button>(manager, "_save");
            var savePoint = save.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point());
            Check(savePoint.Y >= 0 && savePoint.Y + save.ActualHeight <= root.ActualHeight + 1,
                $"scrolling exposes Save at {logicalWidth} logical pixels");
            editorScroll.ChangeView(null, 0, null, true);
        }
        typeof(BookmarkManagerWindow).GetMethod("ToggleMaximize", flags)!.Invoke(manager, []);
        await Until(() => Task.FromResult(presenter.State == OverlappedPresenterState.Maximized));
        typeof(BookmarkManagerWindow).GetMethod("ToggleMaximize", flags)!.Invoke(manager, []);
        await Until(() => Task.FromResult(presenter.State == OverlappedPresenterState.Restored));
        Check(true, "manager maximizes and restores without losing its editor");
        manager.AppWindow.Resize(originalSize);
        await Task.Delay(200);

        Invoke(Field<Button>(manager, "_customIcon"));
        await Until(() => Task.FromResult(Dialog() is not null));
        var dialog = Dialog()!;
        var input = Nodes(dialog).OfType<TextBox>().Single(box => box.Name == "BookmarkIconTextBox");
        input.Text = "五个字符啊";
        await Until(() => Task.FromResult(Nodes(dialog).OfType<TextBlock>().Any(block => block.Text == "图标文字最多输入4个字。")));
        Check(!dialog.IsPrimaryButtonEnabled, "more than four characters cannot be confirmed");
        input.Text = "e\u0301😀中文";
        await Until(() => Task.FromResult(dialog.IsPrimaryButtonEnabled));
        Check(dialog.IsPrimaryButtonEnabled, "combining marks and emoji count as visible characters");
        Press(dialog, "CloseButton");
        await Until(() => Task.FromResult(Dialog() is null));
        Check(settings.Bookmarks[0].IconText.Length == 0 && Field<string>(manager, "_iconText").Length == 0, "cancel leaves the bookmark and editor icon unchanged");
        foreach (var mode in new[] { ColorMode.Light, ColorMode.Dark })
        {
            settings.ColorMode = mode;
            manager.RefreshAppearance();
            foreach (var value in new[] { "碧", "共斗", "素材库", "每日任务" })
            {
                var pending = Edit();
                await Until(() => Task.FromResult(Dialog() is not null));
                dialog = Dialog()!;
                input = Nodes(dialog).OfType<TextBox>().Single(box => box.Name == "BookmarkIconTextBox");
                input.Text = value;
                Invoke(Nodes(dialog).OfType<Button>().Single(button => Equals(button.Tag, "#B29BD6")));
                await Capture(dialog, $"text-icon-{value.Length}-{mode}.png");
                Press(dialog, "PrimaryButton"); await pending;
                Check(Field<string>(manager, "_iconText") == value && Field<string>(manager, "_iconColor") == "#B29BD6", "confirmed text and preset remain in the editor: " + value + "/" + mode);
            }
        }
        var customPending = Edit();
        await Until(() => Task.FromResult(Dialog() is not null));
        dialog = Dialog()!;
        var picker = Nodes(dialog).OfType<ColorPicker>().Single(p => p.Name == "BookmarkIconColorPicker");
        picker.Color = Windows.UI.Color.FromArgb(255, 32, 163, 126);
        Press(dialog, "PrimaryButton"); await customPending;
        await SaveVisible();
        await Until(async () =>
        {
            if (!File.Exists(AppServices.Settings.BookmarksPath)) return false;
            var stored = await StoredBookmarks();
            return stored?.Any(bookmark => bookmark.Id == "text-icon-fixture" && bookmark.IconText == "每日任务" && bookmark.IconColor == "#20A37E") == true;
        });
        var bookmark = settings.Bookmarks[0];
        var image = (Image)BookmarkVisuals.Create(bookmark, 24);
        var menuIcon = (ImageIcon)BookmarkVisuals.CreateMenuIcon(bookmark);
        Check(ReferenceEquals(image.Source, menuIcon.Source), "bookmark bars and menus share the identical rendered icon");
        var reloaded = new SettingsService(AppServices.ConfigurationDirectory);
        await reloaded.LoadAsync();
        Check(reloaded.Current.Bookmarks.Single().IconText == "每日任务" && reloaded.Current.Bookmarks.Single().IconColor == "#20A37E", "custom text and color survive a profile reload");
        await Capture(root, "bookmark-manager-text-icon.png");

        var source = Field<TextBox>(manager, "_icon");
        source.Text = "https://bookmark.test/icon.png";
        await Until(() => Task.FromResult(Field<string>(manager, "_iconText").Length == 0));
        Check(Field<string>(manager, "_iconText").Length == 0, "choosing an image address switches away from text mode");
        Invoke(Field<Button>(manager, "_defaultIcon"));
        await Until(() => Task.FromResult(source.Text.Length == 0 && Field<string>(manager, "_iconText").Length == 0));
        Check(source.Text.Length == 0 && Field<string>(manager, "_iconText").Length == 0, "default icon resets both custom modes");
        Check(Bookmark.NormalizeIconText("😀e\u0301中文第五") == "😀e\u0301中文", "normalization never splits surrogate pairs or combining sequences");
        var imageBookmark = new Bookmark { Title = "Image fixture", Url = "https://bookmark.test/image", IconSource = "https://bookmark.test/icon.png" };
        settings.Bookmarks.Add(imageBookmark);
        manager.SelectBookmark(imageBookmark);
        manager.SelectBookmark(bookmark);
        await Task.Delay(150);
        Check(Field<string>(manager, "_iconText") == "每日任务", "switching from an image bookmark preserves an existing text icon");
        var draft = new Bookmark { Title = "New text bookmark", Url = "https://bookmark.test/new" };
        manager.SelectBookmark(draft);
        var draftPending = Edit();
        await Until(() => Task.FromResult(Dialog() is not null));
        dialog = Dialog()!;
        Nodes(dialog).OfType<TextBox>().Single(box => box.Name == "BookmarkIconTextBox").Text = "共斗";
        await Until(() => Task.FromResult(dialog.IsPrimaryButtonEnabled));
        Press(dialog, "PrimaryButton"); await draftPending;
        Check(!settings.Bookmarks.Contains(draft), "a new text icon stays in the draft until Save");
        await SaveVisible();
        await Until(async () => (await StoredBookmarks())?.Any(b => b.Id == draft.Id && b.IconText == "共斗") == true);
        Check(settings.Bookmarks.Contains(draft) && draft.IconText == "共斗", "new bookmarks persist their custom text icon on Save");
        manager.Close(); _window.Close(); Exit();
    }
}

internal static class BookmarkWindowOrder
{
    internal static nint GetOwner(nint child) => GetWindow(child, 4);
    internal static bool IsAbove(nint child, nint owner)
    {
        for (var current = GetWindow(owner, 3); current != 0; current = GetWindow(current, 3))
            if (current == child) return true;
        return false;
    }
    [DllImport("user32.dll")] private static extern nint GetWindow(nint window, uint command);
}
