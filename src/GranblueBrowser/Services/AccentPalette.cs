using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

internal static class AccentPalette
{
    internal static readonly (string Name, string Hex)[] Presets =
    [
        ("珊瑚红", "#E58E9C"), ("蜜桃橙", "#E8AD7C"), ("柠檬黄", "#D8C66A"),
        ("薄荷绿", "#8DBE9B"), ("晴海青", "#7FBFC4"), ("晴空蓝", AppSettings.DefaultAccentColor),
        ("薰衣草紫", "#B29BD6")
    ];
}
