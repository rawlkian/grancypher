using GranblueBrowser.Models;
using Markdig;

namespace GranblueBrowser.Services;

public sealed class MemoService(SettingsService settings)
{
    private readonly SemaphoreSlim _gate = new(1, 1);
    private static readonly MarkdownPipeline Pipeline = new MarkdownPipelineBuilder()
        .UsePipeTables().UseGridTables().UseTaskLists().UseEmphasisExtras().UseAutoLinks()
        .UseAutoIdentifiers().UseFootnotes().DisableHtml().Build();
    public static string Render(string content) => Markdown.ToHtml(content, Pipeline);
    public IReadOnlyList<MemoNote> Notes => settings.Current.Notes;

    public Task<MemoNote> CreateAsync(string title = "未命名笔记", string content = "") => ChangeAsync(() =>
    {
        var note = new MemoNote { Title = string.IsNullOrWhiteSpace(title) ? "未命名笔记" : title.Trim(), Content = content };
        settings.Current.Notes.Insert(0, note);
        return note;
    });

    public Task<MemoNote> SaveAsync(string id, string title, string content) => ChangeAsync(() =>
    {
        var note = Find(id);
        if (note.IsLocked || note.IsArchived) throw new InvalidOperationException("这篇笔记已锁定或存档，无法编辑。");
        note.Title = string.IsNullOrWhiteSpace(title) ? "未命名笔记" : title.Trim();
        note.Content = content;
        note.UpdatedAt = DateTimeOffset.UtcNow;
        return note;
    });

    public Task<MemoNote> SetArchivedAsync(string id, bool archived) => ChangeAsync(() =>
    { var note = Find(id); note.IsArchived = archived; return note; });
    public Task<MemoNote> SetLockedAsync(string id, bool locked) => ChangeAsync(() =>
    { var note = Find(id); note.IsLocked = locked; return note; });
    public Task<MemoNote> DeleteAsync(string id) => ChangeAsync(() =>
    { var note = Find(id); settings.Current.Notes.Remove(note); return note; });

    public async Task<MemoNote> ImportAsync(string path)
    {
        if (Path.GetExtension(path).ToLowerInvariant() is not (".md" or ".txt"))
            throw new InvalidDataException("请选择 Markdown 或 TXT 笔记。");
        return await CreateAsync(Path.GetFileNameWithoutExtension(path), await File.ReadAllTextAsync(path));
    }

    public Task ExportAsync(string id, string path) => File.WriteAllTextAsync(path, Find(id).Content,
        new System.Text.UTF8Encoding(false));
    private MemoNote Find(string id) => settings.Current.Notes.FirstOrDefault(note => note.Id == id)
        ?? throw new InvalidOperationException("笔记不存在。");

    private async Task<MemoNote> ChangeAsync(Func<MemoNote> change)
    {
        await _gate.WaitAsync();
        var current = settings.Current;
        var previous = current.Notes.Select(note => note with { }).ToList();
        try
        {
            var result = change();
            await settings.SaveAsync();
            return result;
        }
        catch { current.Notes = previous; throw; }
        finally { _gate.Release(); }
    }
}
