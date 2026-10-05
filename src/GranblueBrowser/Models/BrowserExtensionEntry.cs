namespace GranblueBrowser.Models;

public sealed class BrowserExtensionEntry
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string FolderPath { get; set; } = string.Empty;
    public string Name { get; set; } = string.Empty;
    public string Version { get; set; } = string.Empty;
    public bool Enabled { get; set; } = true;
    public string ExtensionId { get; set; } = string.Empty;
    public string PopupPage { get; set; } = string.Empty;
    public string OptionsPage { get; set; } = string.Empty;
    public string IconPath { get; set; } = string.Empty;
    public string SidePanelPage { get; set; } = string.Empty;
    public bool PinnedToToolbar { get; set; } = true;
    public ExtensionSiteAccess SiteAccess { get; set; } = ExtensionSiteAccess.RequestedSites;
    public List<string> AllowedSites { get; set; } = [];
    public bool AllowUserScripts { get; set; }
    public bool AllowFileAccess { get; set; }
    public List<string> GrantedOptionalPermissions { get; set; } = [];
    public string ManifestKey { get; set; } = string.Empty;
    public string LoadedFolderPath { get; set; } = string.Empty;
    [System.Text.Json.Serialization.JsonIgnore]
    public List<string> Permissions { get; set; } = [];
    [System.Text.Json.Serialization.JsonIgnore]
    public List<string> OptionalPermissions { get; set; } = [];
    [System.Text.Json.Serialization.JsonIgnore]
    public List<string> RequestedSites { get; set; } = [];
    [System.Text.Json.Serialization.JsonIgnore]
    public string LoadError { get; set; } = string.Empty;
    [System.Text.Json.Serialization.JsonIgnore]
    public bool IsLoaded { get; set; }
    [System.Text.Json.Serialization.JsonIgnore]
    public bool IsLoading { get; set; }
    [System.Text.Json.Serialization.JsonIgnore]
    public string ActionToken { get; set; } = string.Empty;
    public string NotificationAudioToken { get; set; } = string.Empty;
}

public enum ExtensionSiteAccess { RequestedSites, SelectedSites, NoSites }
