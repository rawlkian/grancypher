namespace GranblueBrowser.Models;

public sealed class Bookmark
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string? ParentId { get; set; }
    public bool IsFolder { get; set; }
    public bool ShowInSidebar { get; set; } = true;
    public string IconSource { get; set; } = string.Empty;
    public string Title { get; set; } = string.Empty;
    public string Url { get; set; } = string.Empty;

    public override string ToString() => $"{(IsFolder ? "▸ " : "")}{Title}";
}
