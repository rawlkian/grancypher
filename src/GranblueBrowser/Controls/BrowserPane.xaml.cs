using System.Globalization;
using System.Text.Json;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Controls;

public sealed partial class BrowserPane : UserControl
{
    private bool _initialized;
    private bool _initializing;
    private Uri? _pendingUri;
    private ulong _activeNavigationId;
    private int _navigationToken;
    private bool _waitingForGameCrop;
    private bool _identityDialogVisible;
    private int _identityDialogRevision;
    private readonly List<string> _userScriptRegistrations = [];
    private readonly List<UserScriptMenuCommand> _userScriptMenuCommands = [];
    private string? _shortcutRegistration;
    private string? _interactionRegistration;
    private int _zoomTipToken;
    private string? _zoomRegistration;
    private readonly SemaphoreSlim _zoomRegistrationGate = new(1, 1);
    private readonly SemaphoreSlim _nativeZoomGate = new(1, 1);
    internal Func<CoreWebView2, double, Task<double>>? NativeZoomHandler { get; set; }

    public BrowserPane()
    {
        InitializeComponent();
        Loaded += OnLoaded;
        Loaded += (_, _) => { if (GameView.CoreWebView2 is { } view) AppServices.ResourceCache.SetViewActive(view, true); };
        Unloaded += (_, _) => { if (GameView.CoreWebView2 is { } view) AppServices.ResourceCache.SetViewActive(view, false); };
    }

    public event EventHandler<Uri?>? AddressChanged;
    public event EventHandler<string>? StatusChanged;
    public event EventHandler<GameSizeChangedEventArgs>? GameSizeChanged;
    public event EventHandler? Activated;
    public event EventHandler<string>? ShortcutPressed;
    public event EventHandler<bool>? IdentityDialogVisibilityChanged;

    public bool AutoInitialize { get; set; } = true;
    public bool IsSecondaryPane { get; set; }
    public Uri? CurrentUri => GameView.Source;
    internal Visibility SetPageVisibility(Visibility visibility)
    {
        var previous = GameView.Visibility;
        GameView.Visibility = visibility;
        return previous;
    }
    public bool CanGoBack => GameView.CanGoBack;
    public bool CanGoForward => GameView.CanGoForward;
    public IReadOnlyList<UserScriptMenuCommand> UserScriptMenuCommands => _userScriptMenuCommands;
    public double? LastGameContentWidth { get; private set; }
    public double? LastGameViewportWidth { get; private set; }
    public CoreWebView2Profile? Profile => GameView.CoreWebView2?.Profile;
    internal CoreWebView2? CoreWebView => GameView.CoreWebView2;
    private WebViewCursorBridge? _extensionCursorBridge;
    internal void InitializePageCursor(nint owner) => _extensionCursorBridge ??= new WebViewCursorBridge(GameView, owner);

    private void GameView_OnGotFocus(object sender, RoutedEventArgs e) => Activated?.Invoke(this, EventArgs.Empty);
    private void GameView_OnPointerPressed(object sender, PointerRoutedEventArgs e) => Activated?.Invoke(this, EventArgs.Empty);

    public async Task<bool> ReapplyGameCropAsync()
    {
        if (GameView.CoreWebView2 is not { } core) return false;
        var navigationToken = _navigationToken;
        var width = await PageCustomizationService.ReapplyAsync(core);
        if (width is null || navigationToken != _navigationToken) return false;
        LastGameContentWidth = width.Value.ContentWidth;
        LastGameViewportWidth = width.Value.ViewportWidth;
        return true;
    }

