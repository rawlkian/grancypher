using System.Reflection;
using System.Runtime.InteropServices.WindowsRuntime;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Automation.Provider;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics.Imaging;
using Windows.Storage;

namespace GranblueBrowser;
public sealed partial class App : Application
{
    public App() { InitializeComponent(); }
    private static void Check(bool value, string text) { if (!value) throw new InvalidOperationException(text);Console.WriteLine("PASS: " + text); }
    private static T Field<T>(object owner, string name) => (T)owner.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public)!.GetValue(owner)!;
    private static void Invoke(Button button) => ((IInvokeProvider)new ButtonAutomationPeer(button).GetPattern(PatternInterface.Invoke)).Invoke();
    private static IEnumerable<DependencyObject> Tree(DependencyObject root)
    {
        yield return root;
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++) foreach (var child in Tree(VisualTreeHelper.GetChild(root, i))) yield return child;
    }
    private static async Task SaveImage(FrameworkElement root, string path)
    {
        var bitmap = new RenderTargetBitmap();await bitmap.RenderAsync(root);
        var pixels = await bitmap.GetPixelsAsync();var file = await StorageFile.GetFileFromPathAsync(path);
        using var stream = await file.OpenAsync(FileAccessMode.ReadWrite);
        var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
        encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied, (uint)bitmap.PixelWidth, (uint)bitmap.PixelHeight, 96, 96, pixels.ToArray());
        await encoder.FlushAsync();
    }
    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
        Window? owner = null;ProfileManagerWindow? manager = null;
        try
        {
            await AppServices.Settings.LoadAsync();AppServices.Settings.Current.ColorMode = ColorMode.Light;
            var current = AppServices.Profiles.CreateNamedProfile("主账号", AppLanguage.SimplifiedChinese);
            var running = AppServices.Profiles.CreateNamedProfile("远征账号", AppLanguage.SimplifiedChinese);
            foreach (var name in new[] { "测试账号 A", "测试账号 B", "很长的用户配置名称 · GBF" }) AppServices.Profiles.CreateNamedProfile(name, AppLanguage.SimplifiedChinese);
            AppServices.ProfileName = current;
            using var currentLease = AppServices.Profiles.AcquireLease(current);
            using var otherLease = AppServices.Profiles.AcquireLease(running);
            owner = new Window { Content = new Grid() };owner.Activate();
            var launched = new List<string>();manager = new ProfileManagerWindow(owner.AppWindow, launched.Add);manager.Activate();
            await Task.Delay(700);
            var choices = Field<Dictionary<string, CheckBox>>(manager, "_choices");
            var selectAll = Field<CheckBox>(manager, "SelectAllBox");selectAll.IsChecked = true;
            Check(choices.Values.Count(check => check.IsChecked == true) == 3, "select all selects every eligible profile");
            Check(!choices[current].IsEnabled && !choices[running].IsEnabled && !choices[ProfileService.DefaultProfile].IsEnabled,
                "running, current and initial profiles are protected in the native UI");
            selectAll.IsChecked = false;
            Check(choices.Values.All(check => check.IsChecked != true), "deselect all clears the complete selection");
            var root = Field<Grid>(manager, "RootGrid");
            var output = Path.GetFullPath(Path.Combine(Environment.CurrentDirectory, "artifacts", "profile-manager-probe"));Directory.CreateDirectory(output);
            var image = Path.Combine(output, "light.png");File.WriteAllBytes(image, []);await SaveImage(root, image);
            AppServices.Settings.Current.ColorMode = ColorMode.Dark;manager.RefreshAppearance();await Task.Delay(200);
            image = Path.Combine(output, "dark.png");File.WriteAllBytes(image, []);await SaveImage(root, image);
            AppServices.Settings.Current.ColorMode = ColorMode.Light;AppServices.Settings.Current.Language = AppLanguage.English;manager.RefreshAppearance();
            typeof(ProfileManagerWindow).GetMethod("RefreshProfiles", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(manager, null);await Task.Delay(200);
            image = Path.Combine(output, "english.png");File.WriteAllBytes(image, []);await SaveImage(root, image);
            AppServices.Settings.Current.Language = AppLanguage.SimplifiedChinese;manager.RefreshAppearance();
            typeof(ProfileManagerWindow).GetMethod("CreateButton_OnClick", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(manager, [null, new RoutedEventArgs()]);await Task.Delay(300);
            var dialog = VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot).SelectMany(popup => Tree(popup.Child)).OfType<ContentDialog>().First();
            var createName = ((StackPanel)dialog.Content).Children.OfType<TextBox>().First();
            createName.Text = " 主账号 ";
            var primary = Tree(dialog).OfType<Button>().First(button => button.Name == "PrimaryButton");Invoke(primary);await Task.Delay(100);
            Check(launched.Count == 0 && AppServices.Profiles.List().Count == 6 &&
                ((StackPanel)dialog.Content).Children.OfType<TextBlock>().Any(text => text.Text == "该账户配置已存在。"),
                "duplicate name stays in the add dialog without creating or launching another profile");
            createName.Text = "新增自动启动测试";Invoke(primary);await Task.Delay(450);
            Check(launched.Count == 1 && AppServices.Profiles.DisplayName(launched[0]) == "新增自动启动测试",
                "creating a profile from the real manager dialog immediately calls launch with its stable identity");
            AppServices.Profiles.SetStartupProfile(current);manager.RefreshAppearance();
            Check(AppServices.Profiles.StartupProfileName == current && Tree(root).OfType<TextBlock>().Count(text => text.Text == "默认启动") == 1,
                "native profile manager refreshes default badges after an active profile becomes the startup default");
            var originalDirectory = AppServices.Profiles.ProfileDirectory(current);
            var rename = (Task)typeof(ProfileManagerWindow).GetMethod("RenameAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(manager, [current])!;
            await Task.Delay(250);
            dialog = VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot).SelectMany(popup => Tree(popup.Child)).OfType<ContentDialog>().First();
            var renameName = ((StackPanel)dialog.Content).Children.OfType<TextBox>().First();
            renameName.Text = "远征账号";
            Invoke(Tree(dialog).OfType<Button>().First(button => button.Name == "PrimaryButton"));await Task.Delay(100);
            Check(!rename.IsCompleted && AppServices.Profiles.DisplayName(current) == "主账号" &&
                ((StackPanel)dialog.Content).Children.OfType<TextBlock>().Any(text => text.Text == "该账户配置已存在。"),
                "duplicate rename shows an inline error and preserves the existing name");
            renameName.Text = "主账号已重命名";
            Invoke(Tree(dialog).OfType<Button>().First(button => button.Name == "PrimaryButton"));await rename;
            Check(AppServices.Profiles.DisplayName(current) == "主账号已重命名" && AppServices.Profiles.ProfileDirectory(current) == originalDirectory &&
                AppServices.Profiles.StartupProfileName == current, "native rename dialog preserves data and the selected default identity");
            choices = Field<Dictionary<string, CheckBox>>(manager, "_choices");
            var deleteIds = choices.Where(pair => pair.Value.IsEnabled).Take(3).Select(pair => pair.Key).ToArray();
            var nestedCache = Path.Combine(AppServices.Profiles.ProfileDirectory(deleteIds[0]), "Cache");
            Directory.CreateDirectory(nestedCache);File.WriteAllText(Path.Combine(nestedCache, "sentinel"), "test cache");
            var nestedSettings = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(AppServices.Profiles.SettingsPath(deleteIds[0])))!;
            nestedSettings["CacheDirectory"] = nestedCache;
            File.WriteAllText(AppServices.Profiles.SettingsPath(deleteIds[0]), nestedSettings.ToJsonString());
            var sharedCache = Path.Combine(AppServices.TestRoot, "SharedDeletionCache");
            Directory.CreateDirectory(sharedCache);File.WriteAllText(Path.Combine(sharedCache, "sentinel"), "keep shared cache");
            foreach (var id in deleteIds.Skip(1))
            {
                var sharedSettings = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(AppServices.Profiles.SettingsPath(id)))!;
                sharedSettings["CacheDirectory"] = sharedCache;
                File.WriteAllText(AppServices.Profiles.SettingsPath(id), sharedSettings.ToJsonString());
            }
            foreach (var id in deleteIds) choices[id].IsChecked = true;
            Invoke(Field<Button>(manager, "DeleteSelectedButton"));await Task.Delay(250);
            dialog = VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot).SelectMany(popup => Tree(popup.Child)).OfType<ContentDialog>().First();
            var cacheChoice = Tree(dialog).OfType<CheckBox>().Single();
            Check(cacheChoice.IsChecked == false, "batch deletion keeps caches unless explicitly selected");
            cacheChoice.IsChecked = true;
            Invoke(Tree(dialog).OfType<Button>().First(button => button.Name == "PrimaryButton"));await Task.Delay(400);
            Check(deleteIds.All(id => !AppServices.Profiles.List().Contains(id)) && AppServices.Profiles.List().Contains(current),
                "confirmed batch deletion removes all selected inactive profiles and preserves the current profile");
            Check(!Directory.Exists(nestedCache) && File.ReadAllText(Path.Combine(sharedCache, "sentinel")) == "keep shared cache",
                "batch deletion removes opted-in nested exclusive cache while preserving shared cache");
            Console.WriteLine("Screenshots: " + output);Console.WriteLine("Temporary data: " + AppServices.TestRoot);
        }
        catch (Exception ex) { Console.WriteLine(ex);Environment.ExitCode = 1; }
        finally { manager?.Close();owner?.Close();Exit(); }
    }
}
