using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunBookmarksHostProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", ChromeExtensionsEnabled = true, CheckForUpdatesOnStartup = false }));
        await AppServices.InitializeAsync();
        AppServices.Settings.Current.Bookmarks = [new Bookmark { Id = "isolated-bookmark", Title = "Isolated bookmark", Url = "https://example.test/" }];
        _window = new MainWindow(); _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var source = Path.Combine(AppServices.ConfigurationDirectory, "bookmark-fixture");
        Directory.CreateDirectory(source);
        File.WriteAllText(Path.Combine(source, "manifest.json"), """
            {"manifest_version":3,"name":"Standard bookmark reader","version":"1.0","permissions":["bookmarks"],"background":{"service_worker":"worker.js"},"action":{"default_popup":"popup.html"}}
            """);
        File.WriteAllText(Path.Combine(source, "popup.html"), "<html><head></head><body>Bookmark reader</body></html>");
        File.WriteAllText(Path.Combine(source, "worker.js"), """
            chrome.runtime.onMessage.addListener((message,sender,reply)=>{
              if(message.bookmarkProbe){chrome.bookmarks.search(message.query).then(value=>reply({value}),error=>reply({error:error.message}));return true;}
            });
            """);
        var entry = await AppServices.Extensions.AddAsync(view.CoreWebView2.Profile, source);
        var controllers = Field<System.Collections.IDictionary>(_window, "_extensionControllers");
        await Until(() => Task.FromResult(controllers.Contains(entry.Id)));
        var execute = typeof(MainWindow).GetMethod("ExecuteExtensionAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
        Task<JsonElement> Extension(string expression) => (Task<JsonElement>)execute.Invoke(_window, [entry, expression])!;
        var direct = await Extension("chrome.bookmarks.getTree()");
        if (direct[0].GetProperty("children")[0].GetProperty("children")[0].GetProperty("id").GetString() != "isolated-bookmark") throw new Exception("Host controller did not read isolated account");
        var worker = await Extension("chrome.runtime.sendMessage({bookmarkProbe:true,query:'Isolated'})");
        if (worker.GetProperty("value").GetArrayLength() != 1) throw new Exception("Background worker did not read host bookmarks");
        AppServices.Settings.Current.Bookmarks = [new Bookmark { Id = "new-account-data", Title = "Fresh data", Url = "https://fresh.test/" }];
        var fresh = await Extension("chrome.runtime.sendMessage({bookmarkProbe:true,query:''})");
        if (fresh.GetProperty("value").GetArrayLength() != 1 || fresh.GetProperty("value")[0].GetProperty("id").GetString() != "new-account-data") throw new Exception("Host cached stale account data");
        entry.Permissions.Remove("bookmarks");
        var denied = await Extension("chrome.runtime.sendMessage({bookmarkProbe:true,query:''})");
        if (!denied.GetProperty("error").GetString()!.Contains("permission")) throw new Exception("Native host bypassed permission revocation");
        Console.WriteLine("PASS: production WinUI host controller, background worker, isolated account data, fresh reads and permission revocation");
        _window.Close(); Exit();
    }
}