    public async Task InitializeAsync()
    {
        if (_initialized || _initializing)
        {
            return;
        }

        _initializing = true;
        try
        {
            var environment = await AppServices.BrowserEnvironment.GetAsync();
            await GameView.EnsureCoreWebView2Async(environment);
            await PageScrollbarService.RegisterAsync(GameView.CoreWebView2);
            AppServices.BrowserEnvironment.ConfigureUserAgent(GameView.CoreWebView2);
            MobageNavigationService.Register(GameView.CoreWebView2);
            AppServices.BrowserAudio.SetMuted(AppServices.Settings.Current.MuteGameWindows);
            AppServices.BrowserAudio.Register(GameView.CoreWebView2);

            await AppServices.BrowserEnvironment.ConfigureCacheAsync(GameView.CoreWebView2);
            if (AppServices.Settings.Current.LocalCacheEnabled)
                AppServices.ResourceCache.Register(GameView.CoreWebView2);

            GameView.CoreWebView2.Profile.PreferredColorScheme = CoreWebView2PreferredColorScheme.Light;
            GameView.CoreWebView2.Settings.AreDefaultContextMenusEnabled =
                AppServices.Settings.Current.ContextMenusEnabled;
            GameView.CoreWebView2.Settings.AreDevToolsEnabled = true;
            GameView.CoreWebView2.Settings.IsStatusBarEnabled = false;
            // Ctrl+wheel is handled per pane so it survives refresh/navigation.
            GameView.CoreWebView2.Settings.IsZoomControlEnabled = false;
            GameView.CoreWebView2.Settings.AreBrowserAcceleratorKeysEnabled = false;
            GameView.CoreWebView2.Settings.IsWebMessageEnabled = true;
            GameView.CoreWebView2.NavigationStarting += OnNavigationStarting;
            GameView.CoreWebView2.NavigationCompleted += OnNavigationCompleted;
            if (NativeBrowserZoom.IsEnabled)
                GameView.CoreWebView2.ContentLoading += async (_, _) =>
                {
                    try { await ApplyNativeZoomAsync(); }
                    catch (Exception ex) { AppServices.Log($"Native zoom on content loading failed: {ex.Message}"); }
                };
            GameView.CoreWebView2.SourceChanged += (_, _) => AddressChanged?.Invoke(this, CurrentUri);
            GameView.CoreWebView2.NewWindowRequested += BrowserPopupService.OnNewWindowRequested;
            GameView.CoreWebView2.WebMessageReceived += OnWebMessageReceived;
            GameView.CoreWebView2.FrameCreated += (_, args) => AttachPageCursorFrame(args.Frame);
            GameView.CoreWebView2.ProcessFailed += OnBrowserProcessFailed;
            AppServices.Debug($"WebView2 initialized; version={environment.BrowserVersionString}.");

            await PageCustomizationService.RegisterAsync(GameView.CoreWebView2);
            await GameView.CoreWebView2.AddScriptToExecuteOnDocumentCreatedAsync(PageCursorScript.Source);
            GameView.CoreWebView2.NavigationStarting += async (_, _) =>
            {
                if (_extensionCursorBridge is { } bridge) await bridge.SetImageAsync("");
            };
            _interactionRegistration = await PageCustomizationService.RegisterInteractionSettingsAsync(
                GameView.CoreWebView2, AppServices.Settings.Current.ElementDraggingEnabled);
            await RefreshZoomRegistrationAsync();
            await RefreshShortcutsAsync();
            await RefreshUserScriptsAsync();
            await AppServices.Extensions.LoadConfiguredAsync(GameView.CoreWebView2);
            await AppServices.Extensions.RegisterViewAsync(GameView.CoreWebView2);
            await TarouCompatibilityService.RegisterAsync(GameView.CoreWebView2);
            await TarouNotificationAudio.RegisterAsync(GameView.CoreWebView2);
            await BrowserLoginDiagnostics.RegisterAsync(GameView.CoreWebView2);
            try
            {
                var shown = GameView.CoreWebView2.GetDevToolsProtocolEventReceiver("FedCm.dialogShown");
                var closed = GameView.CoreWebView2.GetDevToolsProtocolEventReceiver("FedCm.dialogClosed");
                shown.DevToolsProtocolEventReceived += async (_, _) => await SetIdentityDialogVisibleAsync(true);
                closed.DevToolsProtocolEventReceived += async (_, _) => await SetIdentityDialogVisibleAsync(false);
                await GameView.CoreWebView2.CallDevToolsProtocolMethodAsync("FedCm.enable", "{}");
            }
            catch (Exception ex) { AppServices.Log($"FedCM dialog observation unavailable: {ex.Message}"); }

            var destination = _pendingUri ?? new Uri(AppServices.Settings.Current.HomeUrl);
            _pendingUri = null;
            // Navigation must wait until all document-start scripts are installed.
            _initialized = true;
            GameView.Source = destination;
        }
        catch (Exception ex)
        {
            _initialized = false;
            ShowStatus($"WebView2 初始化失败：{ex.Message}", keepVisible: true);
            AppServices.Log(ex.ToString());
        }
        finally { _initializing = false; }
    }

