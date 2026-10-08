using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;
using Windows.UI;

namespace GranblueBrowser.Services;

internal enum SidebarIconKind
{
    Bookmarks, Favorite, More, Split, Fit, Pin, Settings,
    Back, Reload, Home, About, Folder, QuickAccess, Accounts, NewWindow, Memo
}

// Compact, two-tone Fluent-style vectors for the 24px sidebar controls.
internal static class ColorfulIcons
{
    public static FrameworkElement Create(SidebarIconKind kind, double size = 16) =>
        ThemeSvgIcons.Create(kind, size);

    public static FrameworkElement BookmarkInitials(string initials, double size = 16)
    {
        var root = new Grid { Width = size, Height = size };
        root.Children.Add(new Border
        {
            Width = size, Height = size, CornerRadius = new CornerRadius(size * 0.28),
            Background = Brush("#E6EEFA"), BorderBrush = Brush("#B5CCE7"),
            BorderThickness = new Thickness(0.5)
        });
        root.Children.Add(new TextBlock
        {
            Text = initials, FontSize = initials.Length > 1 ? size * 0.43 : size * 0.58,
            FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
            Foreground = Brush("#315C8B"), TextAlignment = TextAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Stretch
        });
        return root;
    }

    private static FrameworkElement Badge(string glyph, string background, string ink,
        string accent, double size)
    {
        var root = new Grid { Width = size, Height = size };
        root.Children.Add(new Border
        {
            Width = size, Height = size,
            CornerRadius = new CornerRadius(size * 0.3),
            Background = Brush(background)
        });
        root.Children.Add(new Border
        {
            Width = size * 0.27, Height = size * 0.27,
            CornerRadius = new CornerRadius(size * 0.14), Background = Brush(accent),
            HorizontalAlignment = HorizontalAlignment.Right,
            VerticalAlignment = VerticalAlignment.Bottom,
            Margin = new Thickness(0, 0, size * 0.07, size * 0.07)
        });
        root.Children.Add(new FontIcon
        {
            Glyph = glyph, FontSize = size * 0.68,
            Foreground = Brush(ink),
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center
        });
        return root;
    }

    private static FrameworkElement More(double size)
    {
        var root = new Grid { Width = size, Height = size };
        root.Children.Add(new Border
        {
            Width = size, Height = size,
            CornerRadius = new CornerRadius(size * 0.3), Background = Brush("#E7F2FB")
        });
        var dots = new StackPanel
        {
            Orientation = Orientation.Horizontal, Spacing = size * 0.1,
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center
        };
        foreach (var color in new[] { "#4C82BA", "#58B4CF", "#F1B85A" })
            dots.Children.Add(new Border
            {
                Width = size * 0.19, Height = size * 0.19,
                CornerRadius = new CornerRadius(size * 0.1), Background = Brush(color)
            });
        root.Children.Add(dots);
        return root;
    }

    private static FrameworkElement Split(double size)
    {
        var root = new Grid { Width = size, Height = size };
        root.Children.Add(new Border
        {
            Width = size * 0.64, Height = size * 0.75,
            CornerRadius = new CornerRadius(size * 0.13),
            Background = Brush("#A7E0E8"), BorderBrush = Brush("#338AA8"),
            BorderThickness = new Thickness(size * 0.085),
            HorizontalAlignment = HorizontalAlignment.Left,
            VerticalAlignment = VerticalAlignment.Bottom,
            Margin = new Thickness(size * 0.08, 0, 0, size * 0.07)
        });
        root.Children.Add(new Border
        {
            Width = size * 0.64, Height = size * 0.75,
            CornerRadius = new CornerRadius(size * 0.13),
            Background = Brush("#D7E8FD"), BorderBrush = Brush("#4C77BD"),
            BorderThickness = new Thickness(size * 0.085),
            HorizontalAlignment = HorizontalAlignment.Right,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, size * 0.07, size * 0.07, 0)
        });
        return root;
    }

    private static FrameworkElement Fit(double size)
    {
        var root = new Grid { Width = size, Height = size };
        root.Children.Add(new Border
        {
            Width = size, Height = size,
            CornerRadius = new CornerRadius(size * 0.29), Background = Brush("#E6F2FB")
        });
        var canvas = new Canvas { Width = 16, Height = 16 };
        canvas.Children.Add(Line([new Point(2.5, 6), new Point(2.5, 2.5), new Point(6, 2.5)], "#3985B7"));
        canvas.Children.Add(Line([new Point(10, 13.5), new Point(13.5, 13.5), new Point(13.5, 10)], "#3985B7"));
        canvas.Children.Add(Line([new Point(5, 11), new Point(11, 5)], "#E4A944"));
        root.Children.Add(new Viewbox { Width = size, Height = size, Child = canvas });
        return root;
    }

    private static Polyline Line(IEnumerable<Point> points, string color)
    {
        var line = new Polyline
        {
            Stroke = Brush(color), StrokeThickness = 1.8,
            StrokeStartLineCap = PenLineCap.Round, StrokeEndLineCap = PenLineCap.Round,
            StrokeLineJoin = PenLineJoin.Round
        };
        foreach (var point in points) line.Points.Add(point);
        return line;
    }

    private static Brush Brush(string hex) => new SolidColorBrush(Color.FromArgb(255,
        Convert.ToByte(hex.Substring(1, 2), 16),
        Convert.ToByte(hex.Substring(3, 2), 16),
        Convert.ToByte(hex.Substring(5, 2), 16)));
}
