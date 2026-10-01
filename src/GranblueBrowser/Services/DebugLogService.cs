using System.Text;

namespace GranblueBrowser.Services;

public static class DebugLogService
{
    private const string MarkerName = "debug.enabled";
    private static readonly Mutex WriteMutex = new(false, @"Local\Grancypher.DebugLog");

    public static string FilePath(string profileDirectory) => Path.Combine(profileDirectory, "Logs", "debug.log");
    public static bool IsEnabled(string profileDirectory) => File.Exists(Path.Combine(profileDirectory, MarkerName));

    public static void Enable(string profileDirectory)
    {
        Directory.CreateDirectory(profileDirectory);
        Directory.CreateDirectory(Path.GetDirectoryName(FilePath(profileDirectory))!);
        File.WriteAllText(Path.Combine(profileDirectory, MarkerName), "enabled");
        try { Write(profileDirectory, "Debug logging enabled."); }
        catch
        {
            File.Delete(Path.Combine(profileDirectory, MarkerName));
            throw;
        }
    }

    public static string Disable(string profileDirectory)
    {
        try { Write(profileDirectory, "Debug logging disabled by user."); }
        finally { File.Delete(Path.Combine(profileDirectory, MarkerName)); }
        return FilePath(profileDirectory);
    }

    public static void Write(string profileDirectory, string message)
    {
        if (!IsEnabled(profileDirectory)) return;
        var acquired = false;
        try
        {
            try { acquired = WriteMutex.WaitOne(TimeSpan.FromSeconds(5)); }
            catch (AbandonedMutexException) { acquired = true; }
            if (!acquired) throw new TimeoutException("Debug log is busy.");
            var path = FilePath(profileDirectory);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.AppendAllText(path,
                $"{DateTimeOffset.Now:O} [PID {Environment.ProcessId}] {message}{Environment.NewLine}", Encoding.UTF8);
        }
        finally { if (acquired) WriteMutex.ReleaseMutex(); }
    }
}
