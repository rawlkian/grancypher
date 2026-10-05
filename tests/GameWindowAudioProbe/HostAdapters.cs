using GranblueBrowser.Models;
namespace GranblueBrowser.Services;
internal static class AppServices { public static ProbeSettings Settings { get; } = new(); }
internal sealed class ProbeSettings { public ProbeSettings Current => this; public List<BrowserExtensionEntry> Extensions { get; } = []; }
internal static class ExtensionService { public static bool IsTarou(BrowserExtensionEntry entry) => entry.Name == "Tarou"; }
