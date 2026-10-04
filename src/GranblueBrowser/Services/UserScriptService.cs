using System.Text.Json;
using System.Text.RegularExpressions;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public static class UserScriptService
{
    private const int MaxScriptBytes = 2_000_000;
    private const int MaxAssets = 24;
    private const int MaxTotalAssetBytes = 12_000_000;
    private static readonly HttpClient Client = new() { Timeout = TimeSpan.FromSeconds(30) };
    private static readonly Regex MetadataBlock = new(@"(?s)//\s*==UserScript==(?<body>.*?)//\s*==/UserScript==", RegexOptions.Compiled);
    private static readonly Regex MetadataLine = new(@"^[ \t]*//[ \t]*@([\w-]+)(?:[ \t]+(.*?))?[ \t]*$", RegexOptions.Multiline | RegexOptions.Compiled);

    private static string Header(string source) => MetadataBlock.Match(source) is { Success: true } match
        ? match.Groups["body"].Value : string.Empty;

    public static string? Metadata(string source, string key) => MetadataLine.Matches(Header(source))
        .Select(m => (Key: m.Groups[1].Value, Value: m.Groups[2].Value))
        .FirstOrDefault(m => m.Key.Equals(key, StringComparison.OrdinalIgnoreCase)).Value;

    public static string[] MetadataAll(string source, string key) => MetadataLine.Matches(Header(source))
        .Where(m => m.Groups[1].Value.Equals(key, StringComparison.OrdinalIgnoreCase))
        .Select(m => m.Groups[2].Value.Trim()).ToArray();

    public static bool IsValid(string source) => !string.IsNullOrEmpty(Header(source));

    public static async Task<UserScriptEntry> LoadFileAsync(string path)
    {
        if (!Path.IsPathFullyQualified(path) || !path.EndsWith(".js", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("请选择本地 .user.js 文件。");
        var file = new FileInfo(path);
        if (!file.Exists) throw new FileNotFoundException("找不到脚本文件。", path);
        if (file.Length > MaxScriptBytes) throw new InvalidOperationException("脚本文件不能超过 2 MB。");
        var source = await File.ReadAllTextAsync(file.FullName);
        if (!IsValid(source)) throw new InvalidOperationException("文件不是有效的 .user.js 用户脚本。");
        return new UserScriptEntry
        {
            Name = Metadata(source, "name") ?? Path.GetFileNameWithoutExtension(file.Name),
            Version = Metadata(source, "version") ?? string.Empty,
            Address = file.FullName,
            Source = source
        };
    }

    public static async Task PrepareAsync(UserScriptEntry script, bool refreshAssets = false)
    {
        var current = await LoadFileAsync(script.Address);
        var requireAddresses = MetadataAll(current.Source, "require");
        var resourceLines = MetadataAll(current.Source, "resource");
        if (requireAddresses.Length + resourceLines.Length > MaxAssets)
            throw new InvalidOperationException($"脚本外部依赖不能超过 {MaxAssets} 项。");

        var requires = new List<UserScriptRequire>();
        foreach (var address in requireAddresses)
        {
            var cached = !refreshAssets ? script.Requires?.FirstOrDefault(x => x.Address == address) : null;
            requires.Add(cached is not null ? cached : new UserScriptRequire
            {
                Address = address,
                Source = Encoding.UTF8.GetString((await LoadAssetAsync(script.Address, address)).Bytes).TrimStart('\uFEFF')
            });
        }

        var resources = new List<UserScriptResource>();
        foreach (var line in resourceLines)
        {
            var metadata = Regex.Match(line, @"^(?<name>\S+)\s+(?<address>\S+)$");
            if (!metadata.Success) throw new InvalidOperationException($"无效的 @resource 声明：{line}");
            var name = metadata.Groups["name"].Value;
            var address = metadata.Groups["address"].Value;
            var cached = !refreshAssets ? script.Resources?.FirstOrDefault(x => x.Name == name && x.Address == address) : null;
            if (cached is not null) resources.Add(cached);
            else
            {
                var asset = await LoadAssetAsync(script.Address, address);
                resources.Add(new UserScriptResource
                {
                    Name = name, Address = address, ContentType = asset.ContentType,
                    Base64 = Convert.ToBase64String(asset.Bytes)
                });
            }
        }

        var totalBytes = requires.Sum(x => (long)Encoding.UTF8.GetByteCount(x.Source)) +
            resources.Sum(x => (long)x.Base64.Length * 3 / 4);
        if (totalBytes > MaxTotalAssetBytes)
            throw new InvalidOperationException("脚本依赖总大小不能超过 12 MB。");

        script.Name = current.Name;
        script.Version = current.Version;
        script.Source = current.Source;
        script.Requires = requires;
        script.Resources = resources;
    }

    private sealed record AssetPayload(byte[] Bytes, string ContentType);

    private static async Task<AssetPayload> LoadAssetAsync(string scriptPath, string address)
    {
        var hashIndex = address.IndexOf('#');
        var location = hashIndex >= 0 ? address[..hashIndex] : address;
        var integrity = hashIndex >= 0 ? address[(hashIndex + 1)..] : string.Empty;
        AssetPayload asset;
        if (Uri.TryCreate(location, UriKind.Absolute, out var uri) && uri.Scheme is "http" or "https")
        {
            if (uri.Scheme != Uri.UriSchemeHttps || uri.IsLoopback || IPAddress.TryParse(uri.Host, out _) ||
                uri.Host.EndsWith(".local", StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"依赖必须使用安全的 HTTPS 地址：{address}");
            using var response = await Client.GetAsync(uri, HttpCompletionOption.ResponseHeadersRead);
            response.EnsureSuccessStatusCode();
            var final = response.RequestMessage?.RequestUri;
            if (final is null || final.Scheme != Uri.UriSchemeHttps || final.IsLoopback ||
                IPAddress.TryParse(final.Host, out _) || final.Host.EndsWith(".local", StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"依赖重定向到不安全的地址：{address}");
            if (response.Content.Headers.ContentLength > MaxScriptBytes)
                throw new InvalidOperationException($"依赖文件超过 2 MB：{address}");
            await using var stream = await response.Content.ReadAsStreamAsync();
            asset = new AssetPayload(await ReadLimitedAsync(stream),
                response.Content.Headers.ContentType?.MediaType ?? "application/octet-stream");
        }
        else
        {
            if (Uri.TryCreate(location, UriKind.Absolute, out _ ) || Path.IsPathFullyQualified(location))
                throw new InvalidOperationException($"不支持的依赖地址：{address}");
            var baseFolder = Path.GetDirectoryName(Path.GetFullPath(scriptPath))!;
            var full = Path.GetFullPath(Path.Combine(baseFolder, Uri.UnescapeDataString(location)));
            if (!full.StartsWith(baseFolder + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"本地依赖必须位于脚本文件夹内：{address}");
            var file = new FileInfo(full);
            if (!file.Exists || file.Length > MaxScriptBytes)
                throw new InvalidOperationException($"依赖不存在或超过 2 MB：{address}");
            asset = new AssetPayload(await File.ReadAllBytesAsync(full), GuessContentType(full));
        }
        VerifyIntegrity(asset.Bytes, integrity, address);
        return asset;
    }

    private static async Task<byte[]> ReadLimitedAsync(Stream stream)
    {
        using var memory = new MemoryStream();
        var buffer = new byte[8192];
        int count;
        while ((count = await stream.ReadAsync(buffer)) > 0)
        {
            if (memory.Length + count > MaxScriptBytes) throw new InvalidOperationException("依赖文件超过 2 MB。");
            memory.Write(buffer, 0, count);
        }
        return memory.ToArray();
    }

    private static string GuessContentType(string path) => Path.GetExtension(path).ToLowerInvariant() switch
    {
        ".txt" => "text/plain", ".css" => "text/css", ".js" => "text/javascript", ".json" => "application/json",
        ".png" => "image/png", ".jpg" or ".jpeg" => "image/jpeg", ".gif" => "image/gif",
        ".svg" => "image/svg+xml", ".webp" => "image/webp", _ => "application/octet-stream"
    };

    private static void VerifyIntegrity(byte[] bytes, string fragment, string address)
    {
        if (string.IsNullOrEmpty(fragment)) return;
        var hashes = fragment.Split([',', ';'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        var supported = hashes.Select(item => Regex.Match(item, @"^(?<algorithm>md5|sha256|sha384|sha512)[=-](?<value>.+)$", RegexOptions.IgnoreCase))
            .LastOrDefault(match => match.Success);
        if (supported is null || !supported.Success)
            throw new InvalidOperationException($"不支持的依赖校验值：{address}");
        var algorithm = supported.Groups["algorithm"].Value.ToLowerInvariant();
        var expectedText = supported.Groups["value"].Value;
        byte[] expected;
        try { expected = Convert.FromHexString(expectedText); }
        catch (FormatException)
        {
            try { expected = Convert.FromBase64String(expectedText); }
            catch (FormatException) { throw new InvalidOperationException($"无效的依赖校验值：{address}"); }
        }
        var actual = algorithm switch
        {
            "md5" => MD5.HashData(bytes), "sha256" => SHA256.HashData(bytes),
            "sha384" => SHA384.HashData(bytes), _ => SHA512.HashData(bytes)
        };
        if (!CryptographicOperations.FixedTimeEquals(expected, actual))
            throw new InvalidOperationException($"依赖完整性校验失败：{address}");
    }

    private static readonly HashSet<string> SupportedGrants = new(StringComparer.OrdinalIgnoreCase)
    {
        "none", "unsafeWindow", "GM_info", "GM_addStyle", "GM_getValue", "GM_setValue", "GM_deleteValue", "GM_listValues", "GM_openInTab",
        "GM_registerMenuCommand", "GM_unregisterMenuCommand",
        "GM_getResourceText", "GM_getResourceURL", "GM.addStyle", "GM.getValue", "GM.setValue", "GM.deleteValue",
        "GM.listValues", "GM.openInTab", "GM.getResourceText", "GM.getResourceUrl",
        "GM.registerMenuCommand", "GM.unregisterMenuCommand", "GM_audio", "GM.audio"
    };

    public static bool HasUnsupportedPrivilege(string source) => MetadataAll(source, "grant")
        .Any(grant => !SupportedGrants.Contains(grant));

    public static async Task<List<string>> RegisterAsync(CoreWebView2 webView, IEnumerable<UserScriptEntry> scripts)
    {
        var ids = new List<string>();
        var audio = UserScriptAudioBridge.For(webView);
        audio.Clear();
        foreach (var script in scripts.Where(s => s.Enabled))
        {
            try
            {
                if (!string.IsNullOrWhiteSpace(script.Address) && Path.IsPathFullyQualified(script.Address))
                    await PrepareAsync(script);
                else if (MetadataAll(script.Source, "require").Length > 0 || MetadataAll(script.Source, "resource").Length > 0)
                    throw new InvalidOperationException("旧脚本缺少本地文件路径，无法准备依赖。");
                if (string.IsNullOrWhiteSpace(script.Source)) continue;
                ids.Add(await webView.AddScriptToExecuteOnDocumentCreatedAsync(BuildScript(script, audio.Add(script))));
            }
            catch (Exception ex) { AppServices.Log($"Userscript {script.Name} registration failed: {ex}"); }
        }
        return ids;
    }

    private static string BuildScript(UserScriptEntry script, string audioToken = "")
    {
        var definition = new
        {
            name = script.Name,
            matches = MetadataAll(script.Source, "match"),
            includes = MetadataAll(script.Source, "include"),
            excludes = MetadataAll(script.Source, "exclude").Concat(MetadataAll(script.Source, "exclude-match")).ToArray(),
            runAt = Metadata(script.Source, "run-at") ?? "document-idle",
            noframes = MetadataAll(script.Source, "noframes").Length > 0,
            id = script.Id,
            version = script.Version
        };
        var json = JsonSerializer.Serialize(definition);
        static bool IsJQueryRequire(UserScriptRequire dependency) =>
            Regex.IsMatch(dependency.Address, @"(?i)(?:^|[/\\])jquery(?:[./-]|$)");
        var requiredSources = string.Join("\n", (script.Requires ?? []).Select(x => IsJQueryRequire(x)
            // jQuery's UMD wrapper must not register in the game's AMD loader or
            // overwrite its CommonJS exports. Other dependencies keep their scope.
            ? "(function(define, module, exports) {\n" + x.Source + "\n}).call(window, undefined, undefined, undefined);"
            : x.Source));
        var isolateJQuery = (script.Requires ?? []).Any(IsJQueryRequire);
        var jqueryBefore = isolateJQuery ? """
                  // A userscript's @require must not replace the game's own jQuery.
                  let userscriptJQuery;
                  const previousPageJQuery = window.jQuery;
                  try {
            """ : string.Empty;
        var jqueryAfter = isolateJQuery ? """
                  } finally {
                    if (window.jQuery !== previousPageJQuery &&
                        typeof window.jQuery?.noConflict === 'function') {
                      userscriptJQuery = window.jQuery.noConflict(true);
                    }
                  }
                  (function(jQuery, $) {
            """ : string.Empty;
        var jqueryEnd = isolateJQuery ? "})(userscriptJQuery, userscriptJQuery);" : string.Empty;
        var resources = (script.Resources ?? []).ToDictionary(x => x.Name, x => new
        {
            text = Encoding.UTF8.GetString(Convert.FromBase64String(x.Base64)),
            url = $"data:{x.ContentType};base64,{x.Base64}"
        });
        var resourcesJson = JsonSerializer.Serialize(resources);
        return $$"""
            (() => {
              const item = {{json}};
              const resources = {{resourcesJson}};
              const match = (pattern, url) => {
                try {
                  if (pattern === '<all_urls>') return /^https?:/.test(url);
                  if (pattern.startsWith('/') && pattern.endsWith('/'))
                    return new RegExp(pattern.slice(1, -1)).test(url);
                  const escaped = pattern.replace(/[.+?^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '.*');
                  if (new RegExp('^' + escaped + '$').test(url)) return true;
                  if (pattern.includes('://*.')) return match(pattern.replace('://*.', '://'), url);
                  return false;
                } catch { return false; }
              };
              if (!/^https?:$/.test(location.protocol)) return;
              const url = location.href;
              if (item.noframes && window.top !== window) return;
              if (item.excludes.some(p => match(p, url))) return;
              const patterns = item.matches.concat(item.includes);
              if (patterns.length && !patterns.some(p => match(p, url))) return;
              const reportError = (error, phase) => {
                console.error('[Grancypher userscript] ' + item.name + ' (' + phase + ')', error);
                try {
                  window.chrome?.webview?.postMessage('grancypher:userscript-error:' + JSON.stringify({
                    scriptId: item.id, phase, message: String(error?.stack || error?.message || error).slice(0, 2000)
                  }));
                } catch { }
              };
              const run = () => {
                try {
                  const prefix = '__grancypher_userscript_' + item.id + '_';
                  const GM_getValue = (key, fallback) => {
                    try { const raw = localStorage.getItem(prefix + key); return raw === null ? fallback : JSON.parse(raw); }
                    catch { return fallback; }
                  };
                  const GM_setValue = (key, value) => localStorage.setItem(prefix + key, JSON.stringify(value));
                  const GM_deleteValue = key => localStorage.removeItem(prefix + key);
                  const GM_listValues = () => Object.keys(localStorage)
                    .filter(key => key.startsWith(prefix)).map(key => key.slice(prefix.length));
                  const GM_addStyle = css => {
                    const style = document.createElement('style');
                    style.textContent = css;
                    (document.head || document.documentElement).appendChild(style);
                    return style;
                  };
                  const GM_openInTab = url => window.open(url, '_blank');
                  const GM_getResourceText = name => resources[name]?.text;
                  const GM_getResourceURL = name => resources[name]?.url;
                  const menuCallbacks = new Map();
                  let nextMenuCommandId = 0;
                  window.chrome?.webview?.addEventListener('message', event => {
                    const request = event.data;
                    if (request?.type !== 'grancypher:userscript-menu:invoke' || request.scriptId !== item.id) return;
                    const callback = menuCallbacks.get(request.commandId);
                    if (callback) {
                      try { callback(); }
                      catch (error) { reportError(error, 'menu'); }
                    }
                  });
                  const GM_registerMenuCommand = (caption, callback) => {
                    if (typeof callback !== 'function') return null;
                    const commandId = String(++nextMenuCommandId);
                    menuCallbacks.set(commandId, callback);
                    window.chrome?.webview?.postMessage('grancypher:userscript-menu:add:' + JSON.stringify({
                      scriptId: item.id, commandId, caption: String(caption)
                    }));
                    return commandId;
                  };
                  const GM_unregisterMenuCommand = commandId => {
                    commandId = String(commandId);
                    if (!menuCallbacks.delete(commandId)) return false;
                    window.chrome?.webview?.postMessage('grancypher:userscript-menu:remove:' + JSON.stringify({
                      scriptId: item.id, commandId
                    }));
                    return true;
                  };
                  {{(audioToken.Length > 0 ? UserScriptAudioBridge.Build(audioToken) : "")}}
                  const GM = {
                    {{(audioToken.Length > 0 ? "audio: GM_audio," : "")}}
                    getValue: async (key, fallback) => GM_getValue(key, fallback),
                    setValue: async (key, value) => GM_setValue(key, value),
                    deleteValue: async key => GM_deleteValue(key),
                    listValues: async () => GM_listValues(),
                    addStyle: GM_addStyle,
                    openInTab: GM_openInTab,
                    getResourceText: async name => GM_getResourceText(name),
                    getResourceUrl: async name => GM_getResourceURL(name),
                    registerMenuCommand: GM_registerMenuCommand,
                    unregisterMenuCommand: GM_unregisterMenuCommand
                  };
                  const GM_info = {script: {name: item.name, version: item.version}, scriptHandler: 'Grancypher'};
                  const unsafeWindow = window;
                  (function() {
            {{jqueryBefore}}
            {{requiredSources}}
            {{jqueryAfter}}
            {{script.Source}}
            {{jqueryEnd}}
                  })();
                }
                catch (error) { reportError(error, 'execution'); }
              };
              if (item.runAt === 'document-start') run();
              else if (item.runAt === 'document-end') {
                if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', run, {once:true});
                else run();
              } else {
                if (document.readyState === 'complete') setTimeout(run, 0);
                else window.addEventListener('load', () => setTimeout(run, 0), {once:true});
              }
            })();
            """;
    }
}
