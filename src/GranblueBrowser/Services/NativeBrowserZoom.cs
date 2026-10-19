namespace GranblueBrowser.Services;

// Native zoom is the standard path; normal EXE launches need no trial override.
internal static class NativeBrowserZoom
{
    internal static bool IsEnabled => true;
}
