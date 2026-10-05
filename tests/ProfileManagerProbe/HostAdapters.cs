namespace GranblueBrowser.Services;
public static class AppServices
{
    public static string TestRoot { get; } = Path.Combine(Path.GetTempPath(), "Grancypher-manager-probe-" + Guid.NewGuid().ToString("N"));
    public static ProfileService Profiles { get; } = new(Path.Combine(TestRoot, "install"), Path.Combine(TestRoot, "data"));
    public static SettingsService Settings { get; } = new(Path.Combine(TestRoot, "settings"));
    public static string ProfileName { get; set; } = ProfileService.DefaultProfile;
    public static void Log(string message) => Console.WriteLine(message);
}
public static class ShortcutService { public static string Normalize(string value) => value; }
