namespace GranblueBrowser.Services;

internal static class BackdropActivationPolicy
{
    public static bool IsInputActive(bool hasFocus, bool keepWhenInactive, bool ownedToolbar) =>
        hasFocus || keepWhenInactive || ownedToolbar;
}
