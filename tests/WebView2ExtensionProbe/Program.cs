using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace WebView2ExtensionProbe;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        if (args.Length < 2 || args.Length > 4)
        {
            Console.Error.WriteLine("Usage: WebView2ExtensionProbe <unpacked-extension-folder> <isolated-profile-folder> [none|user-pref|developer-pref|both-prefs|normal-pref|secure-migrated-pref] [browser-flags]");
            Environment.ExitCode = 2;
            return;
        }

        string prefMode = args.Length >= 3 ? args[2] : "none";
        if (prefMode != "none")
            SeedExperimentalPreferences(args[1], prefMode);
        Application.EnableVisualStyles();
        using var form = new ProbeForm(args[0], args[1], args.Length >= 4 ? args[3] : null);
        Application.Run(form);
        Console.WriteLine(JsonSerializer.Serialize(form.Result, new JsonSerializerOptions { WriteIndented = true }));
        Environment.ExitCode = form.Result.Error is null ? 0 : 1;
    }

    private static void SeedExperimentalPreferences(string profile, string mode)
    {
        if (mode is not ("user-pref" or "developer-pref" or "both-prefs" or "normal-pref" or "secure-migrated-pref"))
            throw new ArgumentException($"Unknown preference mode: {mode}");
        string defaultFolder = Path.Combine(profile, "EBWebView", "Default");
        string securePath = Path.Combine(defaultFolder, "Secure Preferences");
        string preferencesPath = Path.Combine(defaultFolder, "Preferences");
        if (!File.Exists(securePath) || !File.Exists(preferencesPath))
            throw new FileNotFoundException("Run the baseline probe once before seeding preferences.");

        if (mode is "user-pref" or "both-prefs" or "secure-migrated-pref")
        {
            var secure = JsonNode.Parse(File.ReadAllText(securePath))!.AsObject();
            var settings = secure["extensions"]?["settings"]?.AsObject()
                ?? throw new InvalidOperationException("No extension settings in isolated profile.");
            var extension = settings.FirstOrDefault(item =>
                item.Value?["path"]?.GetValue<string>()?.EndsWith("tampermonkey-probe\\unpacked", StringComparison.OrdinalIgnoreCase) == true).Value?.AsObject()
                ?? throw new InvalidOperationException("Tampermonkey not found in isolated profile.");
            extension["user_scripts_enabled"] = true;
            File.Copy(securePath, securePath + ".before-user-scripts-probe", overwrite: false);
            File.WriteAllText(securePath, secure.ToJsonString());
        }

        if (mode is "developer-pref" or "both-prefs" or "normal-pref" or "secure-migrated-pref")
        {
            var preferences = JsonNode.Parse(File.ReadAllText(preferencesPath))!.AsObject();
            var extensions = preferences["extensions"]?.AsObject() ?? new JsonObject();
            preferences["extensions"] = extensions;
            var ui = extensions["ui"]?.AsObject() ?? new JsonObject();
            extensions["ui"] = ui;
            if (mode is "developer-pref" or "both-prefs")
                ui["developer_mode"] = true;
            if (mode == "normal-pref")
            {
                var settings = extensions["settings"]?.AsObject() ?? new JsonObject();
                extensions["settings"] = settings;
                var extension = settings["ffoebjpglmollkmldahpdlhmpfphogob"]?.AsObject() ?? new JsonObject();
                settings["ffoebjpglmollkmldahpdlhmpfphogob"] = extension;
                extension["user_scripts_enabled"] = true;
            }
            if (mode is "normal-pref" or "secure-migrated-pref")
                extensions["migrated_user_scripts_toggle"] = true;
            File.Copy(preferencesPath, preferencesPath + ".before-developer-mode-probe", overwrite: false);
            File.WriteAllText(preferencesPath, preferences.ToJsonString());
        }
    }
}

internal sealed class ProbeResult
{
    public string? RuntimeVersion { get; set; }
    public string? ExtensionId { get; set; }
    public string? ExtensionName { get; set; }
    public bool? ExtensionEnabled { get; set; }
    public bool? PopupLoaded { get; set; }
    public string? ExtensionPageContext { get; set; }
    public string? UserScriptsApi { get; set; }
    public string? GetScriptsResult { get; set; }
    public string? RegisterResult { get; set; }
    public bool? ExtensionsPageLoaded { get; set; }
    public string? ExtensionsPageContext { get; set; }
    public string? Error { get; set; }
}

internal sealed class ProbeForm : Form
{
    private readonly string _folder;
    private readonly string _profile;
    private readonly string? _browserFlags;
    private readonly WebView2 _webView = new() { Dock = DockStyle.Fill };