    public void Navigate(string address)
    {
        if (!TryNormalizeAddress(address, out var uri))
        {
            ShowStatus("地址无效", keepVisible: true);
            return;
        }

        if (!_initialized || GameView.CoreWebView2 is null)
        {
            _pendingUri = uri;
            return;
        }

        GameView.Source = uri;
    }

    public async Task GoBackAsync()
    {
        if (GameView.CoreWebView2 is not { } core) return;

        // Use the page's standard session history for GBF. This is the same
        // history traversal as a browser Back action; it does not click game UI.
        if (string.Equals(CurrentUri?.Host, "game.granbluefantasy.jp", StringComparison.OrdinalIgnoreCase))
        {
            try
            {
                await core.ExecuteScriptAsync("window.history.back()");
            }
            catch (Exception ex)
            {
                AppServices.Log($"Game history back failed: {ex}");
            }
            return;
        }

        if (core.CanGoBack) core.GoBack();
    }

    public void GoForward()
    {
        if (GameView.CanGoForward) GameView.GoForward();
    }

    public void Reload() => GameView.CoreWebView2?.Reload();

    public async Task RefreshUserScriptsAsync()
    {
        if (GameView.CoreWebView2 is not { } core) return;
        ClearUserScriptMenuCommands();
        foreach (var id in _userScriptRegistrations) core.RemoveScriptToExecuteOnDocumentCreated(id);
        _userScriptRegistrations.Clear();
        _userScriptRegistrations.AddRange(await UserScriptService.RegisterAsync(core, AppServices.Settings.Current.UserScripts));
    }

    public async Task RefreshShortcutsAsync()
    {
        if (GameView.CoreWebView2 is not { } core) return;
        if (_shortcutRegistration is { } id) core.RemoveScriptToExecuteOnDocumentCreated(id);
        _shortcutRegistration = await core.AddScriptToExecuteOnDocumentCreatedAsync(
            ShortcutService.BuildBrowserScript(AppServices.Settings.Current));
    }

    public async Task RefreshInteractionSettingsAsync()
    {
        if (GameView.CoreWebView2 is not { } core) return;
        if (_interactionRegistration is { } id) core.RemoveScriptToExecuteOnDocumentCreated(id);
        var settings = AppServices.Settings.Current;
        _interactionRegistration = await PageCustomizationService.RegisterInteractionSettingsAsync(
            core, settings.ElementDraggingEnabled);
        await PageCustomizationService.ApplyInteractionSettingsAsync(
            core, settings.ContextMenusEnabled, settings.ElementDraggingEnabled);
    }

    public async Task ReloadIgnoringCacheAsync()
    {
        if (GameView.CoreWebView2 is not { } webView)
            throw new InvalidOperationException("游戏窗口尚未初始化。");
        AppServices.ResourceCache.BeginRefresh(webView);
        await webView.CallDevToolsProtocolMethodAsync("Page.reload", "{\"ignoreCache\":true}");
    }

    public void OpenDevTools() => GameView.CoreWebView2?.OpenDevToolsWindow();

