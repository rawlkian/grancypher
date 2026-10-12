using System.Security.Cryptography;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

// Enforce the selected scope in the manifest loaded by Chromium, including
// background requests, cookies, static scripts and optional host requests.
internal static class ExtensionManifestPolicy
{
    public static string NormalizeSite(string value)
    {
        if (!Uri.TryCreate(value.Trim(), UriKind.Absolute, out var uri) ||
            uri.Scheme is not ("http" or "https") || string.IsNullOrEmpty(uri.Host) ||
            !string.IsNullOrEmpty(uri.UserInfo) || !uri.IsDefaultPort || uri.Host.Contains('*'))
            throw new ArgumentException("网站请输入完整的 HTTP 或 HTTPS 地址，不能包含通配符、账号或非默认端口。");
        var host = uri.HostNameType == UriHostNameType.IPv6 ? "[" + uri.IdnHost + "]" : uri.IdnHost;
        return $"{uri.Scheme}://{host}/*";
    }

    public static JsonObject Apply(JsonObject source, BrowserExtensionEntry entry)
    {
        var manifest = (JsonObject)source.DeepClone();
        if (string.IsNullOrEmpty(entry.ManifestKey))
        {
            entry.ManifestKey = manifest["key"]?.GetValue<string>() ?? string.Empty;
            if (string.IsNullOrEmpty(entry.ManifestKey))
            {
                using var rsa = RSA.Create(2048);
                entry.ManifestKey = Convert.ToBase64String(rsa.ExportSubjectPublicKeyInfo());
            }
        }
        manifest["key"] = entry.ManifestKey;
        entry.ExtensionId = string.Concat(SHA256.HashData(Convert.FromBase64String(entry.ManifestKey)).Take(16)
            .SelectMany(b => new[] { (char)('a' + (b >> 4)), (char)('a' + (b & 15)) }));
        manifest.Remove("update_url"); // Updates use the user's chosen directory.
        var permissions = new JsonArray();
        foreach (var permission in Strings(manifest["permissions"]))
        {
            if (IsHostPattern(permission))
                foreach (var host in FilterHosts([permission], entry)) permissions.Add(host);
            else if (permission != "userScripts" || entry.AllowUserScripts)
                permissions.Add(permission);
        }
        var optional = Strings(manifest["optional_permissions"]).ToArray();
        foreach (var permission in optional.Where(x => !IsHostPattern(x) && entry.GrantedOptionalPermissions.Contains(x)))
            if ((permission != "userScripts" || entry.AllowUserScripts) && !Strings(permissions).Contains(permission))
                permissions.Add(permission);
        manifest["permissions"] = permissions;
        // Optional APIs are granted here by the user, rather than by an invisible
        // browser permission prompt. Optional hosts obey the same website scope.
        manifest["optional_permissions"] = Array(FilterHosts(optional.Where(IsHostPattern), entry));
        if (manifest.ContainsKey("host_permissions"))
            manifest["host_permissions"] = Array(FilterHosts(Strings(manifest["host_permissions"]), entry));
        if (manifest.ContainsKey("optional_host_permissions"))
            manifest["optional_host_permissions"] = Array(FilterHosts(Strings(manifest["optional_host_permissions"]), entry));
        if (manifest["content_scripts"] is JsonArray scripts)
        {
            foreach (var script in scripts.OfType<JsonObject>().ToArray())
            {
                var matches = FilterHosts(Strings(script["matches"]), entry).ToArray();
                if (matches.Length == 0) scripts.Remove(script);
                else script["matches"] = Array(matches);
            }
        }
        return manifest;
    }

