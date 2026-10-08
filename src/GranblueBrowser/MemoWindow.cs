using System.Text.Json;
using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;
using Microsoft.Windows.Storage.Pickers;
using Windows.Graphics;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed class MemoWindow : Window
{
    private const string Origin = "https://memo.grancypher.local";
    private readonly WebView2 _view = new();
    private readonly Grid _root = new();
    private readonly MemoService _memos = new(AppServices.Settings);
    private readonly Queue<string> _messages = new();
    private readonly SemaphoreSlim _flushGate = new(1, 1);
    private readonly OverlappedPresenter? _presenter;
    private bool _draining, _ready, _closed, _allowClose, _closing;
    private string? _selectedId;

    public MemoWindow(AppWindow owner)
    {
        Title = LocalizationService.Translate("Grancypher · 备忘录", AppServices.Settings.Current.Language);
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        var work = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Primary).WorkArea;
        var scale = WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this));
        var width = Math.Min((int)(1180 * scale), Math.Max(1, work.Width - 40));
        var height = Math.Min((int)(800 * scale), Math.Max(1, work.Height - 40));
        AppWindow.Resize(new SizeInt32(width, height));
        AppWindow.Move(new PointInt32(work.X + (work.Width - width) / 2, work.Y + (work.Height - height) / 2));
        _root.Children.Add(_view); Content = _root;
        RefreshAppearance();
        AppWindow.Closing += OnClosing;
        Closed += (_, _) => { _closed = true; _ready = false; _view.Close(); };
        _root.Loaded += async (_, _) => await InitializeAsync();
    }

    public void RefreshAppearance()
    {
        var settings = AppServices.Settings.Current;
        Title = LocalizationService.Translate("Grancypher · 备忘录", settings.Language);
        AppearanceService.Apply(settings, _root);
        AppearanceService.ApplyBackdrop(this, settings);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), settings.WindowOpacity);
        SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: !settings.MemoMinimalMode);
        if (_ready) Send(new { type = "config", dark = AppearanceService.ResolveTheme(settings) == ElementTheme.Dark,
            listVisible = settings.MemoListVisible, minimal = settings.MemoMinimalMode });
    }

    public void SetAlwaysOnTop(bool browserPinned)
    {
        var follow = AppServices.Settings.Current.MemoFollowAlwaysOnTop;
        if (_presenter is not null) _presenter.IsAlwaysOnTop = follow && browserPinned;
    }

    public void ReloadNotes()
    {
        _messages.Clear();
        _selectedId = _memos.Notes.FirstOrDefault(note => !note.IsArchived)?.Id;
        if (_ready) { RefreshAppearance(); SendState(); }
    }

    public new void Close()
    {
        if (_allowClose || !_ready) base.Close();
        else _ = SaveAndCloseAsync();
    }

    private async Task InitializeAsync()
    {
        try
        {
            var data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "Grancypher", "MemoWebView2", AppServices.ProfileName);
            var environment = await CoreWebView2Environment.CreateWithOptionsAsync(null, data, new CoreWebView2EnvironmentOptions());
            if (_closed) return;
            await _view.EnsureCoreWebView2Async(environment);
            if (_closed) return;
            var core = _view.CoreWebView2;
            core.Settings.AreDevToolsEnabled = false;
            core.Settings.AreBrowserAcceleratorKeysEnabled = false;
            core.Settings.IsStatusBarEnabled = false;
            core.Settings.IsBuiltInErrorPageEnabled = false;
            core.SetVirtualHostNameToFolderMapping("memo.grancypher.local", Path.Combine(AppContext.BaseDirectory, "Assets", "Memo"), CoreWebView2HostResourceAccessKind.DenyCors);
            core.NavigationStarting += (_, e) => { if (e.Uri != Origin + "/index.html") e.Cancel = true; };
            core.NewWindowRequested += (_, e) => { e.Handled = true; };
            core.PermissionRequested += (_, e) => e.State = CoreWebView2PermissionState.Deny;
            core.WebMessageReceived += (sender, e) =>
            {
                if (_closed || _closing || e.Source != Origin + "/index.html") return;
                _messages.Enqueue(e.WebMessageAsJson);
                if (!_draining) _ = DrainAsync();
            };
            core.Navigate(Origin + "/index.html");
        }
        catch (Exception ex)
        {
            if (!_closed)
            {
                _root.Children.Clear();
                _root.Children.Add(new TextBlock { Text = "备忘录无法打开：" + ex.Message, TextWrapping = TextWrapping.Wrap,
                    Margin = new Thickness(24) });
            }
        }
    }

    private async Task DrainAsync()
    {
        _draining = true;
        try
        {
            while (_messages.TryDequeue(out var json) && !_closed)
            {
                try { using var document = JsonDocument.Parse(json); await HandleAsync(document.RootElement); }
                catch (Exception ex) { Send(new { type = "error", message = ex.Message }); }
            }
        }
        finally { _draining = false; }
    }

    private async Task HandleAsync(JsonElement message)
    {
        var action = message.GetProperty("action").GetString();
        string Id() => message.GetProperty("id").GetString() ?? throw new InvalidDataException("笔记不存在。");
        switch (action)
        {
            case "ready":
                _ready = true; RefreshAppearance();
                _selectedId = _memos.Notes.FirstOrDefault(note => !note.IsArchived)?.Id;
                SendState(); break;
            case "render":
                Send(new { type = "render", id = Id(), revision = message.GetProperty("revision").GetInt32(),
                    html = MemoService.Render(message.GetProperty("content").GetString() ?? "") }); break;
            case "new":
                _selectedId = (await _memos.CreateAsync()).Id; SendState(); break;
            case "select": _selectedId = Id(); SendState(); break;
            case "save":
                await _memos.SaveAsync(Id(), message.GetProperty("title").GetString() ?? "",
                    message.GetProperty("content").GetString() ?? "");
                Send(new { type = "saved", id = Id(), revision = message.GetProperty("revision").GetInt32(), notes = _memos.Notes }); break;
            case "archive":
                var archived = _memos.Notes.Single(note => note.Id == Id()).IsArchived;
                await _memos.SetArchivedAsync(Id(), !archived); SendState(); break;
            case "lock":
                var locked = _memos.Notes.Single(note => note.Id == Id()).IsLocked;
                await _memos.SetLockedAsync(Id(), !locked); SendState(); break;
            case "delete":
                await _memos.DeleteAsync(Id());
                _selectedId = _memos.Notes.FirstOrDefault(note => !note.IsArchived)?.Id;
                SendState(); break;
            case "import":
                var open = new FileOpenPicker(AppWindow.Id);
                open.FileTypeFilter.Add(".md"); open.FileTypeFilter.Add(".txt");
                var file = await open.PickSingleFileAsync();
                if (file is not null) { _selectedId = (await _memos.ImportAsync(file.Path)).Id; SendState(); }
                break;
            case "export":
                var note = _memos.Notes.Single(note => note.Id == Id());
                var invalid = Path.GetInvalidFileNameChars();
                var save = new FileSavePicker(AppWindow.Id) { SuggestedFileName = string.Concat(note.Title.Select(c => invalid.Contains(c) ? '_' : c)), DefaultFileExtension = ".md" };
                save.FileTypeChoices.Add("Markdown", [".md"]); save.FileTypeChoices.Add("TXT", [".txt"]);
                var target = await save.PickSaveFileAsync();
                if (target is not null) await _memos.ExportAsync(Id(), target.Path);
                break;
            case "list":
                AppServices.Settings.Current.MemoListVisible = message.GetProperty("visible").GetBoolean();
                await AppServices.Settings.SaveAsync(); break;
            case "minimal":
                AppServices.Settings.Current.MemoMinimalMode = message.GetProperty("enabled").GetBoolean();
                _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: !AppServices.Settings.Current.MemoMinimalMode);
                await AppServices.Settings.SaveAsync(); break;
            case "openLink":
                if (Uri.TryCreate(message.GetProperty("url").GetString(), UriKind.Absolute, out var uri) && uri.Scheme is "http" or "https")
                    await Windows.System.Launcher.LaunchUriAsync(uri);
                break;
        }
    }

    private void SendState()
    {
        var note = _memos.Notes.FirstOrDefault(note => note.Id == _selectedId);
        Send(new { type = "state", id = note?.Id, notes = _memos.Notes,
            html = note is null ? "" : MemoService.Render(note.Content) });
    }
    private void Send(object message)
    { if (_ready && !_closed) _view.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(message)); }

    private void OnClosing(AppWindow sender, AppWindowClosingEventArgs args)
    {
        if (_allowClose || !_ready) return;
        args.Cancel = true;
        _ = SaveAndCloseAsync();
    }

    private async Task SaveAndCloseAsync()
    {
        if (_closing) return;
        _closing = true;
        try
        {
            await FlushAsync();
            _allowClose = true; base.Close();
        }
        catch (Exception ex) { _closing = false; Send(new { type = "error", message = "关闭前保存失败：" + ex.Message }); }
    }

    public async Task FlushAsync()
    {
        await _flushGate.WaitAsync();
        try { await FlushCoreAsync(); }
        finally { _flushGate.Release(); }
    }

    private async Task FlushCoreAsync()
    {
        if (!_ready || _closed) return;
        await _view.CoreWebView2.ExecuteScriptAsync("window.memo.prepareFlush()");
        // Existing queued saves must finish before the latest snapshot is committed.
        while (_draining) await Task.Delay(20);
        // Capture the current text directly; a pending debounce must not lose the last keystrokes.
        var raw = await _view.CoreWebView2.ExecuteScriptAsync("JSON.stringify(window.memo.snapshot())");
        using var snapshot = JsonDocument.Parse(JsonSerializer.Deserialize<string>(raw)!);
        var value = snapshot.RootElement;
        if (value.GetProperty("dirty").GetBoolean() && value.TryGetProperty("id", out var id) && id.ValueKind == JsonValueKind.String)
        {
            var note = _memos.Notes.FirstOrDefault(note => note.Id == id.GetString());
            if (note is { IsLocked: false, IsArchived: false })
                await _memos.SaveAsync(note.Id, value.GetProperty("title").GetString() ?? "", value.GetProperty("content").GetString() ?? "");
        }
    }
}