    public void InvokeUserScriptMenuCommand(UserScriptMenuCommand command)
    {
        if (!_userScriptMenuCommands.Any(item => item.ScriptId == command.ScriptId &&
                                              item.CommandId == command.CommandId)) return;
        GameView.CoreWebView2?.PostWebMessageAsJson(JsonSerializer.Serialize(new
        {
            type = "grancypher:userscript-menu:invoke",
            scriptId = command.ScriptId,
            commandId = command.CommandId
        }));
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        if (AutoInitialize)
        {
            await InitializeAsync();
        }
    }

    private void OnNavigationStarting(CoreWebView2 sender, CoreWebView2NavigationStartingEventArgs args)
    {
        _activeNavigationId = args.NavigationId;
        if (AppServices.DebugEnabled)
            AppServices.Debug($"Navigation starting; id={args.NavigationId}; host={(Uri.TryCreate(args.Uri, UriKind.Absolute, out var logUri) ? logUri.Host : "unknown")}; userInitiated={args.IsUserInitiated}; redirected={args.IsRedirected}.");
        if (Uri.TryCreate(args.Uri, UriKind.Absolute, out var identityDestination) &&
            identityDestination.Host is not ("game.granbluefantasy.jp" or "gbf.game.mbga.jp"))
            _ = SetIdentityDialogVisibleAsync(false);
        // Resizing cannot identify a spurious reload. Login scripts may legitimately
        // navigate to the same URL while the account dialog expands or restores us.
        ClearUserScriptMenuCommands();

        LastGameContentWidth = null;
        LastGameViewportWidth = null;
        var gameNavigation = Uri.TryCreate(args.Uri, UriKind.Absolute, out var destination) &&
                             string.Equals(destination.Host, "game.granbluefantasy.jp", StringComparison.OrdinalIgnoreCase);
        _waitingForGameCrop = gameNavigation;
        // The document-start crop stylesheet hides the Mobage rail. Hiding the
        // whole WebView during navigation exposed the light host surface as a flash.
        GameView.DefaultBackgroundColor = gameNavigation
            ? Windows.UI.Color.FromArgb(255, 20, 15, 18)
            : Windows.UI.Color.FromArgb(255, 255, 255, 255);
        var token = ++_navigationToken;
        if (gameNavigation) _ = RevealIfCropStallsAsync(token);
        ShowStatus("Loading...");
    }

    private async Task SetIdentityDialogVisibleAsync(bool visible)
    {
        if (_identityDialogVisible == visible) return;
        _identityDialogVisible = visible;
        var revision = ++_identityDialogRevision;
        if (GameView.CoreWebView2 is { } webView)
        {
            try { await PageCustomizationService.ProtectIdentityDialogResizeAsync(webView, visible); }
            catch (Exception ex) { AppServices.Log($"Identity resize protection unavailable: {ex.Message}"); }
        }
        if (revision != _identityDialogRevision) return;
        AppServices.Debug($"Identity dialog {(visible ? "shown" : "closed")}.");
        IdentityDialogVisibilityChanged?.Invoke(this, visible);
    }

