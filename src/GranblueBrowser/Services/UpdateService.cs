using System.Diagnostics;
using System.Net;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.IO.Compression;

namespace GranblueBrowser.Services;

public sealed record AppRelease(Version Version, string PageUrl, string Notes, UpdateAsset? Asset);
public sealed record UpdateAsset(string Name, string Url, long Size, string Sha256, bool Installer);

public sealed class UpdateService
{
    public const string Repository = "rawlkian/grancypher-release";
    public static Version CurrentVersion => typeof(UpdateService).Assembly.GetName().Version ?? new(0, 0, 0);
    private readonly HttpClient _http;
    public UpdateService(HttpClient? http = null)
    {
        _http = http ?? new HttpClient { Timeout = TimeSpan.FromMinutes(15) };
        _http.DefaultRequestHeaders.UserAgent.ParseAdd("Grancypher-Updater/1.0");
        _http.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
        _http.DefaultRequestHeaders.TryAddWithoutValidation("X-GitHub-Api-Version", "2022-11-28");
    }

    public async Task<AppRelease?> CheckAsync(CancellationToken cancellationToken = default)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(TimeSpan.FromSeconds(30));
        using var response = await _http.GetAsync($"https://api.github.com/repos/{Repository}/releases/latest", timeout.Token);
        if (response.StatusCode == HttpStatusCode.NotFound)
            throw new InvalidOperationException("未找到公开正式版 Release，请检查更新仓库。");
        if (response.StatusCode == HttpStatusCode.Forbidden || (int)response.StatusCode == 429)
            throw new InvalidOperationException("GitHub 请求受限，请稍后重试。");
        response.EnsureSuccessStatusCode();
        using var json = JsonDocument.Parse(await response.Content.ReadAsStringAsync(timeout.Token));
        return ParseRelease(json.RootElement, CurrentVersion, RuntimeInformation.ProcessArchitecture,
            File.Exists(Path.Combine(AppContext.BaseDirectory, "unins000.exe")));
    }

    public static AppRelease? ParseRelease(JsonElement json, Version current, Architecture architecture, bool installed)
    {
        if (json.GetProperty("draft").GetBoolean() || json.GetProperty("prerelease").GetBoolean()) return null;
        var tag = json.GetProperty("tag_name").GetString() ?? "";
        if (!Version.TryParse(tag.TrimStart('v', 'V'), out var version))
            throw new InvalidDataException("Release 版本号必须采用 v1.2.3 格式。");
        static Version Normalize(Version v) => new(v.Major, v.Minor, Math.Max(v.Build, 0), Math.Max(v.Revision, 0));
        if (Normalize(version) <= Normalize(current)) return null;
        var arch = architecture switch { Architecture.X64 => "x64", Architecture.Arm64 => "arm64", _ => "unsupported" };
        var expected = installed ? $"Grancypher-{tag}-Setup-win-{arch}.exe" : $"Grancypher-{tag}-Portable-win-{arch}.zip";
        UpdateAsset? asset = null;
        foreach (var item in json.GetProperty("assets").EnumerateArray())
        {
            if (!string.Equals(item.GetProperty("name").GetString(), expected, StringComparison.OrdinalIgnoreCase)) continue;
            var url = item.GetProperty("browser_download_url").GetString() ?? "";
            if (!Uri.TryCreate(url, UriKind.Absolute, out var uri) || uri.Scheme != "https" ||
                uri.Host != "github.com" || !uri.AbsolutePath.StartsWith($"/{Repository}/releases/download/", StringComparison.OrdinalIgnoreCase)) continue;
            var digest = item.TryGetProperty("digest", out var d) ? d.GetString() ?? "" : "";
            if (!digest.StartsWith("sha256:", StringComparison.OrdinalIgnoreCase) || digest.Length != 71 ||
                !digest[7..].All(Uri.IsHexDigit)) continue;
            var size = item.GetProperty("size").GetInt64();
            if (size <= 0 || size > 2L * 1024 * 1024 * 1024) continue;
            asset = new(expected, url, size, digest[7..], installed);
            break;
        }
        return new(version, $"https://github.com/{Repository}/releases/tag/{Uri.EscapeDataString(tag)}",
            json.TryGetProperty("body", out var body) ? body.GetString() ?? "" : "", asset);
    }

    public async Task<string> DownloadAsync(UpdateAsset asset, IProgress<double> progress, CancellationToken token)
    {
        var directory = Path.Combine(Path.GetTempPath(), "Grancypher-Updates", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        var path = Path.Combine(directory, asset.Name);
        try
        {
            using var response = await _http.GetAsync(asset.Url, HttpCompletionOption.ResponseHeadersRead, token);
            response.EnsureSuccessStatusCode();
            await using (var input = await response.Content.ReadAsStreamAsync(token))
            await using (var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None, 81920, true))
            using (var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
            {
                var buffer = new byte[81920];
                long total = 0;
                int count;
                while ((count = await input.ReadAsync(buffer, token)) > 0)
                {
                    total += count;
                    if (total > asset.Size) throw new InvalidDataException("更新包长度校验失败。");
                    hash.AppendData(buffer, 0, count);
                    await output.WriteAsync(buffer.AsMemory(0, count), token);
                    progress.Report(total * 100d / asset.Size);
                }
                if (total != asset.Size || !Convert.ToHexString(hash.GetHashAndReset()).Equals(asset.Sha256, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("更新包 SHA-256 校验失败，请重新下载。");
            }
            if (!asset.Installer) await Task.Run(() => ExtractPortable(path, Path.Combine(directory, "payload"), token), token);
            return path;
        }
        catch
        {
            try { Directory.Delete(directory, true); } catch { }
            throw;
        }
    }

    public static void ExtractPortable(string archive, string destination, CancellationToken token = default)
    {
        using var zip = ZipFile.OpenRead(archive);
        var exe = zip.Entries.Where(e => e.FullName.Replace('\\', '/').Split('/').Last().Equals("Grancypher.exe", StringComparison.OrdinalIgnoreCase)).ToArray();
        if (exe.Length != 1) throw new InvalidDataException("免安装包必须包含唯一的 Grancypher.exe。");
        var exeName = exe[0].FullName.Replace('\\', '/');
        var prefix = exeName[..^"Grancypher.exe".Length];
        var root = Path.GetFullPath(destination) + Path.DirectorySeparatorChar;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        long total = 0;
        foreach (var entry in zip.Entries)
        {
            token.ThrowIfCancellationRequested();
            var name = entry.FullName.Replace('\\', '/');
            if (name.EndsWith('/')) continue;
            if (!name.StartsWith(prefix, StringComparison.Ordinal)) throw new InvalidDataException("更新包包含程序目录之外的文件。");
            var relative = name[prefix.Length..];
            if (relative.Split('/').Any(p => p is "" or "." or ".." || p.EndsWith('.') || p.EndsWith(' ') ||
                p.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || p.Contains(':') ||
                new[] { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" }.Contains(p.Split('.')[0], StringComparer.OrdinalIgnoreCase)) ||
                relative.Split('/').Any(p => new[] { "settings.json", "bookmarks.json", "Profiles", "WebView2", "Cache", "Logs", "unins000.exe", "unins000.dat" }.Contains(p, StringComparer.OrdinalIgnoreCase)) ||
                ((entry.ExternalAttributes >> 16) & 0xF000) == 0xA000)
                throw new InvalidDataException("更新包包含不安全路径或用户数据。");
            var target = Path.GetFullPath(Path.Combine(destination, relative));
            if (!target.StartsWith(root, StringComparison.OrdinalIgnoreCase) || !names.Add(target)) throw new InvalidDataException("更新包路径无效或重复。");
            total += entry.Length;
            if (total > 4L * 1024 * 1024 * 1024) throw new InvalidDataException("更新包解压大小超出限制。");
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            entry.ExtractToFile(target, false);
        }
    }

    public async Task StartApplyAsync(string package, bool installer, string profile)
    {
        var executable = Path.Combine(AppContext.BaseDirectory, "Grancypher.exe");
        foreach (var process in Process.GetProcessesByName("Grancypher"))
        {
            using (process)
            {
                if (process.Id == Environment.ProcessId) continue;
                try
                {
                    if (string.Equals(process.MainModule?.FileName, executable, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidOperationException("请先关闭其他账户的程序窗口，再安装更新。");
                }
                catch (System.ComponentModel.Win32Exception) { throw new InvalidOperationException("无法检查其他程序实例，请关闭其他账户后重试。"); }
            }
        }
        var directory = Path.GetDirectoryName(package)!;
        var ready = Path.Combine(directory, "ready.flag");
        if (File.Exists(ready)) File.Delete(ready);
        var script = Path.Combine(directory, "ApplyUpdate.ps1");
        File.Copy(Path.Combine(AppContext.BaseDirectory, "ApplyUpdate.ps1"), script, true);
        File.WriteAllText(Path.Combine(directory, "plan.json"), JsonSerializer.Serialize(new
        {
            Pid = Environment.ProcessId, Target = Path.TrimEndingDirectorySeparator(AppContext.BaseDirectory),
            Package = package, Installer = installer, Profile = profile
        }));
        var command = "& '" + script.Replace("'", "''") + "'";
        var start = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0", "powershell.exe"))
        { UseShellExecute = false, CreateNoWindow = true };
        foreach (var arg in new[] { "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-EncodedCommand", Convert.ToBase64String(Encoding.Unicode.GetBytes(command)) }) start.ArgumentList.Add(arg);
        using var updater = Process.Start(start) ?? throw new IOException("无法启动更新程序。");
        for (var attempt = 0; attempt < 100; attempt++)
        {
            if (File.Exists(ready)) return;
            if (updater.HasExited) throw new IOException("更新程序未能启动，请检查系统 PowerShell 策略。");
            await Task.Delay(100);
        }
        try { updater.Kill(); } catch { }
        throw new IOException("启动更新程序超时。");
    }
}
