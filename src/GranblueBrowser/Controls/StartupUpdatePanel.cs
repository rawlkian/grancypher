using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using System.Text.RegularExpressions;

namespace GranblueBrowser.Controls;

internal sealed class StartupUpdatePanel : UserControl
{
    private readonly TextBlock _error = new() { Visibility = Visibility.Collapsed, TextWrapping = TextWrapping.Wrap,
        FontSize = 12, Foreground = new SolidColorBrush(Windows.UI.Color.FromArgb(255, 225, 93, 111)), Tag = "user-content" };

    public void ShowSaveError(string message)
    {
        _error.Text = message;
        _error.Visibility = Visibility.Visible;
        ((ScrollViewer)Content).ChangeView(null, 0, null, true);
    }
    public StartupUpdatePanel(AppRelease release, AppLanguage language, double availableHeight, double availableWidth)
    {
        string T(string text) => LocalizationService.Translate(text, language);
        Brush Brush(string key) => (Brush)Application.Current.Resources[key];
        TextBlock Text(string value, double size, string brush = "PrimaryTextBrush") => new()
        {
            Text = value, FontSize = size, Foreground = Brush(brush), TextWrapping = TextWrapping.Wrap,
            Tag = "user-content"
        };
        var content = new StackPanel { Spacing = 16 };
        content.Children.Add(_error);
        var heading = new Grid { ColumnSpacing = 14 };
        heading.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        heading.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        heading.Children.Add(new Border
        {
            Width = 58, Height = 58, CornerRadius = new CornerRadius(16), Background = Brush("SidebarBrush"),
            Child = new Image { Source = new BitmapImage(new Uri("ms-appx:///Assets/GranblueLogoTransparent.png")),
                Width = 48, Height = 40, Stretch = Stretch.Uniform }
        });
        var title = new StackPanel { Spacing = 3, VerticalAlignment = VerticalAlignment.Center };
        title.Children.Add(Text("GRANCYPHER", 10, "SecondaryTextBrush"));
        var headline = Text(T("有新版本可用"), 22);
        headline.FontWeight = Microsoft.UI.Text.FontWeights.SemiBold;
        title.Children.Add(headline);
        Grid.SetColumn(title, 1);
        heading.Children.Add(title);
        content.Children.Add(heading);

        var versions = new Grid { ColumnSpacing = 12 };
        versions.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        versions.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        versions.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        void VersionCard(int column, string label, string version, bool latest)
        {
            var body = new StackPanel { Spacing = 4 };
            body.Children.Add(Text(T(label), 11, "SecondaryTextBrush"));
            var number = Text(version, 19);
            number.FontWeight = Microsoft.UI.Text.FontWeights.SemiBold;
            body.Children.Add(number);
            var card = new Border
            {
                Padding = new Thickness(14, 10, 14, 10), CornerRadius = new CornerRadius(12),
                Background = Brush(latest ? "SidebarBrush" : "CardBrush"), BorderThickness = new Thickness(1),
                BorderBrush = Brush(latest ? "GranblueAccentBrush" : "HairlineBrush"), Child = body
            };
            Grid.SetColumn(card, column);
            versions.Children.Add(card);
        }
        VersionCard(0, "当前版本", UpdateService.CurrentVersion.ToString(3), false);
        var arrow = new FontIcon { Glyph = "\uE72A", FontSize = 14, Foreground = Brush("SecondaryTextBrush"), VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(arrow, 1);
        versions.Children.Add(arrow);
        VersionCard(2, "最新版本", release.Version.ToString(), true);
        content.Children.Add(versions);

        var notes = new StackPanel { Spacing = 7 };
        notes.Children.Add(Text(T("更新内容"), 12, "SecondaryTextBrush"));
        var lines = release.Notes.Split('\n').Select(line => line.Trim())
            .Where(line => line.Length > 0 && !line.StartsWith('#')).Take(8).ToArray();
        if (lines.Length == 0) lines = [T("打开发布页查看本次更新详情。")];
        foreach (var line in lines)
        {
            // Release notes are untrusted plain text, never executable markup.
            var value = Regex.Replace(line.TrimStart('-', '*', ' '), @"\[([^\]]+)\]\([^)]*\)", "$1").Replace("**", "").Replace("`", "");
            notes.Children.Add(Text(value.Length > 600 ? value[..600] + "…" : value, 12));
        }
        content.Children.Add(new Border
        {
            Padding = new Thickness(14), CornerRadius = new CornerRadius(12), Background = Brush("CardBrush"),
            BorderBrush = Brush("HairlineBrush"), BorderThickness = new Thickness(1),
            Child = new ScrollViewer { Content = notes, MaxHeight = 180, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollMode = ScrollMode.Disabled, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled }
        });
        content.Children.Add(Text(T(release.Asset is null
            ? "未找到适配当前架构且可校验的更新包，请前往 Release 手动下载。"
            : "更新会先下载并校验，安装前再由你确认。"), 11, "SecondaryTextBrush"));
        content.Children.Add(Text(T("跳过后不再提醒此版本；有更新的版本时会再次提醒。"), 11, "SecondaryTextBrush"));
        Content = new ScrollViewer
        {
            Content = content, MaxHeight = Math.Clamp(availableHeight - 180, 180, 480),
            MinWidth = Math.Clamp(availableWidth - 64, 240, 360),
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollMode = ScrollMode.Disabled, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled
        };
    }
}