    private async void OnNavigationCompleted(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args)
    {
        AppServices.Debug($"Navigation completed; id={args.NavigationId}; activeId={_activeNavigationId}; host={CurrentUri?.Host ?? "unknown"}; success={args.IsSuccess}; status={args.WebErrorStatus}.");
        // A redirect or a newer navigation may replace a pending request. Its late
        // failure must not cover the current document with an obsolete error.
        if (args.NavigationId != _activeNavigationId) return;
        if (args.WebErrorStatus == CoreWebView2WebErrorStatus.OperationCanceled)
        {
            return;
        }

        if (args.IsSuccess)
        {
            // Document-start registration alone is insufficient for the initial restored game page.
            // Reinstall in the loaded document without navigating or duplicating listeners.
            try
            {
                var settings = AppServices.Settings.Current;
                if (NativeBrowserZoom.IsEnabled) await ApplyNativeZoomAsync();
                await sender.ExecuteScriptAsync(BrowserZoomScript.Create(IsSecondaryPane
                    ? settings.SecondaryBrowserZoom : settings.PrimaryBrowserZoom, NativeBrowserZoom.IsEnabled));
            }
            catch (Exception ex)
            {
                AppServices.Log($"Could not ensure browser zoom: {ex.Message}");
                if (NativeBrowserZoom.IsEnabled && args.NavigationId == _activeNavigationId)
                {
                    ShowStatus("原生缩放失败，请查看程序日志。", keepVisible: true);
                    return;
                }
            }
            if (args.NavigationId != _activeNavigationId) return;
            if (!_waitingForGameCrop) StatusOverlay.Visibility = Visibility.Collapsed;
            StatusChanged?.Invoke(this, "就绪");
        }
        else
        {
            AppServices.Log($"Navigation failed; id={args.NavigationId}; scheme={CurrentUri?.Scheme}; host={CurrentUri?.Host}; status={args.WebErrorStatus}.");
            _waitingForGameCrop = false;
            ShowStatus($"加载失败：{args.WebErrorStatus}", keepVisible: true);
        }

        AddressChanged?.Invoke(this, CurrentUri);
    }

    private void OnWebMessageReceived(CoreWebView2 sender, CoreWebView2WebMessageReceivedEventArgs args)
    {
        const string prefix = "grancypher:game-width:";
        string message;
        try
        {
            message = args.TryGetWebMessageAsString();
        }

        catch (ArgumentException)
        {
            return;
        }

        const string shortcutPrefix = "grancypher:shortcut:";
        const string cursorPrefix = "grancypher:page-cursor:";
        if (message.StartsWith(cursorPrefix, StringComparison.Ordinal))
        {
            _ = ApplyPageCursorAsync(message[cursorPrefix.Length..]);
            return;
        }
        const string zoomPrefix = "grancypher:zoom:";
        if (message.StartsWith(zoomPrefix, StringComparison.Ordinal))
        {
            if (double.TryParse(message[zoomPrefix.Length..], NumberStyles.Float,
                    CultureInfo.InvariantCulture, out var factor) && factor is >= 0.5 and <= 2.5)
            {
                ShowZoomTip(factor);
                var settings = AppServices.Settings.Current;
                if (IsSecondaryPane) settings.SecondaryBrowserZoom = factor;
                else settings.PrimaryBrowserZoom = factor;
                _ = PersistZoomAsync();
            }
            return;
        }
        if (message.StartsWith(shortcutPrefix, StringComparison.Ordinal))
        {
            ShortcutPressed?.Invoke(this, message[shortcutPrefix.Length..]);
            return;
        }

        if (message is "grancypher:game-size-changed" or "grancypher:game-layout-changed")
        {
            if (Uri.TryCreate(args.Source, UriKind.Absolute, out var sizeSource) &&
                sizeSource.Host.Equals("game.granbluefantasy.jp", StringComparison.OrdinalIgnoreCase))
                GameSizeChanged?.Invoke(this, new GameSizeChangedEventArgs(
                    alwaysFit: message == "grancypher:game-size-changed"));
            return;
        }

        const string menuAddPrefix = "grancypher:userscript-menu:add:";
        const string menuRemovePrefix = "grancypher:userscript-menu:remove:";
        const string scriptErrorPrefix = "grancypher:userscript-error:";
        if (message.StartsWith(scriptErrorPrefix, StringComparison.Ordinal))
        {
            LogUserScriptError(message[scriptErrorPrefix.Length..], args.Source);
            return;
        }
        if (message.StartsWith(menuAddPrefix, StringComparison.Ordinal))
        {
            UpdateUserScriptMenuCommands(message[menuAddPrefix.Length..], args.Source, remove: false);
            return;
        }
        if (message.StartsWith(menuRemovePrefix, StringComparison.Ordinal))
        {
            UpdateUserScriptMenuCommands(message[menuRemovePrefix.Length..], args.Source, remove: true);
            return;
        }

        if (!Uri.TryCreate(args.Source, UriKind.Absolute, out var source) ||
            !string.Equals(source.Host, "game.granbluefantasy.jp", StringComparison.OrdinalIgnoreCase)) return;

        var dimensions = message.StartsWith(prefix, StringComparison.Ordinal)
            ? message.AsSpan(prefix.Length) : ReadOnlySpan<char>.Empty;
        var separator = dimensions.IndexOf(':');
        if (separator >= 0 &&
            double.TryParse(dimensions[..separator], NumberStyles.Float,
                CultureInfo.InvariantCulture, out var width) &&
            double.TryParse(dimensions[(separator + 1)..], NumberStyles.Float,
                CultureInfo.InvariantCulture, out var viewport) &&
            viewport > 0 &&
            width is >= 160 and <= 1200)
        {
            var contentChanged = LastGameContentWidth is not { } previousWidth || Math.Abs(width - previousWidth) > 1;
            LastGameContentWidth = width;
            LastGameViewportWidth = viewport;
            if (_waitingForGameCrop) _ = RevealAfterCropAsync(_navigationToken);
            // Like POPUP's initial sizing, fit the first valid measurement too.
            // A rebuilt game container resets the JS zoom observer's baseline;
            // its width report must still be able to trigger native fitting.
            if (contentChanged)
            {
                AppServices.Debug($"Game content width changed; content={width}; viewport={viewport}.");
                GameSizeChanged?.Invoke(this, new GameSizeChangedEventArgs(alwaysFit: false));
            }
        }
    }