    public static IEnumerable<string> FilterHosts(IEnumerable<string> patterns, BrowserExtensionEntry entry)
    {
        if (entry.SiteAccess == ExtensionSiteAccess.NoSites) return [];
        var requested = patterns.Where(IsHostPattern).ToArray();
        if (entry.SiteAccess == ExtensionSiteAccess.RequestedSites)
            return requested.SelectMany(pattern => pattern == "<all_urls>" && !entry.AllowFileAccess
                ? new[] { "http://*/*", "https://*/*", "ftp://*/*" }
                : pattern.StartsWith("file:") && !entry.AllowFileAccess ? [] : new[] { pattern }).Distinct();
        // Selected sites are exact origins, so each intersection can keep the
        // original script path while narrowing its host and scheme.
        return requested.SelectMany(pattern => entry.AllowedSites.Select(site => Intersect(pattern, site)))
            .Where(x => x is not null).Cast<string>().Distinct();
    }

    private static string? Intersect(string pattern, string site)
    {
        var origin = NormalizeSite(site);
        var uri = new Uri(origin);
        if (pattern == "<all_urls>") return origin;
        var schemeEnd = pattern.IndexOf("://", StringComparison.Ordinal);
        if (schemeEnd < 0) return null;
        var scheme = pattern[..schemeEnd];
        if (scheme != "*" && scheme != uri.Scheme) return null;
        var pathStart = pattern.IndexOf('/', schemeEnd + 3);
        if (pathStart < 0) return null;
        var host = pattern[(schemeEnd + 3)..pathStart];
        var exactHost = uri.HostNameType == UriHostNameType.IPv6 ? "[" + uri.IdnHost + "]" : uri.IdnHost;
        if (host != "*" && !host.Equals(exactHost, StringComparison.OrdinalIgnoreCase) &&
            !(host.StartsWith("*.") && (uri.IdnHost.Equals(host[2..], StringComparison.OrdinalIgnoreCase) ||
                uri.IdnHost.EndsWith(host[1..], StringComparison.OrdinalIgnoreCase)))) return null;
        return $"{uri.Scheme}://{exactHost}{pattern[pathStart..]}";
    }

    internal static bool IsHostPattern(string value) => value == "<all_urls>" || value.Contains("://", StringComparison.Ordinal);
    internal static bool IsValidMatchPattern(string value) => value == "<all_urls>" ||
        System.Text.RegularExpressions.Regex.IsMatch(value, @"^(\*|https?|file|ftp):\/\/(\*|\*\.[^/*:]+|[^/*:]+|\[[0-9a-fA-F:]+\])\/.*$", System.Text.RegularExpressions.RegexOptions.IgnoreCase) ||
        value.StartsWith("file:///", StringComparison.Ordinal);
    internal static IEnumerable<string> Strings(JsonNode? node) => node is JsonArray array
        ? array.OfType<JsonValue>().Where(x => x.TryGetValue<string>(out _)).Select(x => x.GetValue<string>()) : [];
    private static JsonArray Array(IEnumerable<string> values) => new(values.Select(x => (JsonNode?)JsonValue.Create(x)).ToArray());

