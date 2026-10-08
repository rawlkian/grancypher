using System.Globalization;
using System.Text;
using GranblueBrowser.Models;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace GranblueBrowser.Services;

public static class BookmarkVisuals
{
    public static UIElement Create(Bookmark bookmark, int size = 16)
    {
        if (!string.IsNullOrWhiteSpace(bookmark.IconText))
            return new Image { Source = BookmarkTextIcon.CreateBitmap(bookmark), Width = size, Height = size };
        if (!string.IsNullOrWhiteSpace(bookmark.IconSource))
        {
            try
            {
                var uri = new Uri(bookmark.IconSource, UriKind.Absolute);
                if (uri.Scheme is "http" or "https")
                {
                    return new Image { Source = new BitmapImage(uri), Width = size, Height = size };
                }
                if (uri.IsFile)
                {
                    var bitmap = new BitmapImage();
                    var image = new Image { Source = bitmap, Width = size, Height = size };
                    _ = LoadFileAsync(bitmap, uri.LocalPath);
                    return image;
                }
            }
            catch (UriFormatException) { }
        }
        return bookmark.IsFolder
            ? ColorfulIcons.Create(SidebarIconKind.Folder, size)
            : ColorfulIcons.BookmarkInitials(Initials(bookmark.Title), size);
    }

    public static IconElement CreateMenuIcon(Bookmark bookmark)
    {
        if (!string.IsNullOrWhiteSpace(bookmark.IconText))
            return new ImageIcon { Source = BookmarkTextIcon.CreateBitmap(bookmark) };
        if (Uri.TryCreate(bookmark.IconSource, UriKind.Absolute, out var uri))
        {
            if (uri.Scheme is "http" or "https") return new ImageIcon { Source = new BitmapImage(uri) };
            if (uri.IsFile)
            {
                var bitmap = new BitmapImage();
                _ = LoadFileAsync(bitmap, uri.LocalPath);
                return new ImageIcon { Source = bitmap };
            }
        }
        if (bookmark.IsFolder)
            return ThemeSvgIcons.CreateMenuIcon(SidebarIconKind.Folder, 16);
        return new FontIcon
        {
            Glyph = Initials(bookmark.Title),
            FontFamily = new FontFamily("Microsoft YaHei"),
            FontSize = 11,
            Foreground = (Microsoft.UI.Xaml.Media.Brush)Application.Current.Resources["PrimaryTextBrush"]
        };
    }

    private static async Task LoadFileAsync(BitmapImage bitmap, string path)
    {
        try
        {
            var file = await Windows.Storage.StorageFile.GetFileFromPathAsync(path);
            using var stream = await file.OpenReadAsync();
            await bitmap.SetSourceAsync(stream);
        }
        catch (Exception ex)
        {
            AppServices.Log($"Could not load bookmark icon {path}: {ex.Message}");
        }
    }

    public static string Initials(string title)
    {
        var elements = StringInfo.GetTextElementEnumerator(title.Trim());
        if (!elements.MoveNext()) return "?";
        var first = elements.GetTextElement();
        var rune = first.EnumerateRunes().First();
        if (rune.Value is >= 0x2E80 and <= 0x9FFF or >= 0xAC00 and <= 0xD7AF or >= 0xF900 and <= 0xFAFF or >= 0xFF01 and <= 0xFF60)
            return first;
        return elements.MoveNext() ? first + elements.GetTextElement() : first;
    }
}
