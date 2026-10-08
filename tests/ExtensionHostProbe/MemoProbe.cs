using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Windowing;
using Microsoft.Web.WebView2.Core;
using Windows.Graphics;
using Windows.Storage;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunMemoProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false }));
        await AppServices.InitializeAsync();
        var settings = AppServices.Settings;
        settings.Current.Notes = [];
        var memos = new MemoService(settings);
        void Check(bool condition, string text) { if (!condition) throw new Exception(text); Console.WriteLine("PASS: " + text); }
        const string markdown = "# 骑空士手记\n\n> 冒险不必匆忙，每一页都值得记下来。\n\n## 今天的计划\n\n- [x] 完成每日任务\n- [ ] 整理素材与队伍\n\n## 素材记录\n\n| 素材 | 数量 |\n| --- | ---: |\n| 星晶碎片 | 120 |\n| 宝珠 | 36 |\n\n### 小小的灵感\n\n**记住今天的收获**，也留一点时间给明天。\n\n```javascript\nconst adventure = \"keep going\";\n```\n\n---\n\n1. 保存这个想法\n2. 继续新的旅程\n";
        var note = await memos.CreateAsync("骑空士手记", markdown);
        var html = MemoService.Render(markdown);
        Check(new[] { "<h1", "<blockquote", "<table", "<pre", "type=\"checkbox\"", "<ol", "<hr", "<strong" }.All(html.Contains), "Markdown renders headings, quotes, tables, code, tasks, lists, rules and bold text");
        Check(!MemoService.Render("<script>alert(1)</script>").Contains("<script>"), "raw HTML in imported notes cannot execute scripts");
        var mdPath = Path.Combine(AppServices.ConfigurationDirectory, "import.md");
        var txtPath = Path.Combine(AppServices.ConfigurationDirectory, "import.txt");
        await File.WriteAllTextAsync(mdPath, "# 导入 Markdown\n中文内容");
        await File.WriteAllTextAsync(txtPath, "导入的纯文本\n第二行");
        var md = await memos.ImportAsync(mdPath); var txt = await memos.ImportAsync(txtPath);
        Check(md.Content.StartsWith("# 导入") && txt.Content.Contains("第二行"), "Markdown and TXT imports preserve their content");
        var export = Path.Combine(AppServices.ConfigurationDirectory, "export.md");
        await memos.ExportAsync(note.Id, export);
        Check(await File.ReadAllTextAsync(export) == markdown, "export preserves the full Markdown source");
        await memos.SetLockedAsync(note.Id, true);
        try { await memos.SaveAsync(note.Id, "changed", "changed"); throw new Exception("Locked note accepted changes"); }
        catch (InvalidOperationException) { Check(memos.Notes.Single(n => n.Id == note.Id).Content == markdown, "locked notes reject content edits"); }
        await memos.SetArchivedAsync(note.Id, true);
        var backup = Path.Combine(AppServices.ConfigurationDirectory, "memo-backup.json");
        settings.Current.MemoListVisible = false;
        await settings.ExportSettingsAsync(backup);
        await memos.DeleteAsync(note.Id);
        await settings.ImportSettingsAsync(backup);
        note = memos.Notes.Single(n => n.Id == note.Id);
        Check(note.IsLocked && note.IsArchived && note.Content == markdown && !settings.Current.MemoListVisible, "profile backup restores notes, archive/lock states and list visibility");
        var legacy = System.Text.Json.Nodes.JsonNode.Parse(await File.ReadAllTextAsync(backup))!.AsObject();
        legacy.Remove("Notes");
        var legacyPath = Path.Combine(AppServices.ConfigurationDirectory, "legacy-backup.json");
        await File.WriteAllTextAsync(legacyPath, legacy.ToJsonString());
        await settings.ImportSettingsAsync(legacyPath);
        Check(memos.Notes.Any(n => n.Id == note.Id), "restoring a legacy profile backup preserves existing notes");
        await memos.SetLockedAsync(note.Id, false); await memos.SetArchivedAsync(note.Id, false);
        await memos.DeleteAsync(md.Id); await memos.DeleteAsync(txt.Id);
        settings.Current.MemoListVisible = true;
        await settings.SaveAsync();
        var failureRoot = Path.Combine(AppServices.ConfigurationDirectory, "failure");
        Directory.CreateDirectory(Path.Combine(failureRoot, "settings.json"));
        var failure = new MemoService(new SettingsService(failureRoot));
        try { await failure.CreateAsync("must not persist"); throw new Exception("Expected save failure"); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        { Check(failure.Notes.Count == 0, "failed saves roll back note changes in memory"); }

        _window = new MainWindow(); _window.Activate();
        typeof(MainWindow).GetMethod("OpenMemo", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, []);
        var window = Field<MemoWindow>(_window, "_memoWindow");
        var view = Field<WebView2>(window, "_view");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null && Field<bool>(window, "_ready")));
        var core = view.CoreWebView2;
        async Task<bool> ScriptCheck(string script) => await core.ExecuteScriptAsync(script) == "true";
        await Until(async () => await ScriptCheck("document.getElementById('preview').querySelector('table') !== null"));
        Check(await ScriptCheck("document.querySelector('.document-bar').getBoundingClientRect().top < document.getElementById('editor').getBoundingClientRect().top"), "formatting toolbar is above the note content");
        async Task Screenshot(string name)
        {
            await Task.Delay(250);
            var file = await StorageFile.GetFileFromPathAsync(Path.Combine(AppServices.ConfigurationDirectory, name));
            using var stream = await file.OpenAsync(FileAccessMode.ReadWrite);
            await core.CapturePreviewAsync(CoreWebView2CapturePreviewImageFormat.Png, stream);
            Console.WriteLine("IMAGE: " + file.Path);
        }
        foreach (var name in new[] { "memo-light.png", "memo-dark.png", "memo-compact.png", "memo-list-hidden.png", "memo-minimal.png" })
            File.WriteAllBytes(Path.Combine(AppServices.ConfigurationDirectory, name), []);
        await Screenshot("memo-light.png");
        await core.ExecuteScriptAsync("document.getElementById('minimal').click()");
        await Until(() => Task.FromResult(settings.Current.MemoMinimalMode));
        Check(await ScriptCheck("[...document.querySelectorAll('.app-header,aside,.document-bar,.document-heading,.view-switch,.status-bar')].every(e=>getComputedStyle(e).display==='none') && document.getElementById('preview').getBoundingClientRect().height>0"),
            "minimal mode hides all application controls and retains only note content");
        await Screenshot("memo-minimal.png");
        await core.ExecuteScriptAsync("document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}))");
        await Until(() => Task.FromResult(!settings.Current.MemoMinimalMode));
        Check(await ScriptCheck("!document.body.classList.contains('minimal') && document.getElementById('title').value==='骑空士手记'"), "Escape restores compact controls without losing the note");
        settings.Current.ColorMode = ColorMode.Dark; window.RefreshAppearance();
        await Until(async () => await ScriptCheck("document.documentElement.dataset.mdColorScheme === 'slate'"));
        await Screenshot("memo-dark.png");
        settings.Current.ColorMode = ColorMode.Light; window.RefreshAppearance();
        await core.ExecuteScriptAsync("document.getElementById('toggle-list').click()");
        await Until(() => Task.FromResult(!settings.Current.MemoListVisible));
        await Screenshot("memo-list-hidden.png");
        Check(await ScriptCheck("document.getElementById('note-list').getBoundingClientRect().width === 0"), "note list can be hidden without hiding the document");
        await core.ExecuteScriptAsync("document.getElementById('toggle-list').click()");
        await Until(() => Task.FromResult(settings.Current.MemoListVisible));
        window.AppWindow.Resize(new SizeInt32(900, 720)); await Task.Delay(300);
        await Screenshot("memo-compact.png");
        Check(await ScriptCheck("document.documentElement.scrollWidth <= innerWidth"), "compact note window has no horizontal overflow");
        await core.ExecuteScriptAsync("document.getElementById('editor').value='# 实时更新';document.getElementById('editor').dispatchEvent(new Event('input'))");
        await Until(async () => await ScriptCheck("document.querySelector('#preview h1')?.textContent === '实时更新'"));
        await Until(() => Task.FromResult(memos.Notes.Single(n => n.Id == note.Id).Content == "# 实时更新"));
        Check(true, "typing updates the Markdown preview and autosaves without a render button");
        await core.ExecuteScriptAsync("document.getElementById('editor').value='选中文字';document.getElementById('editor').setSelectionRange(0,4);document.querySelector('[data-format=bold]').click()");
        await Until(async () => await ScriptCheck("document.querySelector('#preview strong')?.textContent === '选中文字'"));
        Check(true, "formatting toolbar wraps the current selection and immediately renders it");
        await core.ExecuteScriptAsync("document.getElementById('lock').click()");
        await Until(async () => await ScriptCheck("document.getElementById('editor').disabled && document.getElementById('heading').disabled && document.getElementById('lock').textContent==='解锁' && !document.getElementById('lock').disabled"));
        Check(memos.Notes.Single(n => n.Id == note.Id).IsLocked, "locking disables editing and formatting in the actual window");
        await core.ExecuteScriptAsync("document.getElementById('lock').click()");
        await Until(async () => await ScriptCheck("!document.getElementById('editor').disabled"));
        await core.ExecuteScriptAsync("document.getElementById('archive').click()");
        await Until(() => Task.FromResult(memos.Notes.Single(n => n.Id == note.Id).IsArchived));
        await Until(async () => await ScriptCheck("document.getElementById('editor').disabled && document.getElementById('archive').textContent==='恢复笔记' && !document.getElementById('archive').disabled"));
        await core.ExecuteScriptAsync("document.getElementById('archive').click()");
        await Until(() => Task.FromResult(!memos.Notes.Single(n => n.Id == note.Id).IsArchived));
        await Until(async () => await ScriptCheck("!document.getElementById('editor').disabled && !document.getElementById('new').disabled"));
        Check(true, "archived notes remain readable and can be restored");
        settings.Current.WindowAlwaysOnTop = true;
        settings.Current.MemoFollowAlwaysOnTop = true; window.SetAlwaysOnTop(true);
        Check(((OverlappedPresenter)window.AppWindow.Presenter).IsAlwaysOnTop, "notes can follow browser pinning");
        settings.Current.MemoFollowAlwaysOnTop = false; window.SetAlwaysOnTop(true);
        Check(!((OverlappedPresenter)window.AppWindow.Presenter).IsAlwaysOnTop && BookmarkWindowOrder.GetOwner(WinRT.Interop.WindowNative.GetWindowHandle(window)) == 0,
            "opting out also removes inherited owner pinning");
        await core.ExecuteScriptAsync("document.getElementById('new').click()");
        await Until(() => Task.FromResult(memos.Notes.Count == 2));
        await Until(async () => await ScriptCheck("document.getElementById('title').value==='未命名笔记'"));
        await core.ExecuteScriptAsync("document.getElementById('delete').click();document.getElementById('confirm-delete').click()");
        await Until(() => Task.FromResult(memos.Notes.Count == 1));
        Check(true, "new and confirmed delete actions work from the note toolbar");
        await Until(async () => await ScriptCheck($"window.memo.snapshot().id === {JsonSerializer.Serialize(note.Id)}"));
        await Until(async () => await ScriptCheck("!document.getElementById('editor').disabled"));
        await core.ExecuteScriptAsync("document.getElementById('editor').value='关闭前最后的输入';document.getElementById('editor').dispatchEvent(new Event('input'))");
        window.Close();
        await Until(() => Task.FromResult(Field<bool>(window, "_closed")));
        var loaded = new SettingsService(AppServices.ConfigurationDirectory); await loaded.LoadAsync();
        Check(loaded.Current.Notes.Single().Content == "关闭前最后的输入", "closing saves the final keystrokes before the autosave debounce fires");
        _window.Close(); Exit();
    }
}
