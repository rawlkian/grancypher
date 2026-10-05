using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

internal sealed partial class ProbeForm
{
    private async Task RunModuleWorkersAsync()
    {
        async Task Load(string url)
        {
            for (var attempt = 0; ; attempt++)
            {
                try { await NavigateAsync(url); return; }
                catch when (attempt < 2) { await Task.Delay(250); }
            }
        }
        foreach (var nested in new[] { false, true })
        foreach (var module in new[] { false, true })
        {
            var source = Path.Combine(_root, $"worker-{nested}-{module}");
            var worker = nested ? "nested/worker.js" : "worker.js";
            Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(source, worker))!);
            var manifest = new JsonObject { ["manifest_version"] = 3, ["name"] = Guid.NewGuid().ToString("N"), ["version"] = "1.0",
                ["background"] = new JsonObject { ["service_worker"] = worker }, ["action"] = new JsonObject { ["default_popup"] = "popup.html" } };
            if (module) manifest["background"]!["type"] = "module";
            File.WriteAllText(Path.Combine(source, "manifest.json"), manifest.ToJsonString());
            File.WriteAllText(Path.Combine(source, "popup.html"), "<!doctype html><html><head></head><body>Worker matrix</body></html>");
            var dependency = Path.Combine(Path.GetDirectoryName(Path.Combine(source, worker))!, "dependency.js");
            File.WriteAllText(dependency, "globalThis.workerDependency=42;");
            var code = (module ? "import './dependency.js';" : "importScripts('dependency.js');") + "chrome.runtime.onMessage.addListener((m,s,r)=>{if(m.matrix)r({answer:globalThis.workerDependency});});";
            File.WriteAllText(Path.Combine(source, worker), code);
            var entry = new BrowserExtensionEntry { FolderPath = source };
            var folder = ExtensionManifestPolicy.Prepare(entry, _root);
            var extension = await _view.CoreWebView2.Profile.AddBrowserExtensionAsync(folder);
            await Load($"chrome-extension://{extension.Id}/popup.html");
            Assert((await EvaluateAsync("chrome.runtime.sendMessage({matrix:true})"))["answer"]!.GetValue<int>() == 42, "Worker matrix startup failed");
            Assert(File.ReadAllText(Path.Combine(source, worker)) == code, "Source worker was modified");
            var oldWrapper = JsonNode.Parse(File.ReadAllText(Path.Combine(folder, "manifest.json")))!["background"]!["service_worker"]!.GetValue<string>();
            entry.LoadedFolderPath = folder;
            await extension.EnableAsync(false);
            Assert(ExtensionManifestPolicy.Prepare(entry, _root, restore: true) == folder, "Restore changed snapshot path");
            Assert(JsonNode.Parse(File.ReadAllText(Path.Combine(folder, "manifest.json")))!["background"]!["service_worker"]!.GetValue<string>() == oldWrapper, "Restore changed registered worker URL");
            await extension.EnableAsync(true);
            await Load($"chrome-extension://{extension.Id}/popup.html");
            Assert((await EvaluateAsync("chrome.runtime.sendMessage({matrix:true})"))["answer"]!.GetValue<int>() == 42, "Restored worker failed");
            await extension.RemoveAsync();
            Console.WriteLine($"PASS: {(module ? "module" : "classic")} worker at {(nested ? "nested path" : "extension root")}, relative dependency and restored loader");
        }
    }
}
