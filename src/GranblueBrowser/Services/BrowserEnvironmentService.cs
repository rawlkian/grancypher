using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed class BrowserEnvironmentService
{
    private readonly string _userDataDirectory;
    private readonly SettingsService _settings;
    private readonly bool _cacheEnabled;
    private readonly BrowserUserAgentMode _userAgentMode;
    private readonly SemaphoreSlim _gate = new(1, 1);
    private CoreWebView2Environment? _environment;
    private bool _initialCacheClearDone;

    public BrowserEnvironmentService(string cookiesDirectory, string cacheDirectory, SettingsService settings)
    {
        _settings = settings;
        _cacheEnabled = settings.Current.LocalCacheEnabled;
        _userAgentMode = settings.Current.UserAgentMode;
        _userDataDirectory = cookiesDirectory;
        _cacheDirectory = cacheDirectory;
    }

    private readonly string _cacheDirectory;

    // Keep new panes/popups consistent if a saved change is waiting for restart.
    public void ConfigureUserAgent(CoreWebView2 webView) => BrowserUserAgentService.Apply(webView, _userAgentMode);
    public void AttachPopup(CoreWebView2NewWindowRequestedEventArgs request, CoreWebView2 popup) =>
        BrowserUserAgentService.AttachPopup(request, popup, _userAgentMode);

    public async Task<CoreWebView2Environment> GetAsync()
    {
        if (_environment is not null)
        {
            return _environment;
        }

        await _gate.WaitAsync();
        try
        {
            if (_environment is not null)
            {
                return _environment;
            }

            Directory.CreateDirectory(_userDataDirectory);
            var options = new CoreWebView2EnvironmentOptions
            {
                AdditionalBrowserArguments = CreateBrowserArguments(_settings.Current, _cacheDirectory),
                AreBrowserExtensionsEnabled = true,
                ScrollBarStyle = CoreWebView2ScrollbarStyle.FluentOverlay
            };

            _environment = await CoreWebView2Environment.CreateWithOptionsAsync(
                browserExecutableFolder: null,
                userDataFolder: _userDataDirectory,
                options);

            AppServices.Log($"Browser environment created; backgroundJsCacheOptimizationEnabled={_settings.Current.BackgroundJsCacheOptimizationEnabled}; backgroundResourceLoadingOptimizationEnabled={_settings.Current.BackgroundResourceLoadingOptimizationEnabled}.");
            return _environment;
        }
        finally
        {
            _gate.Release();
        }
    }

    public async Task ConfigureCacheAsync(CoreWebView2 webView)
    {
        if (_cacheEnabled) return;

        // Disable the HTTP cache before the first navigation, without discarding cookies.
        await webView.CallDevToolsProtocolMethodAsync("Network.setCacheDisabled", "{\"cacheDisabled\":true}");
        if (_initialCacheClearDone) return;

        await _gate.WaitAsync();
        try
        {
            if (_initialCacheClearDone) return;
            await webView.Profile.ClearBrowsingDataAsync(
                CoreWebView2BrowsingDataKinds.DiskCache | CoreWebView2BrowsingDataKinds.CacheStorage);
            _initialCacheClearDone = true;
        }
        finally { _gate.Release(); }
    }

    private static string CreateBrowserArguments(AppSettings settings, string cacheDirectory)
    {
        var arguments = new List<string> { $"--disk-cache-dir=\"{cacheDirectory}\"" };
        arguments.Add("--allowlisted-extension-id=" + HostCaptureIdentity.ExtensionId);
        // Independent native optimizations; host disk/RAM resource caching is separate.
        var disabledFeatures = new List<string>();
        if (!settings.BackgroundJsCacheOptimizationEnabled) disabledFeatures.Add("ConsumeCodeCacheOffThread");
        if (!settings.BackgroundResourceLoadingOptimizationEnabled) disabledFeatures.Add("BackgroundResourceFetch");
        if (disabledFeatures.Count > 0)
            arguments.Add("--disable-features=" + string.Join(",", disabledFeatures));
        if (settings.SilentDebuggerExtensionApiEnabled)
            arguments.Add("--silent-debugger-extension-api");
        // Experimental override. The runtime can reject a backend or fall back to software.
        // Default leaves Chromium's GPU selection and hardware acceleration unchanged.
        if (settings.GraphicsBackend == BrowserGraphicsBackend.Direct3D11)
            arguments.Add("--use-angle=d3d11");
        else if (settings.GraphicsBackend == BrowserGraphicsBackend.OpenGL)
            arguments.Add("--use-angle=gl");
        arguments.Add(settings.ProxyMode switch
        {
            ProxyMode.Direct => "--no-proxy-server",
            ProxyMode.Manual when IsValidProxy(settings.ManualProxy) => $"--proxy-server={settings.ManualProxy}",
            ProxyMode.Pac when IsValidPacUrl(settings.PacUrl) => $"--proxy-pac-url={settings.PacUrl}",
            _ => string.Empty
        });
        return string.Join(' ', arguments.Where(x => x.Length > 0));
    }

    private static bool IsValidProxy(string value) =>
        Uri.TryCreate(value, UriKind.Absolute, out var uri) &&
        uri.Scheme is "http" or "https" or "socks4" or "socks5" &&
        !string.IsNullOrWhiteSpace(uri.Host);

    private static bool IsValidPacUrl(string value) =>
        Uri.TryCreate(value, UriKind.Absolute, out var uri) &&
        uri.Scheme is "http" or "https" && !string.IsNullOrWhiteSpace(uri.Host);
}
