namespace GranblueBrowser.Models;

public sealed class BrowserExtensionEntry
{
    public string FolderPath { get; set; } = string.Empty;
    public string Name { get; set; } = string.Empty;
    public string Version { get; set; } = string.Empty;
    public bool Enabled { get; set; } = true;
    public string ExtensionId { get; set; } = string.Empty;
    public string PopupPage { get; set; } = string.Empty;
    public string OptionsPage { get; set; } = string.Empty;
    public string IconPath { get; set; } = string.Empty;
}