    private void AttachPageCursorFrame(CoreWebView2Frame frame)
    {
        frame.WebMessageReceived += (sender, args) =>
        {
            try
            {
                const string prefix = "grancypher:page-cursor:";
                var message = args.TryGetWebMessageAsString();
                if (message.StartsWith(prefix, StringComparison.Ordinal)) _ = ApplyPageCursorAsync(message[prefix.Length..]);
            }
            catch (ArgumentException) { }
        };
        frame.FrameCreated += (_, args) => AttachPageCursorFrame(args.Frame);
    }

    private async Task ApplyPageCursorAsync(string payload)
    {
        if (payload.Length > 262144 || _extensionCursorBridge is not { } bridge) return;
        try
        {
            using var document = JsonDocument.Parse(payload);
            var state = document.RootElement;
            await bridge.SetImageAsync(state.GetProperty("image").GetString() ?? "",
                state.GetProperty("x").GetInt32(), state.GetProperty("y").GetInt32());
        }
        catch (Exception ex) { AppServices.Debug($"Page cursor unavailable: {ex.Message}"); }
    }

    private void LogUserScriptError(string payload, string source)
    {
        if (payload.Length > 16000 || !Uri.TryCreate(source, UriKind.Absolute, out var sourceUri) ||
            sourceUri.Scheme is not ("http" or "https")) return;
        try
        {
            using var document = JsonDocument.Parse(payload);
            var root = document.RootElement;
            var scriptId = root.GetProperty("scriptId").GetString();
            var script = AppServices.Settings.Current.UserScripts.FirstOrDefault(item =>
                item.Enabled && item.Id == scriptId);
            if (script is null) return;
            var phase = root.GetProperty("phase").GetString();
            if (phase is not ("execution" or "menu")) return;
            var detail = root.GetProperty("message").GetString() ?? string.Empty;
            if (detail.Length > 2000) detail = detail[..2000];
            AppServices.Log($"Userscript {script.Name} ({script.Id}) {phase} failed: {detail.Replace('\r', ' ').Replace('\n', ' ')}");
        }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException)
        {
            AppServices.Debug($"Invalid userscript error message: {ex.Message}");
        }
    }

    private void ClearUserScriptMenuCommands() => _userScriptMenuCommands.Clear();

    private void UpdateUserScriptMenuCommands(string payload, string source, bool remove)
    {
        if (payload.Length > 4096 || !Uri.TryCreate(source, UriKind.Absolute, out var sourceUri) ||
            sourceUri.Scheme is not ("http" or "https")) return;
        try
        {
            using var document = JsonDocument.Parse(payload);
            var root = document.RootElement;
            var scriptId = root.GetProperty("scriptId").GetString();
            var commandId = root.GetProperty("commandId").GetString();
            if (string.IsNullOrWhiteSpace(scriptId) || string.IsNullOrWhiteSpace(commandId)) return;
            var script = AppServices.Settings.Current.UserScripts.FirstOrDefault(item =>
                item.Enabled && item.Id == scriptId);
            if (script is null) return;

            _userScriptMenuCommands.RemoveAll(item => item.ScriptId == scriptId && item.CommandId == commandId);
            if (remove) return;
            var caption = root.GetProperty("caption").GetString()?.Trim();
            if (string.IsNullOrWhiteSpace(caption)) return;
            if (caption.Length > 80) caption = caption[..80];
            _userScriptMenuCommands.Add(new UserScriptMenuCommand(scriptId, script.Name, commandId, caption));
        }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException)
        {
            AppServices.Log($"Invalid userscript menu message: {ex.Message}");
        }
    }

    private async Task RevealAfterCropAsync(int token)
    {
        await Task.Delay(80);
        if (token != _navigationToken) return;
        _waitingForGameCrop = false;
        StatusOverlay.Visibility = Visibility.Collapsed;
    }

    private async Task RevealIfCropStallsAsync(int token)
    {
        await Task.Delay(5000);
        if (token != _navigationToken || !_waitingForGameCrop) return;
        _waitingForGameCrop = false;
        StatusOverlay.Visibility = Visibility.Collapsed;
    }

    private void OnBrowserProcessFailed(CoreWebView2 sender, CoreWebView2ProcessFailedEventArgs args)
    {
        // Some native properties may be unavailable after the browser process
        // exits. A missing detail must not hide the original failure or its UI.
        static string Read(Func<string> read)
        {
            try { return read(); }
            catch (Exception ex) { return $"unavailable({ex.GetType().Name})"; }
        }
        var kind = args.ProcessFailedKind;
        var reason = Read(() => args.Reason.ToString());
        var exit = Read(() => $"{args.ExitCode} (0x{unchecked((uint)args.ExitCode):X8})");
        var settings = AppServices.Settings.Current;
        AppServices.Log($"WebView2 process failed: kind={kind}; reason={reason}; exitCode={exit}; " +
            $"description={Read(() => args.ProcessDescription)}; " +
            $"runtime={Read(() => sender.Environment.BrowserVersionString)}; " +
            $"failureReports={Read(() => sender.Environment.FailureReportFolderPath)}; " +
            $"appVersion={UpdateService.CurrentVersion}; " +
            $"build={typeof(BrowserPane).Assembly.GetCustomAttributes(typeof(System.Reflection.AssemblyInformationalVersionAttribute), false).OfType<System.Reflection.AssemblyInformationalVersionAttribute>().FirstOrDefault()?.InformationalVersion}; " +
            $"OS={Environment.OSVersion}; nativeBrowserZoomEnabled={NativeBrowserZoom.IsEnabled}; mapInputBoundaryFixEnabled={GameInputBoundaryService.IsRegistered(sender)}; " +
            $"architecture={System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture}; " +
            $"graphicsBackend={settings.GraphicsBackend}; extensionsEnabled={settings.ChromeExtensionsEnabled}; " +
            $"pane={(IsSecondaryPane ? "secondary" : "primary")}; " +
            $"zoom={(IsSecondaryPane ? settings.SecondaryBrowserZoom : settings.PrimaryBrowserZoom).ToString(CultureInfo.InvariantCulture)}");
        var recovery = kind == CoreWebView2ProcessFailedKind.RenderProcessExited ? "；请尝试刷新页面" : "";
        ShowStatus($"浏览器进程异常：{kind}；原因：{reason}；退出码：{exit}{recovery}", keepVisible: true);
    }

    private void ShowStatus(string message, bool keepVisible = false)
    {
        StatusText.Text = message;
        LoadingIndicator.IsActive = !keepVisible;
        LoadingIndicator.Visibility = keepVisible ? Visibility.Collapsed : Visibility.Visible;
        StatusOverlay.Visibility = Visibility.Visible;
        StatusChanged?.Invoke(this, message);
    }

    private async void ShowZoomTip(double factor)
    {
        var token = ++_zoomTipToken;
        ZoomText.Text = $"缩放 {factor:P0}";
        ZoomOverlay.Visibility = Visibility.Visible;
        await Task.Delay(1600);
        if (token == _zoomTipToken) ZoomOverlay.Visibility = Visibility.Collapsed;
    }

    private async Task PersistZoomAsync()
    {
        if (NativeBrowserZoom.IsEnabled)
        {
            try
            {
                await ApplyNativeZoomAsync();
                GameSizeChanged?.Invoke(this, new GameSizeChangedEventArgs(alwaysFit: false));
            }
            catch (Exception ex)
            {
                AppServices.Log($"Could not apply native browser zoom: {ex.Message}");
                ShowStatus("原生缩放失败，请查看程序日志。", keepVisible: true);
                return;
            }
        }
        try { await AppServices.Settings.SaveAsync(); }
        catch (Exception ex) { AppServices.Log($"Could not save browser zoom: {ex.Message}"); }
        try { await RefreshZoomRegistrationAsync(); }
        catch (Exception ex) { AppServices.Log($"Could not refresh browser zoom registration: {ex.Message}"); }
    }

    private async Task ApplyNativeZoomAsync()
    {
        await _nativeZoomGate.WaitAsync();
        try
        {
            if (GameView.CoreWebView2 is not { } core) return;
            var handler = NativeZoomHandler ?? throw new InvalidOperationException("Native zoom host is unavailable.");
            var settings = AppServices.Settings.Current;
            var factor = IsSecondaryPane ? settings.SecondaryBrowserZoom : settings.PrimaryBrowserZoom;
            var applied = await handler(core, factor);
            AppServices.Debug($"Native zoom applied; pane={(IsSecondaryPane ? "secondary" : "primary")}; factor={applied.ToString(CultureInfo.InvariantCulture)}.");
        }
        finally { _nativeZoomGate.Release(); }
    }

    private async Task RefreshZoomRegistrationAsync()
    {
        await _zoomRegistrationGate.WaitAsync();
        try
        {
            if (GameView.CoreWebView2 is not { } core) return;
            var settings = AppServices.Settings.Current;
            var factor = IsSecondaryPane ? settings.SecondaryBrowserZoom : settings.PrimaryBrowserZoom;
            var script = BrowserZoomScript.Create(factor, NativeBrowserZoom.IsEnabled);
            // Install the new baseline before removing the old script, avoiding a navigation gap.
            var registration = await core.AddScriptToExecuteOnDocumentCreatedAsync(script);
            if (_zoomRegistration is not null) core.RemoveScriptToExecuteOnDocumentCreated(_zoomRegistration);
            _zoomRegistration = registration;
        }
        finally { _zoomRegistrationGate.Release(); }
    }

    private static bool TryNormalizeAddress(string address, out Uri uri)
    {
        address = address.Trim();
        if (Uri.TryCreate(address, UriKind.Absolute, out uri!) && uri.Scheme is "http" or "https")
        {
            return true;
        }

        return Uri.TryCreate($"https://{address}", UriKind.Absolute, out uri!) &&
               uri.Scheme is "http" or "https";
    }
}

public sealed class GameSizeChangedEventArgs(bool alwaysFit) : EventArgs
{
    public bool AlwaysFit { get; } = alwaysFit;
}

public sealed record UserScriptMenuCommand(string ScriptId, string ScriptName, string CommandId, string Caption);
