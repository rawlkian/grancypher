using System.Diagnostics;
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
        ("珊瑚红", "#E58E9C"), ("蜜桃橙", "#E8AD7C"), ("柠檬黄", "#D8C66A"),
        ("薄荷绿", "#8DBE9B"), ("晴海青", "#7FBFC4"), ("晴空蓝", AppSettings.DefaultAccentColor),
        ("薰衣草紫", "#B29BD6")
    ];
    private bool _settingAccent;
    private bool _changingExtensions;
    private bool _applyingSettings;
    private bool _restartPending;
    private string _selectedProfileDirectory = AppServices.ConfigurationDirectory;
    private readonly List<UserScriptEntry> _userScripts = [];
    private readonly List<ShortcutBindingEntry> _shortcutBindings = [];
    private readonly MouseShortcutListener _mouseShortcuts;
    private readonly Func<CoreWebView2Profile?> _getExtensionProfile;
    private string T(string source) => LocalizationService.Translate(source, _settings.Language);

    public SettingsWindow(AppSettings settings, AppWindow owner,
        Func<CoreWebView2BrowsingDataKinds?, Task> clearBrowserData, Func<Task> reloadIgnoringCache,
        Func<CoreWebView2Profile?> getExtensionProfile)
    {
        InitializeComponent();
        _settings = settings;
        _mouseShortcuts = new MouseShortcutListener(WindowNative.GetWindowHandle(this), (gesture, _, _) =>
        {
            if (FocusManager.GetFocusedElement(Content.XamlRoot) is not TextBox { Tag: ShortcutBindingEntry } box)
                return false;
            // A plain left click selects the cell; modified left clicks can be recorded.
            if (gesture == "Mouse1") return false;
            return DispatcherQueue.TryEnqueue(() => box.Text = gesture);
        });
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
        ContextMenusEnabledBox.IsOn = settings.ContextMenusEnabled;
        ElementDraggingEnabledBox.IsOn = settings.ElementDraggingEnabled;
        SidebarSideBox.SelectedIndex = settings.SidebarOnLeft ? 1 : 0;
        SidebarWidthSlider.Value = settings.SidebarWidth;
        SidebarWidthText.Text = $"{settings.SidebarWidth} px";
        BookmarkBarScaleSlider.Value = settings.BookmarkBarScale;
        BookmarkBarScaleText.Text = $"{settings.BookmarkBarScale:P0}";
        BookmarkBarModeBox.SelectedIndex = (int)settings.BookmarkBarMode;
        BookmarkOrderBox.SelectedIndex = settings.BookmarksAboveTools ? 0 : 1;
        BookmarkFloatSideBox.SelectedIndex = (int)settings.BookmarkFloatSide;
        BookmarkFloatDisplayBox.SelectedIndex = (int)settings.BookmarkFloatDisplay;
        BookmarkEmbeddedDisplayBox.SelectedIndex = (int)settings.BookmarkEmbeddedDisplay;
        BookmarkEmbeddedRowsBox.SelectedIndex = Math.Clamp(settings.BookmarkEmbeddedMaxRows, 1, 3) - 1;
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
        Closed += (_, _) =>
        {
            _mouseShortcuts.Dispose();
            AppServices.Extensions.Changed -= OnExtensionsChanged;
        };
        _userScripts.AddRange(settings.UserScripts.Select(s => new UserScriptEntry
        {
            Id = s.Id, Name = s.Name, Version = s.Version, Enabled = s.Enabled,
            Address = s.Address, Source = s.Source,
            Requires = (s.Requires ?? []).Select(x => new UserScriptRequire { Address = x.Address, Source = x.Source }).ToList(),
            Resources = (s.Resources ?? []).Select(x => new UserScriptResource
            { Name = x.Name, Address = x.Address, ContentType = x.ContentType, Base64 = x.Base64 }).ToList()
        }));
        RefreshUserScripts();
        _shortcutBindings.AddRange(settings.ShortcutBindings.Select(x => new ShortcutBindingEntry
        {
            Id = x.Id, Gesture = x.Gesture, Action = x.Action, BookmarkId = x.BookmarkId
        }));
        RefreshShortcutBindingRows();
        LocalCacheEnabledBox.IsOn = settings.LocalCacheEnabled;
        SettingsFileBox.Text = _selectedProfileDirectory;
        LocalizationService.SetText(ActiveProfileText, $"当前配置：{AppServices.ProfileName}。可用 --profile 名称 启动多个独立配置；不同配置可共享缓存目录。", _settings.Language);
        CacheDirectoryBox.Text = string.IsNullOrWhiteSpace(settings.CacheDirectory)
            ? AppServices.DefaultCacheDirectory : settings.CacheDirectory;
        if (AppServices.DataMigrationError is { } migrationError)
            LocalizationService.SetText(DataDirectoryHint, "上次迁移未完成：" + migrationError, _settings.Language);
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
        LocalizationService.SetText(TarouVersionText, entry is null ? "未安装" : $"版本 {entry.Version}", _settings.Language);
        LocalizationService.SetText(TarouFolderText, entry is null ? "尚未选择太郎文件夹" :
            folderReady ? entry.FolderPath : "太郎文件夹不可用，请重新选择", _settings.Language);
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
            LocalizationService.SetText(ExtensionStatusText, enabled ? $"已启用 {entry.Name}" : $"已禁用 {entry.Name}", _settings.Language);
        }
        catch (Exception ex)
        {
            box.IsChecked = entry.Enabled;
            LocalizationService.SetText(ExtensionStatusText, $"切换失败：{ex.Message}", _settings.Language);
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
            LocalizationService.SetText(ExtensionStatusText, $"太郎 {entry.Version} 已就绪", _settings.Language);
        }
        catch (Exception ex) { LocalizationService.SetText(ExtensionStatusText, $"选择失败：{ex.Message}", _settings.Language); }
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
            Content = T($"将从浏览器配置和当前 WebView2 资料中移除“{entry.Name}”。原插件文件夹不会删除。"),
            PrimaryButtonText = T("移除"), CloseButtonText = T("取消"), DefaultButton = ContentDialogButton.Close
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        try
        {
            await AppServices.Extensions.RemoveAsync(_getExtensionProfile(), entry);
            LocalizationService.SetText(ExtensionStatusText, "插件已移除，原文件夹未删除。", _settings.Language);
        }
        catch (Exception ex) { LocalizationService.SetText(ExtensionStatusText, $"移除失败：{ex.Message}", _settings.Language); }
    }

    private void NavigationButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string section }) return;
        var target = section switch
        {
            "General" => GeneralGroup,
            "Interaction" => InteractionGroup,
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
        if (IntegratedBookmarkOptions is null || FloatingBookmarkOptions is null || EmbeddedBookmarkOptions is null ||
            BookmarkFloatShowIconsBox is null) return;
        var floating = BookmarkBarModeBox.SelectedIndex == 1;
        var integrated = BookmarkBarModeBox.SelectedIndex == 0;
        var embedded = BookmarkBarModeBox.SelectedIndex is 2 or 3;
        IntegratedBookmarkOptions.Visibility = integrated ? Visibility.Visible : Visibility.Collapsed;
        BookmarkSizeOptions.Visibility = integrated ? Visibility.Collapsed : Visibility.Visible;
        FloatingBookmarkOptions.Visibility = floating ? Visibility.Visible : Visibility.Collapsed;
        EmbeddedBookmarkOptions.Visibility = embedded ? Visibility.Visible : Visibility.Collapsed;
        BookmarkFloatShowIconsBox.IsEnabled = BookmarkFloatDisplayBox.SelectedIndex == 1;
    }

    private void ProxyModeBox_OnSelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateProxyBox();
    private void SidebarWidthSlider_OnValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (SidebarWidthText is not null) SidebarWidthText.Text = $"{e.NewValue:0} px";
    }

    private void BookmarkBarScaleSlider_OnValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (BookmarkBarScaleText is not null) BookmarkBarScaleText.Text = $"{e.NewValue:P0}";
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
                BorderThickness = new Thickness(2), Tag = hex
            };
            ToolTipService.SetToolTip(button, T(name));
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
            LocalizationService.SetText(ClearDataStatus, "正在绕过缓存重新加载当前游戏窗口…", _settings.Language);
            await _reloadIgnoringCache();
            LocalizationService.SetText(ClearDataStatus, _settings.LocalCacheEnabled
                ? "已强制刷新；新资源会按网站缓存规则保存。"
                : "已强制刷新；缓存关闭时不会保存 HTTP 缓存。", _settings.Language);
        }
        catch (Exception ex) { LocalizationService.SetText(ClearDataStatus, $"强制刷新失败：{ex.Message}", _settings.Language); }
    }

    private async void ChooseCacheDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        var path = await PickFolderAsync();
        if (path is null) return;
        CacheDirectoryBox.Text = path;
    }

    private async void ChooseProfileDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        var path = await PickFolderAsync();
        if (path is null) return;
        if (path.Equals(AppServices.ConfigurationDirectory, StringComparison.OrdinalIgnoreCase)) return;
        var mode = ProfileRelocationMode.Existing;
        if (!File.Exists(Path.Combine(path, "settings.json")))
        {
            var choice = new ContentDialog
            {
                XamlRoot = RootGrid.XamlRoot,
                Title = T("所选目录没有用户配置文件"),
                Content = T("是否将当前用户配置和 Cookies 迁移到所选目录？选择新建则创建空白配置，不带入现有 Cookies。"),
                PrimaryButtonText = T("迁移当前配置"),
                SecondaryButtonText = T("新建配置"),
                CloseButtonText = T("取消")
            };
            var result = await choice.ShowAsync();
            if (result == ContentDialogResult.None) return;
            mode = result == ContentDialogResult.Primary ? ProfileRelocationMode.Move : ProfileRelocationMode.New;
        }
        try
        {
            AppServices.Profiles.ScheduleRelocation(AppServices.ProfileName, path, mode);
            var launchMigration = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "Grancypher.exe")) { UseShellExecute = true };
            launchMigration.ArgumentList.Add("--profile");
            launchMigration.ArgumentList.Add(AppServices.ProfileName);
            launchMigration.ArgumentList.Add("--migrate-data");
            launchMigration.ArgumentList.Add("--wait-for-pid");
            launchMigration.ArgumentList.Add(Environment.ProcessId.ToString());
            Process.Start(launchMigration);
            Application.Current.Exit();
        }
        catch (Exception ex) { ShowValidation(ex.Message, SettingsFileBox); }
    }

    private async Task<string?> PickFolderAsync()
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        return (await picker.PickSingleFolderAsync())?.Path;
    }

    private void DefaultCacheDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        CacheDirectoryBox.Text = AppServices.DefaultCacheDirectory;
    }

    private async void BackupSettingsButton_OnClick(object sender, RoutedEventArgs e) =>
        await BackupAsync(bookmarks: false);
    private async void BackupBookmarksButton_OnClick(object sender, RoutedEventArgs e) =>
        await BackupAsync(bookmarks: true);
    private async void RestoreSettingsButton_OnClick(object sender, RoutedEventArgs e) =>
        await RestoreAsync(bookmarks: false);
    private async void RestoreBookmarksButton_OnClick(object sender, RoutedEventArgs e) =>
        await RestoreAsync(bookmarks: true);

    private async Task BackupAsync(bool bookmarks)
    {
        var picker = new FileSavePicker { SuggestedFileName = bookmarks ? "Grancypher-Bookmarks" : "Grancypher-Profile" };
        picker.FileTypeChoices.Add(T("JSON 备份"), [".json"]);
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var file = await picker.PickSaveFileAsync();
        if (file is null) return;
        try
        {
            if (bookmarks) await AppServices.Settings.ExportBookmarksAsync(file.Path);
            else await AppServices.Settings.ExportSettingsAsync(file.Path);
            LocalizationService.SetText(BackupStatus, bookmarks ? "书签备份完成。" : "用户配置备份完成（不含书签和 Cookies）。", _settings.Language);
        }
        catch (Exception ex) { LocalizationService.SetText(BackupStatus, $"备份失败：{ex.Message}", _settings.Language); }
    }

    private async Task RestoreAsync(bool bookmarks)
    {
        var picker = new FileOpenPicker();
        picker.FileTypeFilter.Add(".json");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var file = await picker.PickSingleFileAsync();
        if (file is null) return;
        try
        {
            if (bookmarks) await AppServices.Settings.ImportBookmarksAsync(file.Path);
            else await AppServices.Settings.ImportSettingsAsync(file.Path);
            LocalizationService.SetText(BackupStatus, bookmarks ? "书签已还原，重启后完整生效。" : "用户配置已还原；当前目录、书签和 Cookies 已保留，请重启程序。", _settings.Language);
        }
        catch (Exception ex) { LocalizationService.SetText(BackupStatus, $"还原失败：{ex.Message}", _settings.Language); }
    }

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
            LocalizationService.SetText(ClearDataStatus, "正在清除…", _settings.Language);
            await _clearBrowserData(kinds);
            LocalizationService.SetText(ClearDataStatus, all ? "全部浏览器数据已清除。" : cacheOnly ? "本地缓存已清除。" : "Cookies 已清除。", _settings.Language);
        }
        catch (Exception ex)
        {
            LocalizationService.SetText(ClearDataStatus, $"清除失败：{ex.Message}", _settings.Language);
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

    private void AddShortcutBindingButton_OnClick(object sender, RoutedEventArgs e)
    {
        _shortcutBindings.Add(new ShortcutBindingEntry());
        RefreshShortcutBindingRows();
    }

    private void RefreshShortcutBindingRows()
    {
        ShortcutBindingsPanel.Children.Clear();
        var bookmarks = _settings.Bookmarks.Where(x => !x.IsFolder && !string.IsNullOrWhiteSpace(x.Url)).ToList();
        var actions = new List<ShortcutActionOption>
        {
            new(ShortcutActions.Back, T("后退")),
            new(ShortcutActions.Forward, T("前进")),
            new(ShortcutActions.Reload, T("刷新")),
            new(ShortcutActions.Home, T("主页")),
            new(ShortcutActions.QuickAccess, T("速达键")),
            new(ShortcutActions.IncreaseOpacity, T("增加透明度（10%）")),
            new(ShortcutActions.DecreaseOpacity, T("降低透明度（10%）")),
            new(ShortcutActions.ToggleTransparency, T("切换透明 / 不透明")),
            new(ShortcutActions.BossKey, T("老板键（全局）")),
            new(ShortcutActions.Bookmark, T("打开书签"))
        };
        foreach (var binding in _shortcutBindings.ToArray())
        {
            var row = new Grid { ColumnSpacing = 10 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(185) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });

            var keyBox = new TextBox { Text = binding.Gesture, PlaceholderText = "未设置", IsReadOnly = true, Tag = binding };
            keyBox.KeyDown += ShortcutBox_OnKeyDown;
            keyBox.TextChanged += (_, _) => binding.Gesture = keyBox.Text;
            row.Children.Add(keyBox);

            var target = new Grid { ColumnSpacing = 6 };
            target.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(190) });
            target.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            target.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var actionBox = new ComboBox
            {
                ItemsSource = actions, DisplayMemberPath = nameof(ShortcutActionOption.Label),
                HorizontalAlignment = HorizontalAlignment.Stretch,
                SelectedItem = actions.FirstOrDefault(x => x.Code == binding.Action) ?? actions[0]
            };
            target.Children.Add(actionBox);
            var bookmarkBox = new ComboBox
            {
                ItemsSource = bookmarks, DisplayMemberPath = "Title", PlaceholderText = "选择书签",
                HorizontalAlignment = HorizontalAlignment.Stretch,
                SelectedItem = bookmarks.FirstOrDefault(x => x.Id == binding.BookmarkId),
                Visibility = binding.Action == ShortcutActions.Bookmark ? Visibility.Visible : Visibility.Collapsed
            };
            actionBox.SelectionChanged += (_, _) =>
            {
                binding.Action = (actionBox.SelectedItem as ShortcutActionOption)?.Code ?? ShortcutActions.Back;
                bookmarkBox.Visibility = binding.Action == ShortcutActions.Bookmark
                    ? Visibility.Visible : Visibility.Collapsed;
            };
            bookmarkBox.SelectionChanged += (_, _) =>
                binding.BookmarkId = (bookmarkBox.SelectedItem as Bookmark)?.Id ?? string.Empty;
            Grid.SetColumn(bookmarkBox, 1);
            target.Children.Add(bookmarkBox);

            var remove = new Button { Content = "删除", MinWidth = 48 };
            remove.Click += (_, _) =>
            {
                _shortcutBindings.Remove(binding);
                RefreshShortcutBindingRows();
            };
            Grid.SetColumn(remove, 2);
            target.Children.Add(remove);
            Grid.SetColumn(target, 1);
            row.Children.Add(target);
            ShortcutBindingsPanel.Children.Add(row);
        }
        LocalizationService.Apply(ShortcutBindingsPanel, _settings.Language);
    }

    private sealed record ShortcutActionOption(string Code, string Label);

    private void ShortcutBox_OnKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (sender is not TextBox box) return;
        if (e.Key is VirtualKey.Control or VirtualKey.Shift or VirtualKey.Menu or VirtualKey.LeftWindows or VirtualKey.RightWindows)
            return;
        box.Text = e.Key == VirtualKey.Escape ? string.Empty : ShortcutService.FromKey(e.Key);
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
            LocalizationService.SetText(UserScriptStatus, UserScriptService.HasUnsupportedPrivilege(active.Source)
                ? "已添加并缓存依赖；脚本使用了尚未实现的 GM 接口，可能无法完整运行。"
                : "已添加；保存后新页面生效。", _settings.Language);
        }
        catch (Exception ex) { LocalizationService.SetText(UserScriptStatus, $"添加失败：{ex.Message}", _settings.Language); }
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
                    LocalizationService.SetText(UserScriptStatus, "已重新读取本地文件及依赖；保存后新页面生效。", _settings.Language);
                }
                catch (Exception ex) { LocalizationService.SetText(UserScriptStatus, $"更新失败：{ex.Message}", _settings.Language); update.IsEnabled = true; }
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

    private async void ApplyButton_OnClick(object sender, RoutedEventArgs e) => await ApplySettingsAsync(false);
    private async void SaveAndCloseButton_OnClick(object sender, RoutedEventArgs e) => await ApplySettingsAsync(true);

    private async Task ApplySettingsAsync(bool closeAfterApplying)
    {
        if (_applyingSettings) return;
        ValidationText.Visibility = Visibility.Collapsed;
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
            ShowValidation("强调色请输入 #RRGGBB 格式。", AccentColorBox);
            return;
        }

        var newMode = (ProxyMode)Math.Max(0, ProxyModeBox.SelectedIndex);
        var newProxy = ManualProxyBox.Text.Trim();
        var newPacUrl = PacUrlBox.Text.Trim();
        var proxyChanged = _settings.ProxyMode != newMode ||
                           !string.Equals(_settings.ManualProxy, newProxy, StringComparison.OrdinalIgnoreCase) ||
                           !string.Equals(_settings.PacUrl, newPacUrl, StringComparison.OrdinalIgnoreCase);
        var cacheChanged = _settings.LocalCacheEnabled != LocalCacheEnabledBox.IsOn;
        string cookiesDirectory, cacheDirectory;
        try
        {
            // Preserve legacy login directories; removing the picker must not relocate cookies.
            cookiesDirectory = AppServices.ValidateStorageDirectory(string.IsNullOrWhiteSpace(_settings.CookiesDirectory)
                ? AppServices.DefaultCookiesDirectory : _settings.CookiesDirectory);
            cacheDirectory = AppServices.ValidateStorageDirectory(CacheDirectoryBox.Text.Trim());
            var cookiesPrefix = cookiesDirectory + Path.DirectorySeparatorChar;
            var cachePrefix = cacheDirectory + Path.DirectorySeparatorChar;
            if (cookiesDirectory.Equals(cacheDirectory, StringComparison.OrdinalIgnoreCase) ||
                cookiesDirectory.StartsWith(cachePrefix, StringComparison.OrdinalIgnoreCase) ||
                cacheDirectory.StartsWith(cookiesPrefix, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Cookies 目录与缓存目录必须彼此独立，不能相同或互相包含。");
            var profileDirectory = Path.GetFullPath(_selectedProfileDirectory).TrimEnd(Path.DirectorySeparatorChar);
            var profilePrefix = profileDirectory + Path.DirectorySeparatorChar;
            if (profileDirectory.Equals(cacheDirectory, StringComparison.OrdinalIgnoreCase) ||
                profileDirectory.StartsWith(cachePrefix, StringComparison.OrdinalIgnoreCase) ||
                cacheDirectory.StartsWith(profilePrefix, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("用户配置目录与缓存目录不能重叠。");
        }
        catch (Exception ex)
        {
            ShowValidation(ex.Message, CacheDirectoryBox);
            return;
        }
        var cacheLocationChanged = !AppServices.CurrentCacheDirectory.Equals(cacheDirectory, StringComparison.OrdinalIgnoreCase);
        var profileLocationChanged = !AppServices.ConfigurationDirectory.Equals(_selectedProfileDirectory, StringComparison.OrdinalIgnoreCase);
        var directoryChanged = !AppServices.CurrentCookiesDirectory.Equals(cookiesDirectory, StringComparison.OrdinalIgnoreCase) ||
                               cacheLocationChanged || profileLocationChanged;
        var migrateCache = false;
        if (cacheLocationChanged)
        {
            var choice = new ContentDialog
            {
                XamlRoot = RootGrid.XamlRoot,
                Title = T("是否迁移原有缓存？"),
                Content = T("复制旧缓存到新目录可能需要一些时间；选择不迁移则从空缓存开始。"),
                PrimaryButtonText = T("迁移缓存"),
                SecondaryButtonText = T("不迁移"),
                CloseButtonText = T("取消")
            };
            var result = await choice.ShowAsync();
            if (result == ContentDialogResult.None) return;
            migrateCache = result == ContentDialogResult.Primary;
        }
        if (_shortcutBindings.Any(x => string.IsNullOrWhiteSpace(x.Gesture)))
        {
            ShowValidation("请设置每条快捷键，或删除未完成的条目。", ShortcutBindingsPanel);
            return;
        }
        if (!ShortcutService.TryValidate(_shortcutBindings, out var shortcutError))
        {
            ShowValidation(shortcutError, ShortcutBindingsPanel);
            return;
        }
        if (_shortcutBindings.Any(x => x.Action == ShortcutActions.Bookmark &&
            !_settings.Bookmarks.Any(b => b.Id == x.BookmarkId && !b.IsFolder)))
        {
            ShowValidation("请为每条书签快捷键选择目标书签，或删除未完成的条目。", ShortcutBindingsPanel);
            return;
        }
        var registeredBossKeys = _settings.ShortcutBindings.Where(x => x.Action == ShortcutActions.BossKey)
            .Select(x => ShortcutService.Normalize(x.Gesture)).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var key in _shortcutBindings.Where(x => x.Action == ShortcutActions.BossKey)
                     .Select(x => x.Gesture))
        {
            if (registeredBossKeys.Contains(ShortcutService.Normalize(key))) continue;
            if (GlobalHotkey.IsAvailable(key)) continue;
            ShowValidation($"{key} 已被系统或其他程序占用。", ShortcutBindingsPanel);
            return;
        }
        _settings.HomeUrl = homeUri.AbsoluteUri;
        _settings.Language = (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex);
        _settings.ProxyMode = newMode;
        _settings.ManualProxy = newProxy;
        _settings.PacUrl = newPacUrl;
        _settings.WindowOpacity = OpacitySlider.Value;
        _settings.HighDpiOptimizationEnabled = HighDpiOptimizationBox.IsChecked == true;
        _settings.ContextMenusEnabled = ContextMenusEnabledBox.IsOn;
        _settings.ElementDraggingEnabled = ElementDraggingEnabledBox.IsOn;
        if (_settings.WindowOpacity < 1) _settings.LastTransparentOpacity = _settings.WindowOpacity;
        _settings.SidebarOnLeft = SidebarSideBox.SelectedIndex == 1;
        _settings.SidebarWidth = (int)Math.Round(SidebarWidthSlider.Value);
        _settings.BookmarkBarScale = BookmarkBarScaleSlider.Value;
        _settings.BookmarkBarMode = (BookmarkBarMode)Math.Max(0, BookmarkBarModeBox.SelectedIndex);
        _settings.BookmarksAboveTools = BookmarkOrderBox.SelectedIndex != 1;
        _settings.BookmarkFloatSide = (BookmarkFloatSide)Math.Max(0, BookmarkFloatSideBox.SelectedIndex);
        _settings.BookmarkFloatDisplay = (BookmarkFloatDisplay)Math.Max(0, BookmarkFloatDisplayBox.SelectedIndex);
        _settings.BookmarkEmbeddedDisplay = (BookmarkFloatDisplay)Math.Max(0, BookmarkEmbeddedDisplayBox.SelectedIndex);
        _settings.BookmarkEmbeddedMaxRows = Math.Clamp(BookmarkEmbeddedRowsBox.SelectedIndex + 1, 1, 3);
        _settings.BookmarkFloatShowIcons = BookmarkFloatShowIconsBox.IsChecked == true;
        _settings.BookmarkFloatSurfaceTransparency = BookmarkFloatSurfaceTransparencySlider.Value;
        _settings.BookmarkFloatDocked = BookmarkFloatDockedBox.IsOn;
        _settings.BookmarkFloatDragHandleEnabled = BookmarkFloatDragEnabledBox.IsOn;
        _settings.BookmarkFloatDragHandleOnTop = BookmarkFloatDragPositionBox.SelectedIndex == 1;
        _settings.ColorMode = (ColorMode)Math.Max(0, ColorModeBox.SelectedIndex);
        _settings.SurfaceMode = SelectedSurfaceMode();
        _settings.MaterialStrength = MaterialStrengthSlider.Value;
        _settings.AccentColor = AccentColorBox.Text.Trim().ToUpperInvariant();
        _settings.ShortcutBindings = _shortcutBindings.Select(x => new ShortcutBindingEntry
        {
            Id = x.Id, Gesture = ShortcutService.Normalize(x.Gesture), Action = x.Action,
            BookmarkId = x.BookmarkId
        }).ToList();
        _settings.BackKey = _settings.ForwardKey = _settings.ReloadKey = _settings.HomeKey = string.Empty;
        _settings.IncreaseOpacityKey = _settings.DecreaseOpacityKey = _settings.ToggleTransparencyKey =
            _settings.BossKey = string.Empty;
        _settings.BookmarkShortcuts = [];
        // Keep the editor's draft separate so further edits after Apply remain unapplied.
        _settings.UserScripts = _userScripts.Select(s => new UserScriptEntry
        {
            Id = s.Id, Name = s.Name, Version = s.Version, Enabled = s.Enabled,
            Address = s.Address, Source = s.Source,
            Requires = (s.Requires ?? []).Select(x => new UserScriptRequire { Address = x.Address, Source = x.Source }).ToList(),
            Resources = (s.Resources ?? []).Select(x => new UserScriptResource
            { Name = x.Name, Address = x.Address, ContentType = x.ContentType, Base64 = x.Base64 }).ToList()
        }).ToList();
        _settings.LocalCacheEnabled = LocalCacheEnabledBox.IsOn;
        _settings.CookiesDirectory = cookiesDirectory.Equals(AppServices.DefaultCookiesDirectory, StringComparison.OrdinalIgnoreCase)
            ? string.Empty : cookiesDirectory;
        if (!cacheLocationChanged || !migrateCache)
            _settings.CacheDirectory = cacheDirectory.Equals(AppServices.DefaultCacheDirectory, StringComparison.OrdinalIgnoreCase)
                ? string.Empty : cacheDirectory;
        _applyingSettings = true;
        ApplyButton.IsEnabled = SaveAndCloseButton.IsEnabled = CancelButton.IsEnabled = false;
        try
        {
            if (profileLocationChanged)
                AppServices.Profiles.ScheduleRelocation(AppServices.ProfileName, _selectedProfileDirectory);
            if (cacheLocationChanged && migrateCache)
                AppServices.Profiles.ScheduleCacheCopy(AppServices.ProfileName, AppServices.CurrentCacheDirectory, cacheDirectory);
            else if (cacheLocationChanged)
                AppServices.Profiles.CancelCacheCopy(AppServices.ProfileName);
            _restartPending |= proxyChanged || cacheChanged || directoryChanged;
            var restartRequired = _restartPending;
            if (SettingsSaved is { } save) await save(restartRequired);
            else await AppServices.Settings.SaveAsync();
            AppServices.Debug($"Settings applied; restartRequired={restartRequired}; proxyMode={_settings.ProxyMode}; cacheEnabled={_settings.LocalCacheEnabled}.");
            _restartPending = restartRequired;
            if (cacheLocationChanged && migrateCache || profileLocationChanged)
            {
                var launchMigration = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "Grancypher.exe")) { UseShellExecute = true };
                launchMigration.ArgumentList.Add("--profile");
                launchMigration.ArgumentList.Add(AppServices.ProfileName);
                launchMigration.ArgumentList.Add("--migrate-data");
                launchMigration.ArgumentList.Add("--wait-for-pid");
                launchMigration.ArgumentList.Add(Environment.ProcessId.ToString());
                Process.Start(launchMigration);
                Application.Current.Exit();
                return;
            }
            if (cacheLocationChanged || proxyChanged)
            {
                var confirmation = new ContentDialog
                {
                    XamlRoot = RootGrid.XamlRoot,
                    Title = T("需要重启程序"),
                    Content = T(cacheLocationChanged
                            ? "新缓存目录将在重启后生效。点击确定后程序将自动重启。"
                            : "代理设置将在重启后生效。点击确定后程序将自动重启。"),
                    PrimaryButtonText = T("确定"),
                    CloseButtonText = T("稍后重启")
                };
                if (await confirmation.ShowAsync() == ContentDialogResult.Primary)
                {
                    var launch = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "Grancypher.exe")) { UseShellExecute = true };
                    launch.ArgumentList.Add("--profile");
                    launch.ArgumentList.Add(AppServices.ProfileName);
                    launch.ArgumentList.Add("--wait-for-pid");
                    launch.ArgumentList.Add(Environment.ProcessId.ToString());
                    Process.Start(launch);
                    Application.Current.Exit();
                    return;
                }
            }
            if (closeAfterApplying)
            {
                Close();
                return;
            }
            AppearanceService.Apply(_settings, RootGrid);
            AppearanceService.ApplyBackdrop(this, _settings);
            UpdateMaterialPreview();
            LocalizationService.Apply(RootGrid, _settings.Language);
            RefreshShortcutBindingRows();
            BuildAccentPresets();
            SetAlwaysOnTop(_settings.WindowAlwaysOnTop);
            LocalizationService.SetText(ValidationText, restartRequired
                ? "设置已应用；部分更改将在重启程序后生效。"
                : "设置已应用。", _settings.Language);
            ValidationText.Foreground = (Brush)Application.Current.Resources["SecondaryTextBrush"];
            ValidationText.Visibility = Visibility.Visible;
        }
        catch (Exception ex)
        {
            ShowValidation($"保存失败：{ex.Message}", HomeUrlBox);
        }
        finally
        {
            _applyingSettings = false;
            ApplyButton.IsEnabled = SaveAndCloseButton.IsEnabled = CancelButton.IsEnabled = true;
        }
    }

    private void ShowValidation(string message, FrameworkElement _)
    {
        LocalizationService.SetText(ValidationText, message, _settings.Language);
        ValidationText.Foreground = new SolidColorBrush(Color.FromArgb(255, 182, 74, 74));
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
