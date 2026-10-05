namespace GranblueBrowser.Services;

internal static class SplitViewSizing
{
    internal readonly record struct InitialFit(int WindowWidth, double PaneTotalDip);

    public static InitialFit? Measure(int windowWidth, double paneWidthDip, double contentWidthCss,
        double viewportWidthCss, double scale, double dividerWidthDip)
    {
        if (windowWidth <= 0 || !double.IsFinite(paneWidthDip) || paneWidthDip <= 0 ||
            !double.IsFinite(contentWidthCss) || contentWidthCss is < 160 or > 1200 ||
            !double.IsFinite(viewportWidthCss) || viewportWidthCss <= 0 ||
            !double.IsFinite(scale) || scale <= 0 ||
            !double.IsFinite(dividerWidthDip) || dividerWidthDip < 0) return null;

        // Use the live CSS viewport to convert to host DIPs. Mobile viewport rules
        // need not give window.innerWidth the same value as the native pane width.
        var contentDip = contentWidthCss * paneWidthDip / viewportWidthCss;
        var chromePixels = windowWidth - paneWidthDip * scale;
        var target = Math.Clamp(Math.Round(chromePixels + (contentDip * 2 + dividerWidthDip) * scale),
            Math.Ceiling(180 * scale), 4096);
        var totalDip = (target - chromePixels) / scale - dividerWidthDip;
        return totalDip > 0 ? new((int)target, totalDip) : null;
    }
}
