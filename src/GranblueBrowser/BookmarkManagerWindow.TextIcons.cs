using System.Globalization;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace GranblueBrowser;

public sealed partial class BookmarkManagerWindow
{
    private readonly Button _customIcon = new() { Content = "自定义文字图标…" };
    private readonly Button _defaultIcon = new() { Content = "使用默认图标" };
    private readonly Border _iconPreview = new() { Width = 32, Height = 32 };
    private readonly TextBlock _iconHint = new()
    {
        VerticalAlignment = VerticalAlignment.Center, FontSize = 12, TextWrapping = TextWrapping.Wrap,
        Tag = "user-content"
    };
    private string _iconText = string.Empty;
    private string _iconColor = AppSettings.DefaultAccentColor;
    private bool _loadingEditor;

    private void UpdateIconPreview()
    {
        _iconPreview.Child = _selected is null ? null : BookmarkVisuals.Create(new Bookmark
        {
            Title = _title.Text, IsFolder = _selected.IsFolder,
            IconSource = _icon.Text, IconText = _iconText, IconColor = _iconColor
        }, 32);
        _iconHint.Text = string.IsNullOrEmpty(_iconText)
            ? LocalizationService.Translate("图标预览", _settings.Language)
            : string.Format(LocalizationService.Translate("文字图标：{0}", _settings.Language), _iconText);
    }

    private async Task EditTextIconAsync()
    {
        if (_selected is null) return;
        var selected = _selected;
        var color = string.IsNullOrEmpty(_iconText) ? _settings.AccentColor : _iconColor;
        var text = new TextBox
        {
            Name = "BookmarkIconTextBox", Header = "显示文字（最多4个字）", Text = _iconText,
            PlaceholderText = "例如：碧、共斗、素材库、每日任务"
        };
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = new SolidColorBrush(Windows.UI.Color.FromArgb(255, 194, 69, 78)), Tag = "user-content" };
        var large = new Border { Width = 84, Height = 84 };
        var small = new Border { Width = 16, Height = 16, VerticalAlignment = VerticalAlignment.Center };
        var medium = new Border { Width = 24, Height = 24, VerticalAlignment = VerticalAlignment.Center };
        var preview = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 18, HorizontalAlignment = HorizontalAlignment.Center };
        preview.Children.Add(large);
        preview.Children.Add(small);
        preview.Children.Add(medium);
        var presets = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        var picker = new ColorPicker
        {
            Name = "BookmarkIconColorPicker", IsAlphaEnabled = false, IsColorChannelTextInputVisible = false,
            Color = BookmarkTextIcon.ParseColor(color), Visibility = Visibility.Collapsed
        };
        var custom = new Button { Content = "自选颜色…", HorizontalAlignment = HorizontalAlignment.Left };
        custom.Click += (_, _) => picker.Visibility = picker.Visibility == Visibility.Visible ? Visibility.Collapsed : Visibility.Visible;
        var panel = new StackPanel { Spacing = 12, MinWidth = 300 };
        panel.Children.Add(text);
        panel.Children.Add(new TextBlock
        {
            Text = "按字数自动排版：单字居中、双字并排、三字上一下二、四字两行两列。",
            FontSize = 12, TextWrapping = TextWrapping.Wrap
        });
        panel.Children.Add(preview);
        panel.Children.Add(error);
        panel.Children.Add(new TextBlock { Text = "图标颜色", FontSize = 13 });
        panel.Children.Add(presets);
        panel.Children.Add(custom);
        panel.Children.Add(picker);
        var dialog = new ContentDialog
        {
            XamlRoot = _root.XamlRoot, RequestedTheme = _root.ActualTheme,
            Title = "自定义文字图标", Content = new ScrollViewer
            {
                Content = panel, MaxHeight = Math.Max(180, _root.ActualHeight - 230),
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled
            },
            PrimaryButtonText = "使用此图标", CloseButtonText = "取消", DefaultButton = ContentDialogButton.Primary
        };
        void RefreshPreview()
        {
            var value = text.Text.Trim();
            var count = StringInfo.ParseCombiningCharacters(value).Length;
            dialog.IsPrimaryButtonEnabled = count is >= 1 and <= 4;
            error.Text = count > 4 ? LocalizationService.Translate("图标文字最多输入4个字。", _settings.Language) : string.Empty;
            var draft = new Bookmark { IconText = Bookmark.NormalizeIconText(value), IconColor = color, Title = "?" };
            large.Child = BookmarkVisuals.Create(draft, 84);
            small.Child = BookmarkVisuals.Create(draft, 16);
            medium.Child = BookmarkVisuals.Create(draft, 24);
            foreach (var button in presets.Children.OfType<Button>())
                button.BorderBrush = (Brush)Application.Current.Resources[Equals(button.Tag, color) ? "PrimaryTextBrush" : "HairlineBrush"];
        }
        foreach (var (name, hex) in AccentPalette.Presets)
        {
            var swatch = new Button
            {
                Width = 30, Height = 30, MinWidth = 30, MinHeight = 30, Padding = new Thickness(0),
                CornerRadius = new CornerRadius(15), Background = new SolidColorBrush(BookmarkTextIcon.ParseColor(hex)),
                BorderThickness = new Thickness(2), Tag = hex
            };
            ToolTipService.SetToolTip(swatch, LocalizationService.Translate(name, _settings.Language));
            swatch.Click += (_, _) =>
            {
                color = hex;
                picker.Color = BookmarkTextIcon.ParseColor(hex);
                picker.Visibility = Visibility.Collapsed;
                RefreshPreview();
            };
            presets.Children.Add(swatch);
        }
        text.TextChanged += (_, _) => RefreshPreview();
        picker.ColorChanged += (_, args) =>
        {
            color = $"#{args.NewColor.R:X2}{args.NewColor.G:X2}{args.NewColor.B:X2}";
            RefreshPreview();
        };
        LocalizationService.Apply(dialog, _settings.Language);
        RefreshPreview();
        if (await dialog.ShowAsync() != ContentDialogResult.Primary || !ReferenceEquals(_selected, selected)) return;
        _loadingEditor = true;
        _icon.Text = string.Empty;
        _iconText = Bookmark.NormalizeIconText(text.Text);
        _iconColor = color;
        _loadingEditor = false;
        UpdateIconPreview();
    }
}
