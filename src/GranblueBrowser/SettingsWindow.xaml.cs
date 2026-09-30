using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.Web.WebView2.Core;
using Windows.Storage.Pickers;
using WinRT.Interop;
using Windows.Graphics;
using Windows.UI;
using Windows.System;

namespace GranblueBrowser;

public sealed partial class SettingsWindow : Window
{
    private readonly AppSettings _settings;
    private readonly OverlappedPresenter? _presenter;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private PointInt32 _dragStartWindow;
    private static readonly (string Name, string Hex)[] AccentPresets =
    [
        ("海蓝", "#338FC1"), ("薄荷蓝", "#62B3C7"), ("青绿", "#60B69E"),
        ("晴空", "#779ED3"), ("淡紫", "#A18BCB"), ("樱粉", "#D995AC")
    ];
    private bool _settingAccent;
    private bool _changingExtensions;
    private readonly List<UserScriptEntry> _userScripts = [];
    private readonly List<BookmarkShortcutEntry> _bookmarkShortcuts = [];
    private readonly Func<CoreWebView2Profile?> _getExtensionProfile;
    private string T(string source) => LocalizationService.Translate(source, _settings.Language);

    public SettingsWindow(AppSettings settings, AppWindow owner,
        Func<CoreWebView2BrowsingDataKinds?, Task> clearBrowserData, Func<Task> reloadIgnoringCache,
        Func<CoreWebView2Profile?> getExtensionProfile)
    {
        InitializeComponent();
        _settings = settings;
        _clearBrowserData = clearBrowserData;
        _reloadIgnoringCache = reloadIgnoringCache;
        _getExtensionProfile = getExtensionProfile;
        Title = "Grancypher · 设置";
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: false);
        _presenter?.IsMaximizable = false;
        var workArea = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Primary).WorkArea;
        var scale = settings.HighDpiOptimizationEnabled
            ? WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this)) : 1;
        var windowWidth = Math.Min((int)Math.Ceiling(1050 * scale), Math.Max(1, workArea.Width - 24));
        var windowHeight = Math.Min((int)Math.Ceiling(780 * scale), Math.Max(1, workArea.Height - 24));
        AppWindow.Resize(new SizeInt32(windowWidth, windowHeight));
        AppWindow.Move(new PointInt32(
            Math.Clamp(owner.Position.X + (owner.Size.Width - windowWidth) / 2,
                workArea.X, workArea.X + workArea.Width - windowWidth),
            Math.Clamp(owner.Position.Y + (owner.Size.Height - windowHeight) / 2,
                workArea.Y, workArea.Y + workArea.Height - windowHeight)));

        HomeUrlBox.Text = settings.HomeUrl;
        LanguageBox.SelectedIndex = (int)settings.Language;
        ProxyModeBox.SelectedIndex = (int)settings.ProxyMode;
        ManualProxyBox.Text = settings.ManualProxy;
        PacUrlBox.Text = settings.PacUrl;
        OpacitySlider.Value = settings.WindowOpacity;
        HighDpiOptimizationBox.IsChecked = settings.HighDpiOptimizationEnabled;
        SidebarSideBox.SelectedIndex = settings.SidebarOnLeft ? 1 : 0;
        BookmarkBarModeBox.SelectedIndex = (int)settings.BookmarkBarMode;
        BookmarkOrderBox.SelectedIndex = settings.BookmarksAboveTools ? 0 : 1;
        BookmarkFloatSideBox.SelectedIndex = (int)settings.BookmarkFloatSide;
        BookmarkFloatDisplayBox.SelectedIndex = (int)settings.BookmarkFloatDisplay;
        BookmarkFloatShowIconsBox.IsChecked = settings.BookmarkFloatShowIcons;
        BookmarkFloatSurfaceTransparencySlider.Value = Math.Clamp(settings.BookmarkFloatSurfaceTransparency, 0, 1);
        BookmarkFloatSurfaceTransparencyText.Text = $"{BookmarkFloatSurfaceTransparencySlider.Value:P0}";
        BookmarkFloatDockedBox.IsOn = settings.BookmarkFloatDocked;
        BookmarkFloatDragEnabledBox.IsOn = settings.BookmarkFloatDragHandleEnabled;
        BookmarkFloatDragPositionBox.SelectedIndex = settings.BookmarkFloatDragHandleOnTop ? 1 : 0;
        UpdateBookmarkOptions();
        ColorModeBox.SelectedIndex = (int)settings.ColorMode;
        SurfaceModeBox.SelectedIndex = SurfaceModeToIndex(settings.SurfaceMode);
        MaterialStrengthSlider.Value = Math.Clamp(settings.MaterialStrength, 0, 1);
        AccentColorBox.Text = settings.AccentColor;
        AccentColorPicker.Color = Windows.UI.Color.FromArgb(255,
            Convert.ToByte(settings.AccentColor.Substring(1, 2), 16),
            Convert.ToByte(settings.AccentColor.Substring(3, 2), 16),
            Convert.ToByte(settings.AccentColor.Substring(5, 2), 16));
        BuildAccentPresets();
        ShowCustomAccent(!AccentPresets.Any(x => x.Hex.Equals(settings.AccentColor, StringComparison.OrdinalIgnoreCase)));
        RefreshTarouSettings();
        AppServices.Extensions.Changed += OnExtensionsChanged;
        Closed += (_, _) => AppServices.Extensions.Changed -= OnExtensionsChanged;
        _userScripts.AddRange(settings.UserScripts.Select(s => new UserScriptEntry
        {
            Id = s.Id, Name = s.Name, Version = s.Version, Enabled = s.Enabled,
            Address = s.Address, Source = s.Source,
            Requires = (s.Requires ?? []).Select(x => new UserScriptRequire { Address = x.Address, Source = x.Source }).ToList(),
            Resources = (s.Resources ?? []).Select(x => new UserScriptResource
            { Name = x.Name, Address = x.Address, ContentType = x.ContentType, Base64 = x.Base64 }).ToList()
        }));
        RefreshUserScripts();
        BackKeyBox.Text = settings.BackKey;
        ForwardKeyBox.Text = settings.ForwardKey;
        ReloadKeyBox.Text = settings.ReloadKey;
        HomeKeyBox.Text = settings.HomeKey;
        IncreaseOpacityKeyBox.Text = settings.IncreaseOpacityKey;
        DecreaseOpacityKeyBox.Text = settings.DecreaseOpacityKey;
        ToggleTransparencyKeyBox.Text = settings.ToggleTransparencyKey;
        BossKeyBox.Text = settings.BossKey;
        _bookmarkShortcuts.AddRange(settings.BookmarkShortcuts.Select(x => new BookmarkShortcutEntry
        {
            Id = x.Id, Gesture = x.Gesture, BookmarkId = x.BookmarkId
        }));
        RefreshBookmarkShortcutRows();
        foreach (var box in ShortcutBoxes())
        {
            box.KeyDown += ShortcutBox_OnKeyDown;
            box.PointerPressed += ShortcutBox_OnPointerPressed;
        }
        LocalCacheEnabledBox.IsOn = settings.LocalCacheEnabled;
        ProgramDataDirectoryBox.Text = string.IsNullOrWhiteSpace(settings.ProgramDataDirectory)
            ? AppServices.DefaultDataDirectory : settings.ProgramDataDirectory;
        if (AppServices.DataMigrationError is { } migrationError)
            DataDirectoryHint.Text = "上次迁移未完成：" + migrationError;
        else if (!ProgramDataDirectoryBox.Text.Equals(AppServices.CurrentDataDirectory, StringComparison.OrdinalIgnoreCase))
            DataDirectoryHint.Text = "当前仍使用 " + AppServices.CurrentDataDirectory + "；关闭全部 Grancypher 窗口并重启后迁移。";
        UpdateProxyBox();
        AppearanceService.ApplyBackdrop(this, settings);
        AppearanceService.Apply(settings, RootGrid);
        UpdateMaterialPreview();
        LocalizationService.Apply(RootGrid, settings.Language);
        RootGrid.Loaded += (_, _) => LocalizationService.Apply(RootGrid, _settings.Language);
    }

    public event Func<bool, Task>? SettingsSaved;
    public event Action? WelcomeRequested;
    public void SetAlwaysOnTop(bool enabled)
    {
        if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
    }
    private readonly Func<CoreWebView2BrowsingDataKinds?, Task> _clearBrowserData;
    private readonly Func<Task> _reloadIgnoringCache;

    private BrowserExtensionEntry? TarouEntry => _settings.Extensions.FirstOrDefault(
        x => x.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase));

    private void OnExtensionsChanged() => DispatcherQueue.TryEnqueue(RefreshTarouSettings);

    private void RefreshTarouSettings()
    {
        var scrollOffset = SettingsScrollViewer?.VerticalOffset ?? 0;
        var entry = TarouEntry;
        var folderReady = entry is not null &&
                          !string.IsNullOrWhiteSpace(entry.FolderPath) &&
                          File.Exists(Path.Combine(entry.FolderPath, "manifest.json")) &&
                          File.Exists(Path.Combine(entry.FolderPath, "src", "views", "sidePanel", "main.html"));
        var wasChanging = _changingExtensions;
        _changingExtensions = true;
        TarouEnabledBox.IsChecked = folderReady && entry!.Enabled;
        _changingExtensions = wasChanging;
        TarouEnabledBox.IsEnabled = folderReady;
        RemoveTarouButton.IsEnabled = entry is not null;
        TarouVersionText.Text = entry is null ? "未安装" : $"版本 {entry.Version}";
        TarouFolderText.Text = entry is null ? "尚未选择太郎文件夹" :
            folderReady ? entry.FolderPath : "太郎文件夹不可用，请重新选择";
        RestoreScrollOffset(scrollOffset);
    }

    private async void TarouEnabledBox_OnChecked(object sender, RoutedEventArgs e) =>
        await ChangeTarouEnabledAsync(true);

    private async void TarouEnabledBox_OnUnchecked(object sender, RoutedEventArgs e) =>
        await ChangeTarouEnabledAsync(false);

    private async Task ChangeTarouEnabledAsync(bool enabled)
    {
        if (TarouEntry is { } entry)
            await ChangeExtensionEnabledAsync(entry, TarouEnabledBox, enabled);
    }

    private async Task ChangeExtensionEnabledAsync(BrowserExtensionEntry entry, CheckBox box, bool enabled)
    {
        if (_changingExtensions || entry.Enabled == enabled) return;
        var scrollOffset = SettingsScrollViewer.VerticalOffset;
        _changingExtensions = true;
        try
        {
            await AppServices.Extensions.SetEnabledAsync(_getExtensionProfile(), entry, enabled);
            ExtensionStatusText.Text = enabled ? $"已启用 {entry.Name}" : $"已禁用 {entry.Name}";
        }
        catch (Exception ex)
        {
            box.IsChecked = entry.Enabled;
            ExtensionStatusText.Text = $"切换失败：{ex.Message}";
        }
        finally
        {
            _changingExtensions = false;
            // Extension changes also queue a settings refresh; restore the view after it.
            await Task.Delay(50);
            RestoreScrollOffset(scrollOffset);
        }
    }

    private async void ChooseTarouFolderButton_OnClick(object sender, RoutedEventArgs e)
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var folder = await picker.PickSingleFolderAsync();
        if (folder is null) return;
        try
        {
            var entry = await AppServices.Extensions.SetTarouFolderAsync(_getExtensionProfile(), folder.Path);
            ExtensionStatusText.Text = $"太郎 {entry.Version} 已就绪";
        }
        catch (Exception ex) { ExtensionStatusText.Text = $"选择失败：{ex.Message}"; }
    }

    private async void RemoveTarouButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (TarouEntry is { } entry) await RemoveExtensionAsync(entry);
    }

    private async Task RemoveExtensionAsync(BrowserExtensionEntry entry)
    {
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, Title = T("移除插件？"),
            Content = $"将从浏览器配置和当前 WebView2 资料中移除“{entry.Name}”。原插件文件夹不会删除。",
            PrimaryButtonText = T("移除"), CloseButtonText = T("取消"), DefaultButton = ContentDialogButton.Close
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        try
        {
            await AppServices.Extensions.RemoveAsync(_getExtensionProfile(), entry);
            ExtensionStatusText.Text = "插件已移除，原文件夹未删除。";
        }
        catch (Exception ex) { ExtensionStatusText.Text = $"移除失败：{ex.Message}"; }
    }

    private void NavigationButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string section }) return;
        var target = section switch
        {
            "General" => GeneralGroup,
            "Connection" => ConnectionGroup,
            "Appearance" => AppearanceGroup,
            "Bookmarks" => BookmarksGroup,
            "Extensions" => ExtensionsGroup,
            "UserScripts" => UserScriptsGroup,
            "Shortcuts" => ShortcutsGroup,
            "Privacy" => PrivacyGroup,
            _ => null
        };
        target?.StartBringIntoView();
    }

    private void BookmarkOptions_OnChanged(object sender, SelectionChangedEventArgs e) => UpdateBookmarkOptions();

    private void UpdateBookmarkOptions()
    {
        if (IntegratedBookmarkOptions is null || FloatingBookmarkOptions is null ||
            BookmarkFloatShowIconsBox is null) return;
        var floating = BookmarkBarModeBox.SelectedIndex == 1;
        IntegratedBookmarkOptions.Visibility = floating ? Visibility.Collapsed : Visibility.Visible;
        FloatingBookmarkOptions.Visibility = floating ? Visibility.Visible : Visibility.Collapsed;
        BookmarkFloatShowIconsBox.IsEnabled = BookmarkFloatDisplayBox.SelectedIndex == 1;
    }

    private void ProxyModeBox_OnSelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateProxyBox();
    private void ColorModeBox_OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (AccentColorBox is not null) AccentColorBox.IsEnabled = ColorModeBox.SelectedIndex == 0;
        if (AccentColorPicker is not null) AccentColorPicker.IsEnabled = ColorModeBox.SelectedIndex == 0;
        if (AccentPresetPanel is not null)
            foreach (var button in AccentPresetPanel.Children.OfType<Button>()) button.IsEnabled = ColorModeBox.SelectedIndex == 0;
        if (CustomAccentButton is not null) CustomAccentButton.IsEnabled = ColorModeBox.SelectedIndex == 0;
    }

    private void BuildAccentPresets()
    {
        AccentPresetPanel.Children.Clear();
        foreach (var (name, hex) in AccentPresets)
        {
            var button = new Button
            {
                Width = 30, Height = 30, MinWidth = 30, MinHeight = 30, Padding = new Thickness(0),
                CornerRadius = new CornerRadius(15),
                Background = new SolidColorBrush(ParseColor(hex)),
                BorderBrush = new SolidColorBrush(hex.Equals(AccentColorBox.Text, StringComparison.OrdinalIgnoreCase)
                    ? Color.FromArgb(255, 28, 61, 79) : Color.FromArgb(255, 225, 234, 239)),
                BorderThickness = new Thickness(2), Tag = hex,
                IsEnabled = ColorModeBox.SelectedIndex == 0
            };
            ToolTipService.SetToolTip(button, name);
            button.Click += (_, _) =>
            {
                _settingAccent = true;
                AccentColorBox.Text = hex;
                AccentColorPicker.Color = ParseColor(hex);
                _settingAccent = false;
                ShowCustomAccent(false);
                BuildAccentPresets();
            };
            AccentPresetPanel.Children.Add(button);
        }
    }

    private static Color ParseColor(string hex) => Color.FromArgb(255,
        Convert.ToByte(hex.Substring(1, 2), 16), Convert.ToByte(hex.Substring(3, 2), 16), Convert.ToByte(hex.Substring(5, 2), 16));

    private void CustomAccentButton_OnClick(object sender, RoutedEventArgs e) => ShowCustomAccent(true);

    private void ShowCustomAccent(bool show)
    {
        AccentColorBox.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        AccentColorPicker.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
    }

    private void SurfaceModeBox_OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (SettingsRootBorder is not null && _settings is not null) UpdateMaterialPreview();
    }

    private static int SurfaceModeToIndex(SurfaceMode mode) => mode switch
    {
        SurfaceMode.Mica => 1,
        SurfaceMode.MicaAlt => 2,
        SurfaceMode.Acrylic => 3,
        _ => 0
    };

    private SurfaceMode SelectedSurfaceMode() => SurfaceModeBox.SelectedIndex switch
    {
        1 => SurfaceMode.Mica,
        2 => SurfaceMode.MicaAlt,
        3 => SurfaceMode.Acrylic,
        _ => SurfaceMode.Solid
    };

    private void MaterialStrengthSlider_OnValueChanged(object sender,
        Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (MaterialStrengthText is not null) MaterialStrengthText.Text = $"{e.NewValue:P0}";
        if (SettingsRootBorder is not null && _settings is not null) UpdateMaterialPreview();
    }

    private void BookmarkFloatSurfaceTransparencySlider_OnValueChanged(object sender,
        Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (BookmarkFloatSurfaceTransparencyText is not null)
            BookmarkFloatSurfaceTransparencyText.Text = $"{e.NewValue:P0}";
    }

    private void UpdateMaterialPreview()
    {
        var mode = SelectedSurfaceMode();
        MaterialStrengthPanel.Visibility = mode == SurfaceMode.Solid ? Visibility.Collapsed : Visibility.Visible;
        var strength = Math.Clamp(MaterialStrengthSlider.Value, 0, 1);
        byte OverlayAlpha(byte materialAlpha) => (byte)Math.Round(255 - (255 - materialAlpha) * strength);
        AppearanceService.ApplyBackdrop(this, new AppSettings
        {
            SurfaceMode = mode,
            MaterialStrength = strength,
            ColorMode = _settings.ColorMode
        });
        var baseColor = AppearanceService.ResolveTheme(_settings) == ElementTheme.Dark
            ? Color.FromArgb(mode == SurfaceMode.Solid ? (byte)255 : OverlayAlpha(25), 24, 34, 45)
            : Color.FromArgb(mode == SurfaceMode.Solid ? (byte)255 : OverlayAlpha(25), 244, 249, 253);
        if (SettingsRootBorder.Background is SolidColorBrush rootBrush)
            rootBrush.Color = baseColor;
        else
            SettingsRootBorder.Background = new SolidColorBrush(baseColor);
        var groupColor = Color.FromArgb(
            mode == SurfaceMode.Solid ? (byte)255 : OverlayAlpha(145),
            baseColor.R, baseColor.G, baseColor.B);
        if (AppearanceGroup.Background is SolidColorBrush groupBrush)
            groupBrush.Color = groupColor;
        else
            AppearanceGroup.Background = new SolidColorBrush(groupColor);
    }

    private void AccentColorPicker_OnColorChanged(ColorPicker sender, ColorChangedEventArgs args)
    {
        if (AccentColorBox is not null && !_settingAccent)
        {
            AccentColorBox.Text = $"#{args.NewColor.R:X2}{args.NewColor.G:X2}{args.NewColor.B:X2}";
            if (AccentPresetPanel is not null) BuildAccentPresets();
        }
    }

    private async void ClearAllDataButton_OnClick(object sender, RoutedEventArgs e) => await ClearDataAsync(null);
    private async void ClearCookiesButton_OnClick(object sender, RoutedEventArgs e) => await ClearDataAsync(CoreWebView2BrowsingDataKinds.Cookies);
    private async void ClearCacheButton_OnClick(object sender, RoutedEventArgs e) => await ClearDataAsync(
        CoreWebView2BrowsingDataKinds.DiskCache | CoreWebView2BrowsingDataKinds.CacheStorage);

    private async void RefreshCacheButton_OnClick(object sender, RoutedEventArgs e)
    {
        try
        {
            ClearDataStatus.Text = "正在绕过缓存重新加载当前游戏窗口…";
            await _reloadIgnoringCache();
            ClearDataStatus.Text = _settings.LocalCacheEnabled
                ? "已强制刷新；新资源会按网站缓存规则保存。"
                : "已强制刷新；缓存关闭时不会保存 HTTP 缓存。";
        }
        catch (Exception ex) { ClearDataStatus.Text = $"强制刷新失败：{ex.Message}"; }
    }

    private async void ChooseDataDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var folder = await picker.PickSingleFolderAsync();
        if (folder is null) return;
        ProgramDataDirectoryBox.Text = Path.GetFileName(folder.Path.TrimEnd(Path.DirectorySeparatorChar))
            .Equals("Grancypher Data", StringComparison.OrdinalIgnoreCase)
            ? folder.Path : Path.Combine(folder.Path, "Grancypher Data");
    }

    private void DefaultDataDirectoryButton_OnClick(object sender, RoutedEventArgs e) =>
        ProgramDataDirectoryBox.Text = AppServices.DefaultDataDirectory;

    private async Task ClearDataAsync(CoreWebView2BrowsingDataKinds? kinds)
    {
        var all = kinds is null;
        var cacheOnly = kinds == (CoreWebView2BrowsingDataKinds.DiskCache | CoreWebView2BrowsingDataKinds.CacheStorage);
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot,
            Title = T(all ? "清除全部浏览器数据？" : cacheOnly ? "清除本地缓存？" : "清除 Cookies？"),
            Content = T(all ? "将清除所有浏览记录、缓存、站点数据、Cookie 和保存的登录信息。此操作不可撤销。"
                : cacheOnly ? "将清除全部站点的磁盘缓存与 CacheStorage，不删除 Cookies 和登录状态。下次加载可能需要重新下载资源。"
                : "将清除全部站点的 Cookies，游戏账号可能需要重新登录。此操作不可撤销。"),
            PrimaryButtonText = T("确认清除"),
            CloseButtonText = T("取消"),
            DefaultButton = ContentDialogButton.Close
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        try
        {
            ClearDataStatus.Text = "正在清除…";
            await _clearBrowserData(kinds);
            ClearDataStatus.Text = all ? "全部浏览器数据已清除。" : cacheOnly ? "本地缓存已清除。" : "Cookies 已清除。";
        }
        catch (Exception ex)
        {
            ClearDataStatus.Text = $"清除失败：{ex.Message}";
        }
    }

    private void UpdateProxyBox()
    {
        if (ManualProxyBox is not null)
        {
            ManualProxyBox.IsEnabled = ProxyModeBox.SelectedIndex == (int)ProxyMode.Manual;
        }
        if (PacUrlBox is not null)
            PacUrlBox.IsEnabled = ProxyModeBox.SelectedIndex == (int)ProxyMode.Pac;
    }

    private IEnumerable<TextBox> ShortcutBoxes() =>
        [BackKeyBox, ForwardKeyBox, ReloadKeyBox, HomeKeyBox, IncreaseOpacityKeyBox,
            DecreaseOpacityKeyBox, ToggleTransparencyKeyBox, BossKeyBox];

    private void AddBookmarkShortcutButton_OnClick(object sender, RoutedEventArgs e)
    {
        _bookmarkShortcuts.Add(new BookmarkShortcutEntry());
        RefreshBookmarkShortcutRows();
    }

    private void RefreshBookmarkShortcutRows()
    {
        BookmarkShortcutsPanel.Children.Clear();
        var bookmarks = _settings.Bookmarks.Where(x => !x.IsFolder && !string.IsNullOrWhiteSpace(x.Url)).ToList();
        foreach (var binding in _bookmarkShortcuts.ToArray())
        {
            var row = new Grid { ColumnSpacing = 10 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(185) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            var keyBox = new TextBox { Text = binding.Gesture, PlaceholderText = "未设置", IsReadOnly = true };
            keyBox.KeyDown += ShortcutBox_OnKeyDown;
            keyBox.PointerPressed += ShortcutBox_OnPointerPressed;
            keyBox.TextChanged += (_, _) => binding.Gesture = keyBox.Text;
            row.Children.Add(keyBox);

            var target = new Grid { ColumnSpacing = 6 };
            target.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            target.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            target.Children.Add(new TextBlock
            {
                Text = "打开书签", VerticalAlignment = VerticalAlignment.Center,
                Foreground = (Brush)Application.Current.Resources["PrimaryTextBrush"]
            });
            var bookmarkBox = new ComboBox
            {
                ItemsSource = bookmarks, DisplayMemberPath = "Title", PlaceholderText = "选择书签",
                HorizontalAlignment = HorizontalAlignment.Stretch,
                SelectedItem = bookmarks.FirstOrDefault(x => x.Id == binding.BookmarkId)
            };
            bookmarkBox.SelectionChanged += (_, _) =>
                binding.BookmarkId = (bookmarkBox.SelectedItem as Bookmark)?.Id ?? string.Empty;
            Grid.SetColumn(bookmarkBox, 1);
            target.Children.Add(bookmarkBox);
            Grid.SetColumn(target, 1);
            row.Children.Add(target);

            var remove = new Button { Content = "删除", MinWidth = 48 };
            remove.Click += (_, _) =>
            {
                _bookmarkShortcuts.Remove(binding);
                RefreshBookmarkShortcutRows();
            };
            Grid.SetColumn(remove, 2);
            row.Children.Add(remove);
            BookmarkShortcutsPanel.Children.Add(row);
        }
        LocalizationService.Apply(BookmarkShortcutsPanel, _settings.Language);
    }

    private void ShortcutBox_OnKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (sender is not TextBox box) return;
        if (e.Key is VirtualKey.Control or VirtualKey.Shift or VirtualKey.Menu or VirtualKey.LeftWindows or VirtualKey.RightWindows)
            return;
        box.Text = e.Key == VirtualKey.Escape ? string.Empty : ShortcutService.FromKey(e.Key);
        e.Handled = true;
    }

    private void ShortcutBox_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (sender is not TextBox box) return;
        var properties = e.GetCurrentPoint(box).Properties;
        if (properties.IsXButton1Pressed) box.Text = ShortcutService.WithModifiers("Mouse4");
        else if (properties.IsXButton2Pressed) box.Text = ShortcutService.WithModifiers("Mouse5");
        else return;
        e.Handled = true;
    }

    private async void AddUserScriptButton_OnClick(object sender, RoutedEventArgs e)
    {
        var picker = new FileOpenPicker();
        picker.FileTypeFilter.Add(".js");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var file = await picker.PickSingleFileAsync();
        if (file is null) return;
        AddUserScriptButton.IsEnabled = false;
        try
        {
            var loaded = await UserScriptService.LoadFileAsync(file.Path);
            var existing = _userScripts.FirstOrDefault(s => s.Address.Equals(loaded.Address, StringComparison.OrdinalIgnoreCase));
            UserScriptEntry active;
            if (existing is null)
            {
                await UserScriptService.PrepareAsync(loaded);
                _userScripts.Add(loaded);
                active = loaded;
            }
            else
            {
                await UserScriptService.PrepareAsync(existing, refreshAssets: true);
                existing.Enabled = true;
                active = existing;
            }
            RefreshUserScripts();
            UserScriptStatus.Text = UserScriptService.HasUnsupportedPrivilege(active.Source)
                ? "已添加并缓存依赖；脚本使用了尚未实现的 GM 接口，可能无法完整运行。"
                : "已添加；保存后新页面生效。";
        }
        catch (Exception ex) { UserScriptStatus.Text = $"添加失败：{ex.Message}"; }
        finally { AddUserScriptButton.IsEnabled = true; }
    }

    private void RefreshUserScripts()
    {
        var scrollOffset = SettingsScrollViewer?.VerticalOffset ?? 0;
        UserScriptsPanel.Children.Clear();
        foreach (var script in _userScripts.ToArray())
        {
            var row = new Grid { ColumnSpacing = 6, Margin = new Thickness(2, 0, 2, 0), MinHeight = 32 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(38) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(140) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(55) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(82) });
            var check = new CheckBox { IsChecked = script.Enabled, VerticalAlignment = VerticalAlignment.Center };
            check.Checked += (_, _) => script.Enabled = true;
            check.Unchecked += (_, _) => script.Enabled = false;
            var name = new TextBlock { Text = script.Name, TextTrimming = TextTrimming.CharacterEllipsis,
                TextWrapping = TextWrapping.NoWrap, MaxLines = 1,
                VerticalAlignment = VerticalAlignment.Center };
            var version = new TextBlock { Text = string.IsNullOrWhiteSpace(script.Version) ? "—" : script.Version,
                TextWrapping = TextWrapping.NoWrap, MaxLines = 1,
                TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center };
            var address = new TextBlock { Text = string.IsNullOrWhiteSpace(script.Address) ? "本地脚本" : script.Address,
                TextWrapping = TextWrapping.NoWrap, MaxLines = 1,
                TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center };
            ToolTipService.SetToolTip(name, script.Name);
            ToolTipService.SetToolTip(address, address.Text);
            var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4,
                VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center };
            var update = new Button { Content = "↻", IsEnabled = !string.IsNullOrWhiteSpace(script.Address) &&
                Path.IsPathFullyQualified(script.Address), Padding = new Thickness(7, 3, 7, 3) };
            ToolTipService.SetToolTip(update, "重新读取本地文件");
            update.Click += async (_, _) =>
            {
                update.IsEnabled = false;
                try
                {
                    await UserScriptService.PrepareAsync(script, refreshAssets: true);
                    RefreshUserScripts();
                    UserScriptStatus.Text = "已重新读取本地文件及依赖；保存后新页面生效。";
                }
                catch (Exception ex) { UserScriptStatus.Text = $"更新失败：{ex.Message}"; update.IsEnabled = true; }
            };
            var remove = new Button { Content = "×", Padding = new Thickness(7, 3, 7, 3) };
            ToolTipService.SetToolTip(remove, "删除脚本");
            remove.Click += async (_, _) =>
            {
                var dialog = new ContentDialog
                {
                    XamlRoot = RootGrid.XamlRoot, Title = T("删除用户脚本？"), Content = script.Name,
                    PrimaryButtonText = T("删除"), CloseButtonText = T("取消"), DefaultButton = ContentDialogButton.Close
                };
                if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
                _userScripts.Remove(script);
                RefreshUserScripts();
            };
            actions.Children.Add(update);
            actions.Children.Add(remove);
            Grid.SetColumn(name, 1);
            Grid.SetColumn(version, 2);
            Grid.SetColumn(address, 3);
            Grid.SetColumn(actions, 4);
            row.Children.Add(check);
            row.Children.Add(name);
            row.Children.Add(version);
            row.Children.Add(address);
            row.Children.Add(actions);
            UserScriptsPanel.Children.Add(row);
        }
        RestoreScrollOffset(scrollOffset);
    }

    private void RestoreScrollOffset(double offset)
    {
        if (SettingsScrollViewer is null) return;
        DispatcherQueue.TryEnqueue(() => SettingsScrollViewer.ChangeView(null, offset, null, disableAnimation: true));
    }

    private async void SaveButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (!Uri.TryCreate(HomeUrlBox.Text.Trim(), UriKind.Absolute, out var homeUri) ||
            homeUri.Scheme is not ("http" or "https"))
        {
            ShowValidation("请输入有效的 HTTP 或 HTTPS 主页地址。", HomeUrlBox);
            return;
        }

        if (ProxyModeBox.SelectedIndex == (int)ProxyMode.Manual &&
            (!Uri.TryCreate(ManualProxyBox.Text.Trim(), UriKind.Absolute, out var proxyUri) ||
             proxyUri.Scheme is not ("http" or "https" or "socks4" or "socks5")))
        {
            ShowValidation("请输入有效的手动代理地址。", ManualProxyBox);
            return;
        }

        if (ProxyModeBox.SelectedIndex == (int)ProxyMode.Pac &&
            (!Uri.TryCreate(PacUrlBox.Text.Trim(), UriKind.Absolute, out var pacUri) ||
             pacUri.Scheme is not ("http" or "https") || string.IsNullOrWhiteSpace(pacUri.Host)))
        {
            ShowValidation("请输入有效的 HTTP 或 HTTPS PAC 脚本地址。", PacUrlBox);
            return;
        }

        if (!System.Text.RegularExpressions.Regex.IsMatch(AccentColorBox.Text.Trim(), "^#[0-9a-fA-F]{6}$"))
        {
            ShowValidation("主色请输入 #RRGGBB 格式。", AccentColorBox);
            return;
        }

        var newMode = (ProxyMode)Math.Max(0, ProxyModeBox.SelectedIndex);
        var newProxy = ManualProxyBox.Text.Trim();
        var newPacUrl = PacUrlBox.Text.Trim();
        var proxyChanged = _settings.ProxyMode != newMode ||
                           !string.Equals(_settings.ManualProxy, newProxy, StringComparison.OrdinalIgnoreCase) ||
                           !string.Equals(_settings.PacUrl, newPacUrl, StringComparison.OrdinalIgnoreCase);
        var cacheChanged = _settings.LocalCacheEnabled != LocalCacheEnabledBox.IsOn;
        string dataDirectory;
        try { dataDirectory = AppServices.ValidateDataDirectory(ProgramDataDirectoryBox.Text.Trim()); }
        catch (Exception ex)
        {
            ShowValidation(ex.Message, ProgramDataDirectoryBox);
            return;
        }
        var directoryChanged = !AppServices.CurrentDataDirectory.Equals(dataDirectory, StringComparison.OrdinalIgnoreCase);
        var configuredKeys = new[] { BackKeyBox.Text, ForwardKeyBox.Text, ReloadKeyBox.Text,
            HomeKeyBox.Text, IncreaseOpacityKeyBox.Text, DecreaseOpacityKeyBox.Text,
            ToggleTransparencyKeyBox.Text }.Concat(_bookmarkShortcuts.Select(x => x.Gesture))
            .Append(BossKeyBox.Text).ToArray();
        if (!ShortcutService.TryValidate(configuredKeys, out var shortcutError))
        {
            ShowValidation(shortcutError, BackKeyBox);
            return;
        }
        if (_bookmarkShortcuts.Any(x => !_settings.Bookmarks.Any(b => b.Id == x.BookmarkId && !b.IsFolder)))
        {
            ShowValidation("请为每条自定义快捷键选择目标书签，或删除未完成的条目。", BackKeyBox);
            return;
        }
        foreach (var key in configuredKeys.Where(k => !string.IsNullOrWhiteSpace(k)))
        {
            if (ShortcutService.Normalize(key) == ShortcutService.Normalize(_settings.BossKey)) continue;
            if (GlobalHotkey.IsAvailable(key)) continue;
            ShowValidation($"{key} 已被系统或其他程序占用。", BackKeyBox);
            return;
        }
        _settings.HomeUrl = homeUri.AbsoluteUri;
        _settings.Language = (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex);
        _settings.ProxyMode = newMode;
        _settings.ManualProxy = newProxy;
        _settings.PacUrl = newPacUrl;
        _settings.WindowOpacity = OpacitySlider.Value;
        _settings.HighDpiOptimizationEnabled = HighDpiOptimizationBox.IsChecked == true;
        if (_settings.WindowOpacity < 1) _settings.LastTransparentOpacity = _settings.WindowOpacity;
        _settings.SidebarOnLeft = SidebarSideBox.SelectedIndex == 1;
        _settings.BookmarkBarMode = (BookmarkBarMode)Math.Max(0, BookmarkBarModeBox.SelectedIndex);
        _settings.BookmarksAboveTools = BookmarkOrderBox.SelectedIndex != 1;
        _settings.BookmarkFloatSide = (BookmarkFloatSide)Math.Max(0, BookmarkFloatSideBox.SelectedIndex);
        _settings.BookmarkFloatDisplay = (BookmarkFloatDisplay)Math.Max(0, BookmarkFloatDisplayBox.SelectedIndex);
        _settings.BookmarkFloatShowIcons = BookmarkFloatShowIconsBox.IsChecked == true;
        _settings.BookmarkFloatSurfaceTransparency = BookmarkFloatSurfaceTransparencySlider.Value;
        _settings.BookmarkFloatDocked = BookmarkFloatDockedBox.IsOn;
        _settings.BookmarkFloatDragHandleEnabled = BookmarkFloatDragEnabledBox.IsOn;
        _settings.BookmarkFloatDragHandleOnTop = BookmarkFloatDragPositionBox.SelectedIndex == 1;
        _settings.ColorMode = (ColorMode)Math.Max(0, ColorModeBox.SelectedIndex);
        _settings.SurfaceMode = SelectedSurfaceMode();
        _settings.MaterialStrength = MaterialStrengthSlider.Value;
        _settings.AccentColor = AccentColorBox.Text.Trim().ToUpperInvariant();
        _settings.BackKey = ShortcutService.Normalize(BackKeyBox.Text);
        _settings.ForwardKey = ShortcutService.Normalize(ForwardKeyBox.Text);
        _settings.ReloadKey = ShortcutService.Normalize(ReloadKeyBox.Text);
        _settings.HomeKey = ShortcutService.Normalize(HomeKeyBox.Text);
        _settings.IncreaseOpacityKey = ShortcutService.Normalize(IncreaseOpacityKeyBox.Text);
        _settings.DecreaseOpacityKey = ShortcutService.Normalize(DecreaseOpacityKeyBox.Text);
        _settings.ToggleTransparencyKey = ShortcutService.Normalize(ToggleTransparencyKeyBox.Text);
        _settings.BossKey = ShortcutService.Normalize(BossKeyBox.Text);
        _settings.BookmarkShortcuts = _bookmarkShortcuts.Select(x => new BookmarkShortcutEntry
        {
            Id = x.Id, Gesture = ShortcutService.Normalize(x.Gesture), BookmarkId = x.BookmarkId
        }).ToList();
        _settings.UserScripts = _userScripts.ToList();
        _settings.LocalCacheEnabled = LocalCacheEnabledBox.IsOn;
        _settings.ProgramDataDirectory = dataDirectory.Equals(AppServices.DefaultDataDirectory, StringComparison.OrdinalIgnoreCase)
            ? string.Empty : dataDirectory;
        try
        {
            if (SettingsSaved is { } save) await save(proxyChanged || cacheChanged || directoryChanged);
            Close();
        }
        catch (Exception ex)
        {
            ShowValidation($"保存失败：{ex.Message}", HomeUrlBox);
        }
    }

    private void ShowValidation(string message, Control _)
    {
        ValidationText.Text = message;
        ValidationText.Visibility = Visibility.Visible;
    }

    private void CloseButton_OnClick(object sender, RoutedEventArgs e) => Close();
    private void CancelButton_OnClick(object sender, RoutedEventArgs e) => Close();

    private async void ReopenWelcomeButton_OnClick(object sender, RoutedEventArgs e)
    {
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot,
            Title = T("重新打开初次向导"),
            Content = T("设置窗口中尚未保存的修改会丢失。要继续吗？"),
            PrimaryButtonText = T("打开向导"),
            CloseButtonText = T("取消"),
            DefaultButton = ContentDialogButton.Close
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        Close(); // Discard unsaved controls so they cannot overwrite the wizard's choices.
        WelcomeRequested?.Invoke();
    }

    private void TitleDragRegion_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (_presenter?.State != OverlappedPresenterState.Restored ||
            !e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) ||
            !TitleDragRegion.CapturePointer(e.Pointer)) return;

        _dragPointerId = e.Pointer.PointerId;
        _dragStartCursor = cursor;
        _dragStartWindow = AppWindow.Position;
        e.Handled = true;
    }

    private void TitleDragRegion_OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (_dragPointerId != e.Pointer.PointerId) return;
        if (!e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed)
        {
            StopDragging(e.Pointer);
            return;
        }
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
        AppWindow.Move(new PointInt32(
            _dragStartWindow.X + cursor.X - _dragStartCursor.X,
            _dragStartWindow.Y + cursor.Y - _dragStartCursor.Y));
        e.Handled = true;
    }

    private void TitleDragRegion_OnPointerReleased(object sender, PointerRoutedEventArgs e) => StopDragging(e.Pointer);
    private void TitleDragRegion_OnPointerCanceled(object sender, PointerRoutedEventArgs e) => StopDragging(e.Pointer);
    private void TitleDragRegion_OnPointerCaptureLost(object sender, PointerRoutedEventArgs e) => _dragPointerId = null;

    private void StopDragging(Pointer pointer)
    {
        if (_dragPointerId != pointer.PointerId) return;
        _dragPointerId = null;
        TitleDragRegion.ReleasePointerCapture(pointer);
    }
}
