using GranblueBrowser.Services;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

if (args.Length >= 2 && args[0] == "--profile")
{
    File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "restarted.txt"), args[1]);
    return;
}

static void Assert(bool condition, string message) { if (!condition) throw new Exception(message); }
static JsonDocument Release(string tag = "v0.3.7", bool prerelease = false, string? digest = null, string? url = null) => JsonDocument.Parse(JsonSerializer.Serialize(new
{
    tag_name = tag, draft = false, prerelease, body = "Notes",
    assets = new[] { new { name = $"Grancypher-{tag}-Portable-win-x64.zip", size = 12,
        browser_download_url = url ?? $"https://github.com/{UpdateService.Repository}/releases/download/{tag}/package.zip",
        digest = digest ?? "sha256:" + new string('a', 64) } }
}));
using (var json = Release())
{
    Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 6), Architecture.X64, false)?.Asset is not null, "x64 portable");
    Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 7, 0), Architecture.X64, false) is null, "normalized versions");
    Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 8), Architecture.X64, false) is null, "no downgrade");
    Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 6), Architecture.Arm64, false)?.Asset is null, "architecture mismatch");
    Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 6), Architecture.X64, true)?.Asset is null, "no portable package for installed app");
}
using (var json = Release(prerelease: true)) Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 6), Architecture.X64, false) is null, "ignore prerelease");
using (var json = Release(digest: "")) Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 6), Architecture.X64, false)?.Asset is null, "require digest");
using (var json = Release(url: "https://example.com/package.zip")) Assert(UpdateService.ParseRelease(json.RootElement, new(0, 3, 6), Architecture.X64, false)?.Asset is null, "require repository URL");
var temp = Path.Combine(Path.GetTempPath(), "GrancypherUpdateProbe-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(temp);
try
{
    foreach (var bad in new[] { "../outside.dll", "settings.json", "settings.json.", "settings.json ", "CON.txt", "Cache/data.body", "WebView2/Cookies", "Assets/../../outside.dll", "file:stream", "Assets/FILE.dll" })
    {
        var zipPath = Path.Combine(temp, "test.zip");
        using (var zip = ZipFile.Open(zipPath, ZipArchiveMode.Create))
        {
            using (var writer = new StreamWriter(zip.CreateEntry("Grancypher.exe").Open())) writer.Write("app");
            using (var writer = new StreamWriter(zip.CreateEntry("Assets/file.dll").Open())) writer.Write("dll");
            using (var writer = new StreamWriter(zip.CreateEntry(bad).Open())) writer.Write("bad");
        }
        try { UpdateService.ExtractPortable(zipPath, Path.Combine(temp, "out")); throw new Exception("Accepted unsafe zip: " + bad); }
        catch (InvalidDataException) { }
        File.Delete(zipPath);
        Directory.Delete(Path.Combine(temp, "out"), true);
    }
    var safeZip = Path.Combine(temp, "safe.zip");
    using (var zip = ZipFile.Open(safeZip, ZipArchiveMode.Create))
    {
        using var writer = new StreamWriter(zip.CreateEntry("Grancypher/Grancypher.exe").Open()); writer.Write("app");
    }
    UpdateService.ExtractPortable(safeZip, Path.Combine(temp, "safe"));
    Assert(File.Exists(Path.Combine(temp, "safe", "Grancypher.exe")), "strip top level directory");
    var bytes = Encoding.UTF8.GetBytes("valid installer bytes");
    var hash = Convert.ToHexString(SHA256.HashData(bytes));
    var service = new UpdateService(new HttpClient(new FakeHandler(bytes)));
    var asset = new UpdateAsset("setup.exe", "https://github.com/test", bytes.Length, hash, true);
    var package = await service.DownloadAsync(asset, new Progress<double>(), CancellationToken.None);
    Assert(File.ReadAllBytes(package).SequenceEqual(bytes), "download verified");
    Directory.Delete(Path.GetDirectoryName(package)!, true);
    try { await service.DownloadAsync(asset with { Sha256 = new string('0', 64) }, new Progress<double>(), CancellationToken.None); throw new Exception("Accepted wrong hash"); }
    catch (InvalidDataException) { }
    try { await service.DownloadAsync(asset with { Size = bytes.Length - 1 }, new Progress<double>(), CancellationToken.None); throw new Exception("Accepted wrong size"); }
    catch (InvalidDataException) { }
    if (args.Contains("--live"))
    {
        using var http = new HttpClient();
        http.DefaultRequestHeaders.UserAgent.ParseAdd("Grancypher-UpdateProbe");
        using var latest = JsonDocument.Parse(await http.GetStringAsync($"https://api.github.com/repos/{UpdateService.Repository}/releases/latest"));
        var portable = UpdateService.ParseRelease(latest.RootElement, new(0, 0, 0), Architecture.X64, false)!;
        var installer = UpdateService.ParseRelease(latest.RootElement, new(0, 0, 0), Architecture.X64, true)!;
        Assert(portable.Asset is not null && installer.Asset is not null, "live asset matching");
        var livePackage = await new UpdateService().DownloadAsync(portable.Asset!, new Progress<double>(), CancellationToken.None);
        Assert(File.Exists(Path.Combine(Path.GetDirectoryName(livePackage)!, "payload", "Grancypher.exe")), "live zip layout and digest");
        Directory.Delete(Path.GetDirectoryName(livePackage)!, true);
        Console.WriteLine($"Live release {portable.Version}: installer and portable matched; portable verified and extracted.");
    }
    Console.WriteLine("Update probes passed.");
}
finally { Directory.Delete(temp, true); }

sealed class FakeHandler(byte[] content) : HttpMessageHandler
{
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token) => Task.FromResult(new HttpResponseMessage(System.Net.HttpStatusCode.OK) { Content = new ByteArrayContent(content) });
}
