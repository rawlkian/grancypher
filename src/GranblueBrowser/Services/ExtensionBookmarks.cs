using System.Text.Json;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

// Read the host's account data on each request, never Chromium's separate bookmark store.
internal static class ExtensionBookmarks
{
    public static bool HasPermission(BrowserExtensionEntry entry) =>
        entry.Permissions.Contains("bookmarks") ||
        (entry.OptionalPermissions.Contains("bookmarks") && entry.GrantedOptionalPermissions.Contains("bookmarks"));

    public static JsonObject Reply(BrowserExtensionEntry entry, IReadOnlyList<Bookmark> bookmarks, JsonElement request)
    {
        var reply = new JsonObject { ["type"] = "grancypher:bookmarks", ["requestId"] = request.GetProperty("requestId").GetString() };
        try
        {
            if (!ExtensionService.IsEffective(entry) || !HasPermission(entry))
                throw new InvalidOperationException("The bookmarks permission is not granted.");
            reply["value"] = Read(bookmarks, request.GetProperty("method").GetString()!, request.GetProperty("args"));
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or KeyNotFoundException or IndexOutOfRangeException)
        {
            reply["error"] = ex.Message;
        }
        return reply;
    }

    internal static JsonArray Read(IReadOnlyList<Bookmark> bookmarks, string method, JsonElement args)
    {
        var root = new JsonObject { ["id"] = "0", ["title"] = "", ["syncing"] = false, ["children"] = new JsonArray() };
        var bar = new JsonObject { ["id"] = "1", ["parentId"] = "0", ["index"] = 0, ["title"] = "Grancypher", ["folderType"] = "bookmarks-bar", ["syncing"] = false, ["children"] = new JsonArray() };
        var other = new JsonObject { ["id"] = "2", ["parentId"] = "0", ["index"] = 1, ["title"] = "Other bookmarks", ["folderType"] = "other", ["syncing"] = false, ["children"] = new JsonArray() };
        root["children"]!.AsArray().Add(bar);
        root["children"]!.AsArray().Add(other);
        var nodes = new Dictionary<string, JsonObject> { ["0"] = root, ["1"] = bar, ["2"] = other };
        var parents = bookmarks.ToDictionary(x => x.Id, x => x.ParentId);
        foreach (var bookmark in bookmarks)
        {
            var node = new JsonObject { ["id"] = bookmark.Id, ["title"] = bookmark.Title, ["syncing"] = false };
            if (bookmark.IsFolder) node["children"] = new JsonArray();
            else node["url"] = bookmark.Url;
            nodes.Add(bookmark.Id, node);
        }
        foreach (var bookmark in bookmarks)
        {
            var node = nodes[bookmark.Id];
            var parent = bookmark.ParentId is { } id && nodes.TryGetValue(id, out var candidate) && candidate.ContainsKey("children") ? candidate : bar;
            // A malformed imported parent cycle must not make the bridge recursive.
            var seen = new HashSet<string> { bookmark.Id };
            var cursor = bookmark.ParentId;
            while (cursor is not null)
            {
                if (!seen.Add(cursor)) { parent = bar; break; }
                cursor = parents.GetValueOrDefault(cursor);
            }
            node["parentId"] = parent["id"]!.GetValue<string>();
            node["index"] = parent["children"]!.AsArray().Count;
            parent["children"]!.AsArray().Add(node);
        }
        JsonObject Find(string id) => nodes.TryGetValue(id, out var node) ? node : throw new ArgumentException("Can't find bookmark for id.");
        string Id(JsonElement value) => value.ValueKind == JsonValueKind.String ? value.GetString()! : throw new ArgumentException("Bookmark id must be a string.");
        JsonNode Flat(JsonNode node) { var copy = node.DeepClone().AsObject(); copy.Remove("children"); return copy; }
        JsonArray FlatList(IEnumerable<JsonNode> values) => new(values.Select(Flat).ToArray());
        if (args.ValueKind != JsonValueKind.Array) throw new ArgumentException("Invalid bookmark arguments.");
        switch (method)
        {
            case "getTree":
                if (args.GetArrayLength() != 0) throw new ArgumentException("getTree takes no arguments.");
                return new JsonArray(root.DeepClone());
            case "getSubTree":
                return new JsonArray(Find(Id(args[0])).DeepClone());
            case "getChildren":
                return FlatList(Find(Id(args[0]))["children"]?.AsArray().Select(x => x!) ?? []);
            case "get":
                var ids = args[0].ValueKind == JsonValueKind.Array ? args[0].EnumerateArray().Select(Id).ToArray() : [Id(args[0])];
                return FlatList(ids.Select(id => Find(id)));
            case "search":
                var query = args[0];
                string? words = null, title = null, url = null;
                if (query.ValueKind == JsonValueKind.String) words = query.GetString();
                else if (query.ValueKind == JsonValueKind.Object)
                {
                    foreach (var property in query.EnumerateObject())
                    {
                        if (property.Value.ValueKind != JsonValueKind.String) throw new ArgumentException("Search fields must be strings.");
                        switch (property.Name)
                        {
                            case "query": words = property.Value.GetString(); break;
                            case "title": title = property.Value.GetString(); break;
                            case "url": url = property.Value.GetString(); break;
                            default: throw new ArgumentException("Invalid search field.");
                        }
                    }
                }
                else throw new ArgumentException("Invalid bookmark search query.");
                var terms = (words ?? "").Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
                return FlatList(bookmarks.Where(b =>
                    (title is null || b.Title == title) && (url is null || !b.IsFolder && b.Url == url) &&
                    terms.All(term => b.Title.Contains(term, StringComparison.OrdinalIgnoreCase) || !b.IsFolder && b.Url.Contains(term, StringComparison.OrdinalIgnoreCase)))
                    .Select(b => nodes[b.Id]));
            default:
                throw new InvalidOperationException(method == "getRecent"
                    ? "Grancypher does not store bookmark creation times; getRecent is not supported."
                    : "Grancypher currently supports read-only bookmark access.");
        }
    }
}
