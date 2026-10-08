using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunRemovedFeatureProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false,
            ToolOrder = ["accounts", "memo", "settings"], HiddenTools = ["memo"],
            AdditionalSettings = new() { ["Notes"] = JsonDocument.Parse("[{\"Title\":\"历史笔记\",\"Content\":\"保留原内容\"}]").RootElement.Clone() }
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow(); _window.Activate();
        await Until(() => Task.FromResult(Field<Dictionary<string, ButtonBase>>(_window, "_toolButtons").ContainsKey("settings")));
        var tools = Field<Dictionary<string, ButtonBase>>(_window, "_toolButtons");
        if (tools.ContainsKey("memo") || typeof(MainWindow).Assembly.GetType("GranblueBrowser.MemoWindow") is not null)
            throw new Exception("The removed memo feature still has an active UI or window type.");
        Console.WriteLine("PASS: existing toolbar layouts no longer expose the removed memo feature");
        await AppServices.Settings.SaveAsync();
        var json = JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(AppServices.ConfigurationDirectory, "settings.json")));
        if (json.RootElement.GetProperty("Notes")[0].GetProperty("Content").GetString() != "保留原内容")
            throw new Exception("Opening and saving the browser removed old note data.");
        Console.WriteLine("PASS: opening the browser and saving settings preserves historical note data");
        _window.Close(); Exit();
    }
}
