namespace GranblueBrowser.Models;

public sealed class ShortcutBindingEntry
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string Gesture { get; set; } = string.Empty;
    public string Action { get; set; } = ShortcutActions.Back;
    public string BookmarkId { get; set; } = string.Empty;
}

public static class ShortcutActions
{
    public const string Back = "Back";
    public const string Forward = "Forward";
    public const string Reload = "Reload";
    public const string Home = "Home";
    public const string QuickAccess = "QuickAccess";
    public const string IncreaseOpacity = "IncreaseOpacity";
    public const string DecreaseOpacity = "DecreaseOpacity";
    public const string ToggleTransparency = "ToggleTransparency";
    public const string BossKey = "BossKey";
    public const string Bookmark = "Bookmark";
}