    public static string Prepare(BrowserExtensionEntry entry, string configurationDirectory, ExtensionUserScriptsBridge? bridge = null,
        bool restore = false)
    {
        var root = Path.GetFullPath(Path.Combine(configurationDirectory, "Extensions"));
        if (!Guid.TryParseExact(entry.Id, "N", out _)) throw new InvalidDataException("插件标识无效。");
        var destination = restore && !string.IsNullOrEmpty(entry.LoadedFolderPath)
            ? Path.GetFullPath(entry.LoadedFolderPath)
            : Path.GetFullPath(Path.Combine(root, entry.Id[..8] + "-" + Guid.NewGuid().ToString("N")[..12]));
        if (!destination.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("插件标识无效。");
        var source = Path.GetFullPath(entry.FolderPath).TrimEnd(Path.DirectorySeparatorChar);
        if (destination.StartsWith(source + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) ||
            source.StartsWith(destination + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) || source == destination)
            throw new InvalidDataException("请选择原插件目录，不能选择浏览器的插件缓存目录。");
        var manifest = Apply(JsonNode.Parse(File.ReadAllText(Path.Combine(source, "manifest.json")))!.AsObject(), entry);
        var manifestPath = Path.Combine(destination, "manifest.json");
        var registeredWorker = restore && File.Exists(manifestPath)
            ? JsonNode.Parse(File.ReadAllText(manifestPath))?["background"]?["service_worker"]?.GetValue<string>() : null;
        Directory.CreateDirectory(destination);
        void CopyDirectory(string from, string to)
        {
            if ((File.GetAttributes(from) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("插件目录不能包含链接或目录联接。");
            Directory.CreateDirectory(to);
            foreach (var file in Directory.EnumerateFiles(from))
            {
                if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidDataException("插件文件不能是链接。");
                var target = Path.Combine(to, Path.GetFileName(file));
                if (file.Equals(Path.Combine(source, "manifest.json"), StringComparison.OrdinalIgnoreCase)) continue;
                File.Copy(file, target, true);
            }
            foreach (var child in Directory.EnumerateDirectories(from))
            {
                if (Path.GetFileName(child).Equals("grancypher-compat", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("原插件目录包含保留的 grancypher-compat 目录。");
                CopyDirectory(child, Path.Combine(to, Path.GetFileName(child)));
            }
        }
        CopyDirectory(source, destination);
        entry.ActionToken = Convert.ToHexString(RandomNumberGenerator.GetBytes(24));
        var bootstrap = BuildActionBridge(entry.ActionToken);
        bootstrap += ExtensionBookmarksScript.Build(entry.ActionToken);
        bootstrap += ExtensionWindowsScript.Build(entry.ActionToken);
        bootstrap += ExtensionTabAudioScript.Build(entry.ActionToken);
        if (entry.AllowUserScripts && bridge is not null && entry.Permissions.Concat(entry.OptionalPermissions).Contains("userScripts"))
            bootstrap += PrepareUserScripts(entry, destination, manifest, bridge);
        // Keep host transport messages out of the extension's business listeners.
        // An async listener that returns undefined can otherwise win the native
        // sendMessage response race before our controller answers.
        bootstrap += "\n(()=>{const token=" + System.Text.Json.JsonSerializer.Serialize(entry.ActionToken) + ";" + """
            const event=chrome.runtime.onMessage,add=event.addListener.bind(event),remove=event.removeListener.bind(event),has=event.hasListener.bind(event),wrappers=new WeakMap();
            const channels=new Set(['grancypher:extension-action','grancypher:bookmarks','grancypher:tab-audio','grancypher:windows']);
            event.addListener=listener=>{let wrapper=wrappers.get(listener);if(!wrapper){wrapper=(message,sender,reply)=>{
              if(sender.id===chrome.runtime.id&&message?.token===token&&channels.has(message.type))return;
              return listener(message,sender,reply);
            };wrappers.set(listener,wrapper);}add(wrapper);};
            event.removeListener=listener=>remove(wrappers.get(listener)||listener);
            event.hasListener=listener=>has(wrappers.get(listener)||listener);
            })();
            """;
        InstallBootstrap(destination, manifest, bootstrap, registeredWorker);
        File.WriteAllText(manifestPath + ".tmp", manifest.ToJsonString());
        File.Move(manifestPath + ".tmp", manifestPath, true);
        return destination;
    }

    private static string PrepareUserScripts(BrowserExtensionEntry entry, string destination, JsonObject manifest, ExtensionUserScriptsBridge bridge)
    {
        var permissions = manifest["permissions"]!.AsArray();
        foreach (var permission in new[] { "scripting", "storage" })
            if (!Strings(permissions).Contains(permission)) permissions.Add(permission);
        // The authenticated loopback endpoint exposes only this extension's script registry.
        var hosts = manifest["host_permissions"] as JsonArray ?? new JsonArray();
        manifest["host_permissions"] = hosts;
        if (!Strings(hosts).Contains("http://127.0.0.1/*")) hosts.Add("http://127.0.0.1/*");
        return ExtensionUserScriptsBridge.BuildScript(bridge.Register(entry));
    }

    private static void InstallBootstrap(string destination, JsonObject manifest, string script, string? registeredWorker = null)
    {
        var directory = Path.Combine(destination, "grancypher-compat");
        Directory.CreateDirectory(directory);
        File.WriteAllText(Path.Combine(directory, "userscripts.js"), script);
        File.WriteAllText(Path.Combine(directory, "controller.html"), "<!doctype html><html><head><script src=\"userscripts.js\"></script></head><body></body></html>");
        if (manifest["background"] is JsonObject background)
        {
            if (background["service_worker"] is JsonValue worker)
            {
                var original = worker.GetValue<string>();
                var originalPath = Path.GetFullPath(Path.Combine(destination, original.Replace('/', Path.DirectorySeparatorChar)));
                if (!originalPath.StartsWith(destination + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) || !File.Exists(originalPath))
                    throw new InvalidDataException("插件后台入口文件不存在或超出插件目录。");
                var module = background["type"]?.GetValue<string>() == "module";
                var workerDirectory = Path.GetDirectoryName(original.Replace('/', Path.DirectorySeparatorChar)) ?? string.Empty;
                var wrapper = registeredWorker is not null &&
                    Path.GetDirectoryName(registeredWorker.Replace('/', Path.DirectorySeparatorChar)) == workerDirectory &&
                    Path.GetFileName(registeredWorker).StartsWith("grancypher-loader-", StringComparison.Ordinal)
                    ? registeredWorker.Replace('/', Path.DirectorySeparatorChar)
                    : Path.Combine(workerDirectory, "grancypher-loader-" + Guid.NewGuid().ToString("N")[..8] + ".js");
                var wrapperDirectory = Path.Combine(destination, workerDirectory);
                var bootstrap = Path.GetRelativePath(wrapperDirectory, Path.Combine(directory, "userscripts.js")).Replace('\\', '/');
                // Module specifiers must be explicitly relative even when the
                // worker lives at the extension root. Bare paths are packages.
                if (!bootstrap.StartsWith('.')) bootstrap = "./" + bootstrap;
                var workerFile = "./" + Path.GetFileName(original);
                File.WriteAllText(Path.Combine(destination, wrapper), module
                    ? $"import {System.Text.Json.JsonSerializer.Serialize(bootstrap)};\nimport {System.Text.Json.JsonSerializer.Serialize(workerFile)};"
                    : $"importScripts({System.Text.Json.JsonSerializer.Serialize(bootstrap)}, {System.Text.Json.JsonSerializer.Serialize(workerFile)});");
                background["service_worker"] = wrapper.Replace('\\', '/');
            }
            else if (background["scripts"] is JsonArray scripts) scripts.Insert(0, "grancypher-compat/userscripts.js");
        }
        // Extension pages need the same API in their own JavaScript contexts.
        var sandboxPages = Strings(manifest["sandbox"]?["pages"]).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var file in Directory.EnumerateFiles(destination, "*.html", SearchOption.AllDirectories)
                     .Concat(Directory.EnumerateFiles(destination, "*.htm", SearchOption.AllDirectories)))
        {
            if (file.StartsWith(directory + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) continue;
            if (sandboxPages.Contains(Path.GetRelativePath(destination, file).Replace('\\', '/'))) continue;
            var relative = Path.GetRelativePath(Path.GetDirectoryName(file)!, Path.Combine(directory, "userscripts.js")).Replace('\\', '/');
            var html = File.ReadAllText(file);
            var tag = $"<script src=\"{relative}\"></script>";
            var head = System.Text.RegularExpressions.Regex.Match(html, "<head(?:\\s[^>]*)?>", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
            html = head.Success ? html.Insert(head.Index + head.Length, tag) : tag + html;
            File.WriteAllText(file, html);
        }
    }

    internal static string BuildActionBridge(string token) => "const __grancypherActionToken = " + System.Text.Json.JsonSerializer.Serialize(token) + ";\n" + """
        (()=>{
          const action=chrome.action || chrome.browserAction || chrome.pageAction;
          const callbacks=new Set();
          if(action?.onClicked){
            const event=action.onClicked,add=event.addListener.bind(event),remove=event.removeListener.bind(event);
            event.addListener=callback=>{callbacks.add(callback);add(callback);};
            event.removeListener=callback=>{callbacks.delete(callback);remove(callback);};
          }
          const channel='grancypher:extension-action';
          const actionStorage=chrome.storage?.session || chrome.storage?.local;
          // Read Chromium's persisted settings rather than caching the install
          // event: onInstalled is not repeated when an existing profile starts.
          globalThis.__grancypherResolveSidePanel=async(options={},actionClick=false)=>{
            const panel=chrome.sidePanel;
            if(!panel)return '';
            if(actionClick && !(await panel.getPanelBehavior()).openPanelOnActionClick)return '';
            const settings=await panel.getOptions(options.tabId===undefined?{}:{tabId:options.tabId});
            return settings.enabled===false ? '' : settings.path || '';
          };
          for(const [method,field] of Object.entries({setBadgeText:'text',setBadgeBackgroundColor:'color',setBadgeTextColor:'color',setTitle:'title'})){
            if(!action?.[method]||!actionStorage)continue;
            const original=action[method].bind(action);
            action[method]=(details,...rest)=>{
              const result=original(details,...rest);
              actionStorage.set({['__grancypherAction:'+method+':'+(details.tabId??'global')]:details[field]}).catch(()=>{});
              return result;
            };
          }
          // WebView2 exposes action setters but has no native toolbar to draw
          // their results. Preserve icons for the host, including ImageData.
          if(action?.setIcon){
            const original=action.setIcon.bind(action);
            const storage=chrome.storage?.session || chrome.storage?.local;
            action.setIcon=(details,...rest)=>{
              const result=original(details,...rest);
              if(storage){
                const images=details.imageData;
                const pack=image=>({width:image.width,height:image.height,data:Array.from(image.data)});
                const icon=details.path ? {path:details.path} : images ? {imageData:
                  images.data ? pack(images) : Object.fromEntries(Object.entries(images).map(([key,image])=>[key,pack(image)]))} : null;
                if(icon)storage.set({['__grancypherActionIcon:'+ (details.tabId ?? 'global')]:icon}).catch(()=>{});
              }
              return result;
            };
          }
          let targetTab;
          globalThis.__grancypherSetActionTarget=tab=>{targetTab=tab;};
          chrome.runtime.onMessage.addListener((message,sender,reply)=>{
            if(sender.id!==chrome.runtime.id || message?.type!==channel || message.token!==__grancypherActionToken)return;
            if(message.command==='target'){targetTab=message.tab;reply({ok:true});return;}
            if(message.command==='getTarget' && targetTab){reply({tab:targetTab});return;}
            if(message.command==='click' && callbacks.size){
              for(const callback of callbacks) callback(message.tab || {});
              reply({ok:true});
            }
            if(['popup','options','sidePanel'].includes(message.command) && globalThis.chrome.webview &&
                typeof location!=='undefined' && location.pathname.endsWith('/grancypher-compat/controller.html')){
              chrome.webview.postMessage(message);reply({ok:true});
            }
          });
          if(chrome.tabs?.query){
            const query=chrome.tabs.query.bind(chrome.tabs);
            chrome.tabs.query=(info,callback)=>{
              const task=(async()=>{
                if(info?.active){
                  const result=await chrome.runtime.sendMessage({type:channel,token:__grancypherActionToken,command:'getTarget'}).catch(()=>null);
                  if(result?.tab){
                    const current=await chrome.tabs.get(result.tab.id).catch(()=>null);
                    if(current)return [{...current,active:true}];
                  }
                }
                return query(info);
              })();
              if(typeof callback==='function'){task.then(callback,()=>callback([]));return;}
              return task;
            };
          }
          const open=(command,options)=>chrome.runtime.sendMessage({type:channel,token:__grancypherActionToken,command,options});
          if(action) action.openPopup=()=>open('popup');
          if(chrome.sidePanel) chrome.sidePanel.open=options=>open('sidePanel',options);
          chrome.runtime.openOptionsPage=()=>open('options');
        })();
        """;
}