    public ProbeForm(string folder, string profile, string? browserFlags)
    {
        _folder = folder;
        _profile = profile;
        _browserFlags = browserFlags;
        Text = "WebView2 Extension Probe";
        Width = 800;
        Height = 600;
        ShowInTaskbar = false;
        WindowState = FormWindowState.Minimized;
        Controls.Add(_webView);
        Shown += async (_, _) => await RunAsync();
    }

    public ProbeResult Result { get; } = new();

    private async Task RunAsync()
    {
        try
        {
            Result.RuntimeVersion = CoreWebView2Environment.GetAvailableBrowserVersionString();
            var options = new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true };
            if (!string.IsNullOrWhiteSpace(_browserFlags))
                options.AdditionalBrowserArguments = _browserFlags;
            var environment = await CoreWebView2Environment.CreateAsync(null, _profile, options);
            await _webView.EnsureCoreWebView2Async(environment);
            var core = _webView.CoreWebView2;
            var installed = await core.Profile.GetBrowserExtensionsAsync();
            var extension = installed.FirstOrDefault(item => item.Name is "Tampermonkey" or "篡改猴")
                ?? await core.Profile.AddBrowserExtensionAsync(_folder);
            Result.ExtensionId = extension.Id;
            Result.ExtensionName = extension.Name;
            Result.ExtensionEnabled = extension.IsEnabled;

            var loaded = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            void OnNavigationCompleted(object? sender, CoreWebView2NavigationCompletedEventArgs e) =>
                loaded.TrySetResult(e.IsSuccess);
            core.NavigationCompleted += OnNavigationCompleted;
            core.Navigate($"chrome-extension://{extension.Id}/action.html");
            Result.PopupLoaded = await loaded.Task.WaitAsync(TimeSpan.FromSeconds(25));
            core.NavigationCompleted -= OnNavigationCompleted;
            if (Result.PopupLoaded != true) throw new InvalidOperationException("Extension popup did not load.");

            Result.ExtensionPageContext = await core.ExecuteScriptAsync("""
                ({url:location.href, title:document.title,
                  runtimeId:chrome.runtime?.id ?? null,
                  scripting:typeof chrome.scripting,
                  storage:typeof chrome.storage,
                  userScripts:typeof chrome.userScripts})
                """);
            Result.UserScriptsApi = await core.ExecuteScriptAsync("typeof chrome.userScripts");
            await core.ExecuteScriptAsync("""
                (async () => {
                  try {
                    if (!chrome.userScripts) throw new Error('API absent');
                    const scripts = await chrome.userScripts.getScripts();
                    document.documentElement.dataset.getScriptsProbe = JSON.stringify({ok:true, count:scripts.length});
                    await chrome.userScripts.register([{id:'grancypher-isolated-probe',
                      matches:['https://example.com/*'], js:[{code:'globalThis.__grancypherProbe = true;'}]}]);
                    document.documentElement.dataset.registerProbe = JSON.stringify({ok:true});
                  } catch (e) {
                    const error = JSON.stringify({ok:false, error:String(e)});
                    if (!document.documentElement.dataset.getScriptsProbe)
                      document.documentElement.dataset.getScriptsProbe = error;
                    document.documentElement.dataset.registerProbe = error;
                  }
                })();
                """);
            for (int i = 0; i < 25; i++)
            {
                Result.RegisterResult = await core.ExecuteScriptAsync("document.documentElement.dataset.registerProbe ?? null");
                if (Result.RegisterResult != "null") break;
                await Task.Delay(100);
            }
            Result.GetScriptsResult = await core.ExecuteScriptAsync("document.documentElement.dataset.getScriptsProbe ?? null");

            var extensionsPage = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            void OnExtensionsPageNavigation(object? sender, CoreWebView2NavigationCompletedEventArgs e) =>
                extensionsPage.TrySetResult(e.IsSuccess);
            core.NavigationCompleted += OnExtensionsPageNavigation;
            core.Navigate("chrome://extensions/");
            Result.ExtensionsPageLoaded = await extensionsPage.Task.WaitAsync(TimeSpan.FromSeconds(15));
            core.NavigationCompleted -= OnExtensionsPageNavigation;
            Result.ExtensionsPageContext = await core.ExecuteScriptAsync("""
                ({url:location.href, title:document.title, body:document.body?.innerText?.slice(0,300)})
                """);
        }
        catch (Exception ex)
        {
            Result.Error = ex.ToString();
        }
        finally { Close(); }
    }
}
