using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

internal sealed partial class ProbeForm
{
    private async Task RunServiceLifecycleAsync()
    {
        var source = Path.Combine(_root, "lifecycle-source");
        Directory.CreateDirectory(source);
        const string manifest = """
            {"manifest_version":3,"name":"Host lifecycle probe","version":"1.0.0",
             "action":{"default_popup":"popup.html"},"permissions":["storage","scripting"],"background":{"service_worker":"worker.js"},
             "host_permissions":["https://example.com/*"],
             "content_scripts":[{"matches":["https://example.com/*"],"js":["static.js"]}]}
            """;
        File.WriteAllText(Path.Combine(source, "manifest.json"), manifest);
        File.WriteAllText(Path.Combine(source, "popup.html"), "<html><head></head><body>Lifecycle</body></html>");
        File.WriteAllText(Path.Combine(source, "static.js"), "document.documentElement.dataset.lifecycle='yes';");
        File.WriteAllText(Path.Combine(source, "worker.js"), "chrome.runtime.onInstalled.addListener(async()=>{const s=await chrome.storage.local.get('installCount');await chrome.storage.local.set({installCount:(s.installCount||0)+1});});");
        AppServices.ConfigurationDirectory = Path.Combine(_root, "host-settings");
        var service = new ExtensionService();
        var profile = _view.CoreWebView2.Profile;
        await service.RegisterViewAsync(_view.CoreWebView2);
        var entry = await service.AddAsync(profile, source);
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await Task.Delay(500);
        var installCount = await EvaluateAsync("chrome.storage.local.get('installCount')");
        var startupFolder = entry.LoadedFolderPath;
        var startupManifest = File.ReadAllText(Path.Combine(startupFolder, "manifest.json"));
        await NavigateAsync("about:blank");
        entry.IsLoaded = false;
        await service.LoadConfiguredAsync(_view.CoreWebView2);
        await Task.Delay(300);
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await Task.Delay(500);
        Assert(entry.LoadedFolderPath == startupFolder, "Startup replaced the registered extension directory");
        Assert(File.ReadAllText(Path.Combine(startupFolder, "manifest.json")) == startupManifest, "Startup changed the registered worker manifest");
        Assert((await EvaluateAsync("chrome.storage.local.get('installCount')")).ToJsonString() == installCount.ToJsonString(), "Startup fired onInstalled again");
        Console.WriteLine("PASS: startup restores registered extension without repeating installation.");
        Assert(entry.IsLoaded && !entry.PinnedToToolbar && AppServices.Settings.Current.Extensions.Contains(entry), "Host add did not persist an enabled, unpinned extension");
        var secondSource = Path.Combine(_root, "second-lifecycle-source");
        Directory.CreateDirectory(secondSource);
        foreach (var file in Directory.EnumerateFiles(source)) File.Copy(file, Path.Combine(secondSource, Path.GetFileName(file)));
        File.WriteAllText(Path.Combine(secondSource, "manifest.json"), manifest.Replace("Host lifecycle probe", "Second host plugin"));
        var second = await service.AddAsync(profile, secondSource);
        Assert(entry.IsLoaded && second.IsLoaded && entry.ExtensionId != second.ExtensionId &&
            AppServices.Settings.Current.Extensions.Contains(entry) && AppServices.Settings.Current.Extensions.Contains(second),
            "Adding a second plugin replaced the first or reused its native identity");
        await service.SetEnabledAsync(profile, second, false);
        Assert(entry.IsLoaded && !second.IsLoaded && (await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == entry.ExtensionId).IsEnabled,
            "Disabling the second plugin affected the first");
        await service.SetEnabledAsync(profile, second, true);
        var firstFolder = entry.LoadedFolderPath;
        await service.SetEnabledAsync(profile, entry, false);
        entry.SiteAccess = ExtensionSiteAccess.NoSites;
        await service.SetEnabledAsync(profile, entry, true);
        Assert(entry.IsLoaded && entry.LoadedFolderPath != firstFolder, "Re-enabling did not apply permissions changed while disabled");
        var loaded = JsonNode.Parse(File.ReadAllText(Path.Combine(entry.LoadedFolderPath, "manifest.json")))!;
        Assert(loaded["host_permissions"]!.AsArray().Count == 0 && loaded["content_scripts"]!.AsArray().Count == 0, "Disabled permission edit kept old website access");
        AppServices.Settings.Current.ChromeExtensionsEnabled = false;
        await service.ApplyExperimentalStateAsync(profile);
        Assert(!entry.IsLoaded && !(await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == entry.ExtensionId).IsEnabled &&
            BrowserPopupService.ClosedExtensionIds.Contains(entry.ExtensionId), "Experimental switch did not disable the native extension and close its pages");
        Assert(!second.IsLoaded && !(await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == second.ExtensionId).IsEnabled,
            "Experimental switch did not disable the second plugin");
        AppServices.Settings.Current.ChromeExtensionsEnabled = true;
        await service.ApplyExperimentalStateAsync(profile);
        Assert(entry.IsLoaded && (await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == entry.ExtensionId).IsEnabled, "Experimental switch did not restore enabled extensions");
        Assert(second.IsLoaded, "Experimental switch did not restore the second plugin");
        var originalManifest = Path.Combine(source, "manifest.json");
        File.Move(originalManifest, originalManifest + ".missing");
        AppServices.Settings.Current.ChromeExtensionsEnabled = false;
        await service.LoadConfiguredAsync(_view.CoreWebView2);
        Assert(!entry.IsLoaded && !(await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == entry.ExtensionId).IsEnabled,
            "Missing source manifest bypassed startup disable of the persisted native extension");
        File.Move(originalManifest + ".missing", originalManifest);
        AppServices.Settings.Current.ChromeExtensionsEnabled = true;
        await service.ApplyExperimentalStateAsync(profile);
        var identity = entry.ExtensionId;
        await service.ReloadAsync(profile, entry);
        Assert(entry.ExtensionId == identity && File.ReadAllText(Path.Combine(source, "manifest.json")) == manifest, "Host reload changed identity or source files");
        var duplicateSource = Path.Combine(_root, "duplicate-identity-source");
        Directory.CreateDirectory(duplicateSource);
        foreach (var file in Directory.EnumerateFiles(source)) File.Copy(file, Path.Combine(duplicateSource, Path.GetFileName(file)));
        var duplicate = new BrowserExtensionEntry { FolderPath = duplicateSource, ManifestKey = entry.ManifestKey };
        AppServices.Settings.Current.Extensions.Add(duplicate);
        await service.LoadConfiguredAsync(_view.CoreWebView2);
        Assert(!duplicate.IsLoaded && duplicate.ExtensionId == string.Empty && !string.IsNullOrEmpty(duplicate.LoadError) &&
            (await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == identity).IsEnabled, "Duplicate native identity disabled the existing owner");
        await service.RemoveAsync(profile, duplicate);
        Assert((await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == identity).IsEnabled, "Removing a failed duplicate removed the original extension");
        AppServices.Settings.Current.Extensions.Remove(entry);
        await service.ApplyExperimentalStateAsync(profile);
        Assert(!(await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == identity).IsEnabled,
            "A plugin removed by settings restore stayed enabled in the native profile");
        entry.IsLoaded = false;
        AppServices.Settings.Current.Extensions.Add(entry);
        await service.ApplyExperimentalStateAsync(profile);
        AppServices.Settings.Current.ToolOrder.Add("extension:" + entry.Id);
        await service.RemoveAsync(profile, entry);
        Assert(!AppServices.Settings.Current.Extensions.Contains(entry) && !AppServices.Settings.Current.ToolOrder.Contains("extension:" + entry.Id) &&
            !(await profile.GetBrowserExtensionsAsync()).Any(x => x.Id == identity), "Host removal left native installation or toolbar state");
        Assert(second.IsLoaded && (await profile.GetBrowserExtensionsAsync()).Single(x => x.Id == second.ExtensionId).IsEnabled,
            "Removing the first plugin affected the second");
        await service.RemoveAsync(profile, second);
        service.UnregisterView(_view.CoreWebView2);
        Console.WriteLine("PASS: multiple plugins coexist, independent disable/removal, native master switch, permissions and stable reload.");
    }
}
