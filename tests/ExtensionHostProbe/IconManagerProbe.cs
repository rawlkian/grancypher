using System.Reflection;
using System.Text.Json;
using System.Runtime.InteropServices.WindowsRuntime;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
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
    private async Task RunIconManagerProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, WindowWidth = 800, WindowHeight = 1050,
            HiddenTools = ["navigation:back"], Language = AppLanguage.SimplifiedChinese
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        var root = Field<Grid>(_window, "RootGrid");
        var settings = AppServices.Settings.Current;
        await Until(() => Task.FromResult(root.XamlRoot is not null && root.ActualHeight > 0));
        void Check(bool condition, string description)
        {
            if (!condition) throw new Exception(description);
            Console.WriteLine("PASS: " + description);
        }
        object? Call(string method) => typeof(MainWindow).GetMethod(method, BindingFlags.NonPublic | BindingFlags.Instance)!.Invoke(_window, null);
        IEnumerable<DependencyObject> Nodes(DependencyObject node)
        {
            yield return node;
            for (var index = 0; index < VisualTreeHelper.GetChildrenCount(node); index++)
                foreach (var child in Nodes(VisualTreeHelper.GetChild(node, index))) yield return child;
        }
        ContentDialog? FindDialog() => VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot)
            .SelectMany(popup => Nodes(popup.Child)).OfType<ContentDialog>().FirstOrDefault();
        async Task<(Task Completion, ContentDialog Dialog, IconManagerPanel Panel)> Open()
        {
            var completion = (Task)Call("ShowToolManagerAsync")!;
            await Until(() => Task.FromResult(FindDialog() is { Content: IconManagerPanel }));
            await Task.Delay(250);
            var dialog = FindDialog()!;
            return (completion, dialog, (IconManagerPanel)dialog.Content);
        }
        void Invoke(Button button)
        {
            var peer = FrameworkElementAutomationPeer.CreatePeerForElement(button);
            ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
        }
        void DialogButton(ContentDialog dialog, string name) => Invoke(Nodes(dialog).OfType<Button>().First(button => button.Name == name));
        async Task Capture(ContentDialog dialog, string name)
        {
            var bitmap = new RenderTargetBitmap();
            await bitmap.RenderAsync(dialog);
            var file = await StorageFile.GetFileFromPathAsync(Path.GetFullPath(Path.Combine(AppServices.ConfigurationDirectory, name)));
            using var stream = await file.OpenAsync(FileAccessMode.ReadWrite);
            var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
            encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied,
                (uint)bitmap.PixelWidth, (uint)bitmap.PixelHeight, 96, 96, (await bitmap.GetPixelsAsync()).ToArray());
            await encoder.FlushAsync();
            Console.WriteLine("IMAGE: " + file.Path);
        }
        // Create only test images in this dedicated profile.
        foreach (var name in new[] { "icons-light.png", "icons-tools.png", "icons-dark.png", "icons-japanese.png", "icons-compact.png" })
            File.WriteAllBytes(Path.Combine(AppServices.ConfigurationDirectory, name), []);
        Call("LayoutToolButtons");
        Check(Field<Button>(_window, "BackButton").Visibility == Visibility.Collapsed, "navigation visibility restored on startup");
        var first = await Open();
        Check(first.Panel.Choices.Count == 9 && !first.Panel.Choices["navigation:back"].IsOn, "all four navigation buttons and five tools are manageable");
        await Capture(first.Dialog, "icons-light.png");
        var tabs = Nodes(first.Panel).OfType<Pivot>().Single();
        tabs.SelectedIndex = 1;
        await Task.Delay(650);
        await Capture(first.Dialog, "icons-tools.png");
        foreach (var choice in first.Panel.Choices.Values) choice.IsOn = false;
        DialogButton(first.Dialog, "CloseButton");
        await first.Completion;
        Check(settings.HiddenTools.SequenceEqual(new[] { "navigation:back" }) && Field<Button>(_window, "HomeButton").Visibility == Visibility.Visible,
            "cancel discards visibility edits");
        var second = await Open();
        foreach (var choice in second.Panel.Choices.Values) choice.IsOn = false;
        DialogButton(second.Dialog, "PrimaryButton");
        await second.Completion;
        Check(Field<StackPanel>(_window, "SystemSection").Visibility == Visibility.Collapsed && Field<Grid>(_window, "NavigationDivider").Visibility == Visibility.Collapsed,
            "all navigation icons hidden also removes the section and divider");
        var actions = (IEnumerable<MenuFlyoutItemBase>)Call("HiddenToolActions")!;
        Check(!actions.Any() && Field<Button>(_window, "MoreButton").Visibility == Visibility.Visible,
            "hidden navigation and tools do not appear in More; manager remains accessible");
        var restored = new SettingsService(AppServices.ConfigurationDirectory);
        await restored.LoadAsync();
        Check(restored.Current.HiddenTools.Count == 9, "all visibility choices persist");
        settings.ColorMode = ColorMode.Dark;
        AppearanceService.Apply(settings, root);
        var dark = await Open();
        await Capture(dark.Dialog, "icons-dark.png");
        Invoke(Nodes(dark.Panel).OfType<Button>().Single(button => AutomationProperties.GetAutomationId(button) == "icon-manager:show-all"));
        Check(dark.Panel.Choices.Values.All(choice => choice.IsOn), "show all restores the complete draft");
        DialogButton(dark.Dialog, "PrimaryButton");
        await dark.Completion;
        Check(settings.HiddenTools.Count == 0 && Field<StackPanel>(_window, "SystemSection").Visibility == Visibility.Visible,
            "saving show all restores the navigation section");
        settings.Language = AppLanguage.Japanese;
        settings.ColorMode = ColorMode.Light;
        AppearanceService.Apply(settings, root);
        var japanese = await Open();
        await Capture(japanese.Dialog, "icons-japanese.png");
        DialogButton(japanese.Dialog, "CloseButton");
        await japanese.Completion;
        settings.Language = AppLanguage.English;
        _window.AppWindow.Resize(new Windows.Graphics.SizeInt32(567, 740));
        await Task.Delay(300);
        var compact = await Open();
        await Capture(compact.Dialog, "icons-compact.png");
        var footer = ((Grid)compact.Panel.Content).Children.OfType<Border>().Single();
        var footerBottom = footer.TransformToVisual(compact.Panel).TransformPoint(new Windows.Foundation.Point(0, footer.ActualHeight)).Y;
        Check(footerBottom <= compact.Panel.ActualHeight + 1 && compact.Panel.ActualWidth <= root.ActualWidth,
            "compact English layout keeps help text and actions inside the dialog");
        var compactTabs = Nodes(compact.Panel).OfType<Pivot>().Single();
        var list = (ScrollViewer)((PivotItem)compactTabs.SelectedItem).Content;
        Check(list.ViewportHeight >= ((StackPanel)list.Content).Children.OfType<Border>().First().ActualHeight,
            "compact dialog displays a complete icon card without help text crowding it out");
        DialogButton(compact.Dialog, "CloseButton");
        await compact.Completion;
        // Overflow remains available, but manual hiding must exclude the action.
        var host = Field<ScrollViewer>(_window, "FunctionSectionHost");
        host.Height = 30;
        await Task.Delay(200);
        Call("LayoutToolButtons");
        Check(((IEnumerable<MenuFlyoutItemBase>)Call("HiddenToolActions")!).Any(), "visible tools that overflow remain in More");
        settings.HiddenTools.Add("fit");
        Call("LayoutToolButtons");
        Check(!((IEnumerable<MenuFlyoutItemBase>)Call("HiddenToolActions")!).OfType<MenuFlyoutItem>().Any(item => item.Text == "重新适配游戏画面"),
            "manual hiding excludes an overflowed tool from More");
        Console.WriteLine("All icon manager checks passed.");
    }
}
