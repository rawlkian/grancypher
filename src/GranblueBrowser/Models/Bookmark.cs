using System.Globalization;

namespace GranblueBrowser.Models;

public sealed class Bookmark
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string? ParentId { get; set; }
    public bool IsFolder { get; set; }
    public bool ShowInSidebar { get; set; } = true;
    public string IconSource { get; set; } = string.Empty;
    public string IconText { get; set; } = string.Empty;
    public string IconColor { get; set; } = AppSettings.DefaultAccentColor;
    public string Title { get; set; } = string.Empty;
    public string Url { get; set; } = string.Empty;

    public override string ToString() => $"{(IsFolder ? "▸ " : "")}{Title}";

    public static string NormalizeIconText(string? text)
    {
        text = (text ?? string.Empty).Trim();
        var elements = StringInfo.ParseCombiningCharacters(text);
        return elements.Length > 4 ? text[..elements[4]] : text;
    }
}
