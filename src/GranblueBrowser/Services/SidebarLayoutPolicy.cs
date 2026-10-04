using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

internal static class SidebarLayoutPolicy
{
    public static readonly string[] NavigationIds = ["navigation:quick-access", "navigation:back", "navigation:reload", "navigation:home"];
    public static void Normalize(AppSettings settings)
    {
        var legacy = settings.BookmarksAboveTools
            ? new[] { SidebarSection.Bookmarks, SidebarSection.Tools, SidebarSection.Navigation }
            : new[] { SidebarSection.Tools, SidebarSection.Bookmarks, SidebarSection.Navigation };
        settings.SidebarSectionOrder = (settings.SidebarSectionOrder ?? []).Where(Enum.IsDefined)
            .Concat(legacy).Distinct().ToList();
        settings.NavigationOrder = (settings.NavigationOrder ?? []).Where(NavigationIds.Contains)
            .Concat(NavigationIds).Distinct().ToList();
        settings.SidebarSectionWeights = (settings.SidebarSectionWeights ?? []).Where(pair => Enum.IsDefined(pair.Key)).ToDictionary();
        foreach (var section in Enum.GetValues<SidebarSection>())
            if (!settings.SidebarSectionWeights.TryGetValue(section, out var weight) || !double.IsFinite(weight) || weight <= 0)
                settings.SidebarSectionWeights[section] = section switch
                {
                    SidebarSection.Bookmarks => settings.SidebarSectionRatio,
                    SidebarSection.Tools => 1 - settings.SidebarSectionRatio,
                    _ => .18
                };
        foreach (var section in Enum.GetValues<SidebarSection>())
            settings.SidebarSectionWeights[section] = Math.Clamp(settings.SidebarSectionWeights[section], .001, 100);
        var total = settings.SidebarSectionWeights.Values.Sum();
        foreach (var section in Enum.GetValues<SidebarSection>())
            settings.SidebarSectionWeights[section] /= total;
    }

    public static bool InsertAfter(bool isFirst, double y, double height) => !isFirst || y >= height / 2;
    public static double NavigationMinimum(int visibleCount, double scale) => visibleCount == 0 ? 0 : (25 * visibleCount + 7) * scale;
    public static double ClampDivider(double upper, double total, double upperMinimum, double lowerMinimum) =>
        Math.Clamp(upper, upperMinimum, Math.Max(upperMinimum, total - lowerMinimum));
}
