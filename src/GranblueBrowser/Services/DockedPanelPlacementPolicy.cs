using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

internal static class DockedPanelPlacementPolicy
{
    // Locked-side docking must keep the owner's edge, even outside the monitor.
    public static int ConstrainX(int x, int width, int workLeft, int workWidth, bool autoFlip) =>
        autoFlip ? Math.Clamp(x, workLeft, Math.Max(workLeft, workLeft + workWidth - width)) : x;

    public static TarouDockMode ChooseSide(TarouDockMode preferred, bool leftFits, bool rightFits,
        int leftSpace, int rightSpace, bool autoFlip)
    {
        if (!autoFlip || preferred == TarouDockMode.Left && leftFits || preferred == TarouDockMode.Right && rightFits) return preferred;
        if (leftFits) return TarouDockMode.Left;
        if (rightFits) return TarouDockMode.Right;
        return leftSpace >= rightSpace ? TarouDockMode.Left : TarouDockMode.Right;
    }
    public static int ChoosePopupX(int preferred, int alternate, int width, int workLeft, int workWidth, bool autoFlip)
    {
        bool Fits(int x) => x >= workLeft && (long)x + width <= (long)workLeft + workWidth;
        long Visible(int x) => Math.Max(0L, Math.Min((long)x + width, (long)workLeft + workWidth) - Math.Max(x, workLeft));
        return !autoFlip || Fits(preferred) || !Fits(alternate) && Visible(preferred) >= Visible(alternate) ? preferred : alternate;
    }
}
