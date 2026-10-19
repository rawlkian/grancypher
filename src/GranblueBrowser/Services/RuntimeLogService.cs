using System.Text.Json;

namespace GranblueBrowser.Services;

internal static class RuntimeLogService
{
    public static bool ReadEnabled(string settingsPath)
    {
        // Read only this preference before App's first log message. Do not load,
        // normalize or save settings during static application initialization.
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(settingsPath));
            return document.RootElement.ValueKind == JsonValueKind.Object &&
                document.RootElement.TryGetProperty(nameof(Models.AppSettings.RuntimeLogEnabled), out var value) &&
                value.ValueKind == JsonValueKind.True;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return false;
        }
    }

    public static string FilePath(string profileDirectory) =>
        Path.Combine(profileDirectory, "Logs", $"app-{DateTime.Now:yyyyMMdd}.log");

    public static void Write(string profileDirectory, bool enabled, string message)
    {
        if (!enabled) return;
        var path = FilePath(profileDirectory);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.AppendAllText(path, $"{DateTimeOffset.Now:O} {message}{Environment.NewLine}");
    }
}
