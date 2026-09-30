namespace GranblueBrowser.Models;

public sealed class BookmarkShortcutEntry
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string Gesture { get; set; } = string.Empty;
    public string BookmarkId { get; set; } = string.Empty;
}
