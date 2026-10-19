using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunSidebarLayoutProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, WindowWidth = 800, WindowHeight = 850,
            Bookmarks = [new() { Title = "First", Url = "https://example.test/1" }, new() { Title = "Second", Url = "https://example.test/2" }]
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.Activate();
        var owner = WinRT.Interop.WindowNative.GetWindowHandle(_window);
        var desktops = (ISidebarVirtualDesktopManager)new SidebarVirtualDesktopManager();
        desktops.GetWindowDesktopId(GetForegroundWindow(), out var desktop);
        desktops.MoveWindowToDesktop(owner, ref desktop);
        ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = true;
        var work = Microsoft.UI.Windowing.DisplayArea.GetFromWindowId(_window.AppWindow.Id, Microsoft.UI.Windowing.DisplayAreaFallback.Nearest).WorkArea;
        _window.AppWindow.Move(new Windows.Graphics.PointInt32(work.X + 30, work.Y + 30));
        _window.AppWindow.Show(true);
        SetForegroundWindow(owner);
        var root = Field<Grid>(_window, "RootGrid");
        var settings = AppServices.Settings.Current;
        await Until(() => Task.FromResult(root.XamlRoot is not null && root.ActualHeight > 0));
        await Task.Delay(400);
        void Check(bool condition, string message) { if (!condition) throw new Exception(message); Console.WriteLine("PASS: " + message); }
        void Call(string method) => typeof(MainWindow).GetMethod(method, BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window,
            method == "RefreshPinnedBookmarks" ? [false] : null);
        var hosts = new Dictionary<SidebarSection, ScrollViewer>
        {
            [SidebarSection.Bookmarks] = Field<ScrollViewer>(_window, "BookmarkSectionHost"),
            [SidebarSection.Tools] = Field<ScrollViewer>(_window, "FunctionSectionHost"),
            [SidebarSection.Navigation] = Field<ScrollViewer>(_window, "NavigationSectionHost")
        };
        var rows = new[] { "UpperSectionRow", "LowerSectionRow", "BottomSectionRow" }.Select(name => Field<RowDefinition>(_window, name)).ToArray();
        var orders = (SidebarSection[][])typeof(SettingsWindow).GetField("SidebarLayouts", BindingFlags.Static | BindingFlags.NonPublic)!.GetValue(null)!;
        foreach (var order in orders)
        {
            settings.SidebarSectionOrder = order.ToList();
            Call("ApplyBookmarkSectionLayout");
            root.UpdateLayout();
            await Task.Delay(100);
            Check(order.Select((section, index) => Grid.GetRow(hosts[section]) == index * 2).All(x => x), "section order: " + string.Join(',', order));
        }
        settings.SidebarSectionOrder = orders[0].ToList();
        Call("ApplyBookmarkSectionLayout");
        root.UpdateLayout();
        await Task.Delay(200);
        var navigationChildren = Field<StackPanel>(_window, "SystemSection").Children.ToArray();
        var bookmarkChildren = Field<StackPanel>(_window, "PinnedBookmarksPanel").Children.ToArray();
        for (var repeat = 0; repeat < 20; repeat++) Call("RefreshSidebarSections");
        Check(Field<StackPanel>(_window, "SystemSection").Children.SequenceEqual(navigationChildren) &&
            Field<StackPanel>(_window, "PinnedBookmarksPanel").Children.SequenceEqual(bookmarkChildren),
            "layout refresh preserves existing navigation and bookmark visuals while capacity is unchanged");
        Point Screen(FrameworkElement element, double y = .5)
        {
            var p = element.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point(element.ActualWidth / 2, element.ActualHeight * y));
            var result = new Point { X = (int)Math.Round(p.X * root.XamlRoot.RasterizationScale), Y = (int)Math.Round(p.Y * root.XamlRoot.RasterizationScale) };
            ClientToScreen(owner, ref result);
            return result;
        }
        async Task Drag(Point from, Point to)
        {
            if (GetAncestor(WindowFromPoint(from), 2) != owner || GetAncestor(WindowFromPoint(to), 2) != owner || (GetAsyncKeyState(1) & 0x8000) != 0)
                throw new Exception("Input probe blocked: target is covered or a mouse button is held");
            GetCursorPos(out var previous);
            void Move(int x, int y) => SendInput(1, [new MouseInputRecord { Mouse = new MouseInput
            {
                X = (int)Math.Round((x - GetSystemMetrics(76)) * 65535d / (GetSystemMetrics(78) - 1)),
                Y = (int)Math.Round((y - GetSystemMetrics(77)) * 65535d / (GetSystemMetrics(79) - 1)), Flags = 0xC001
            } }], Marshal.SizeOf<MouseInputRecord>());
            try
            {
                await Task.Run(() =>
                {
                    Move(from.X, from.Y);
                    Thread.Sleep(100);
                    SendInput(1, [new MouseInputRecord { Mouse = new MouseInput { Flags = 2 } }], Marshal.SizeOf<MouseInputRecord>());
                    Thread.Sleep(100);
                    for (var step = 1; step <= 16; step++)
                    {
                        if (GetForegroundWindow() != owner) throw new Exception("Input probe interrupted: window lost focus");
                        Move(from.X + (to.X - from.X) * step / 16, from.Y + (to.Y - from.Y) * step / 16);
                        Thread.Sleep(40);
                    }
                    Thread.Sleep(180);
                });
            }
            finally
            {
                SendInput(1, [new MouseInputRecord { Mouse = new MouseInput { Flags = 4 } }], Marshal.SizeOf<MouseInputRecord>());
                await Task.Delay(350);
                SetCursorPos(previous.X, previous.Y);
            }
        }
        foreach (var (name, index) in new[] { ("BookmarkFunctionDivider", 0), ("NavigationDivider", 1) })
        {
            var before = rows.Select(row => row.ActualHeight).ToArray();
            var divider = Field<Grid>(_window, name);
            var from = Screen(divider);
            await Drag(from, new Point { X = from.X, Y = from.Y + (index == 0 ? 35 : -35) });
            Console.WriteLine(name + " heights: " + string.Join(',', before) + " -> " + string.Join(',', rows.Select(row => row.ActualHeight)));
            Check(Math.Abs(rows[index].ActualHeight - before[index]) > 15 && Math.Abs(rows[2 - index * 2].ActualHeight - before[2 - index * 2]) < 2,
                name + " resizes its adjacent sections without changing the third");
        }
        var clampFrom = Screen(Field<Grid>(_window, "NavigationDivider"));
        var bottom = Screen(hosts[SidebarSection.Navigation], .98);
        await Drag(clampFrom, bottom);
        Check(Math.Abs(rows[2].ActualHeight - rows[2].MinHeight) < 2 && Field<StackPanel>(_window, "SystemSection").ActualHeight <= hosts[SidebarSection.Navigation].ActualHeight + 1,
            "navigation stays large enough for every visible icon at divider limit");
        var navFrom = Screen(Field<Button>(_window, "QuickAccessButton"));
        var navTo = Screen(Field<Button>(_window, "HomeButton"), .75);
        await Drag(navFrom, navTo);
        Check(settings.NavigationOrder.Last() == "navigation:quick-access", "physical navigation drag reorders and saves icons");
        await Task.Delay(250);
        await Drag(Screen(Field<Button>(_window, "AccountsButton")), Screen(Field<ToggleButton>(_window, "AlwaysOnTopButton"), .75));
        Check(settings.ToolOrder.IndexOf("accounts") == settings.ToolOrder.IndexOf("top") + 1, "physical tool button drag reorders icons");
        await Task.Delay(250);
        await Drag(Screen(Field<ToggleButton>(_window, "AlwaysOnTopButton")), Screen(Field<Button>(_window, "SettingsButton"), .75));
        Check(settings.ToolOrder.Last() == "top" && Field<ToggleButton>(_window, "AlwaysOnTopButton").IsChecked != true &&
            Field<StackPanel>(_window, "FunctionSection").Children.Last() == Field<Button>(_window, "MoreButton"),
            "physical toggle tool drag does not activate it and keeps More fixed last");
        settings.SidebarLayoutLocked = true;
        Call("ApplyBookmarkSectionLayout");
        Call("RefreshPinnedBookmarks");
        await Task.Delay(300);
        var pinned = Field<StackPanel>(_window, "PinnedBookmarksPanel");
        Check(!Field<Button>(_window, "HomeButton").CanDrag && !Field<Button>(_window, "SettingsButton").CanDrag &&
            !Field<Grid>(_window, "NavigationDivider").IsHitTestVisible && pinned.Children.OfType<Border>().All(button => button.CanDrag),
            "layout lock disables tools, navigation and dividers while preserving bookmark dragging");
        var bookmarkButtons = pinned.Children.OfType<Border>().ToArray();
        var firstId = settings.Bookmarks[0].Id;
        await Drag(Screen(bookmarkButtons[0]), Screen(bookmarkButtons[1], .75));
        Check(settings.Bookmarks.Last().Id == firstId, "physical bookmark reorder remains available under layout lock");
        settings.BookmarkDragReorderEnabled = false;
        Call("RefreshPinnedBookmarks");
        Check(pinned.Children.OfType<Border>().All(button => !button.CanDrag && !button.AllowDrop), "independent bookmark switch disables bookmark sorting");
        settings.SidebarLayoutLocked = false;
        Call("ApplyBookmarkSectionLayout");
        Check(Field<Button>(_window, "HomeButton").CanDrag && pinned.Children.OfType<Border>().All(button => !button.CanDrag), "unlocking sidebar preserves bookmark sorting preference");
        settings.SidebarWidth = 100;
        _window.AppWindow.Resize(new Windows.Graphics.SizeInt32(800, 200));
        Call("ApplyAppearance");
        root.UpdateLayout();
        await Task.Delay(200);
        Check(hosts[SidebarSection.Navigation].ActualHeight >= 214 && Field<StackPanel>(_window, "SystemSection").ActualHeight <= hosts[SidebarSection.Navigation].ActualHeight + 1,
            "minimum window height protects navigation at maximum sidebar scale");
        await AppServices.Settings.SaveAsync();
        var reload = new SettingsService(AppServices.ConfigurationDirectory);
        await reload.LoadAsync();
        Check(reload.Current.NavigationOrder.SequenceEqual(settings.NavigationOrder) && reload.Current.SidebarSectionWeights.All(pair => Math.Abs(pair.Value - settings.SidebarSectionWeights[pair.Key]) < .000001) &&
            !reload.Current.BookmarkDragReorderEnabled, "navigation order, three section sizes and independent bookmark switch survive reload");
        var options = new SettingsWindow(settings, _window.AppWindow, _ => Task.CompletedTask, () => Task.CompletedTask, () => null);
        try
        {
            options.Activate();
            await Task.Delay(250);
            bool Within(FrameworkElement child, FrameworkElement parent)
            {
                for (DependencyObject? node = child; node is not null; node = Microsoft.UI.Xaml.Media.VisualTreeHelper.GetParent(node))
                    if (node == parent) return true;
                return false;
            }
            var sidebarGroup = Field<Border>(options, "SidebarGroup");
            var bookmarkGroup = Field<Border>(options, "BookmarksGroup");
            var orderBox = Field<ComboBox>(options, "SidebarOrderBox");
            var layoutLock = Field<ToggleSwitch>(options, "SidebarLayoutLockedBox");
            var bookmarkDrag = Field<ToggleSwitch>(options, "BookmarkDragReorderBox");
            Check(orderBox.Items.Count == 6 && Within(orderBox, sidebarGroup) && Within(layoutLock, sidebarGroup) &&
                Within(Field<Slider>(options, "SidebarWidthSlider"), sidebarGroup) && Within(bookmarkDrag, bookmarkGroup),
                "sidebar controls and independent bookmark drag toggle appear in their requested categories");
            orderBox.SelectedIndex = 4;
            layoutLock.IsOn = true;
            bookmarkDrag.IsOn = true;
            Field<TextBox>(options, "HomeUrlBox").Text = "https://example.test/";
            await (Task)typeof(SettingsWindow).GetMethod("ApplySettingsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(options, [false])!;
            Check(settings.SidebarSectionOrder.SequenceEqual(orders[4]) && settings.SidebarLayoutLocked && settings.BookmarkDragReorderEnabled,
                "settings UI applies section order and both independent switches");
            typeof(SettingsWindow).GetMethod("NavigationButton_OnClick", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(options,
                [new Button { Tag = "Sidebar" }, new RoutedEventArgs()]);
            await Task.Delay(250);
            var bitmap = new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();
            await bitmap.RenderAsync((FrameworkElement)options.Content);
            var path = Path.Combine(AppServices.ConfigurationDirectory, "sidebar-settings.png");
            File.WriteAllBytes(path, []);
            var file = await Windows.Storage.StorageFile.GetFileFromPathAsync(path);
            using var stream = await file.OpenAsync(Windows.Storage.FileAccessMode.ReadWrite);
            var encoder = await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId, stream);
            using var reader = Windows.Storage.Streams.DataReader.FromBuffer(await bitmap.GetPixelsAsync());
            var pixels = new byte[reader.UnconsumedBufferLength]; reader.ReadBytes(pixels);
            encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8, Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,
                (uint)bitmap.PixelWidth, (uint)bitmap.PixelHeight, 96, 96, pixels);
            await encoder.FlushAsync();
            Console.WriteLine("IMAGE: " + path);
        }
        finally { options.Close(); }
        Console.WriteLine("All sidebar layout checks passed.");
    }
}
