namespace GranblueBrowser.Models;

public sealed class UserScriptEntry
{
    public string Id { get; set; } = Guid.NewGuid().ToString("N");
    public string Name { get; set; } = string.Empty;
    public string Version { get; set; } = string.Empty;
    public bool Enabled { get; set; } = true;
    public string Address { get; set; } = string.Empty;
    public string Source { get; set; } = string.Empty;
    public List<UserScriptRequire> Requires { get; set; } = [];
    public List<UserScriptResource> Resources { get; set; } = [];
}

public sealed class UserScriptRequire
{
    public string Address { get; set; } = string.Empty;
    public string Source { get; set; } = string.Empty;
}

public sealed class UserScriptResource
{
    public string Name { get; set; } = string.Empty;
    public string Address { get; set; } = string.Empty;
    public string ContentType { get; set; } = string.Empty;
    public string Base64 { get; set; } = string.Empty;
}
