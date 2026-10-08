using System.Globalization;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using GranblueBrowser.Models;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.UI;

namespace GranblueBrowser.Services;

// Rasterize once so Image and ImageIcon share the same layout in every bookmark surface.
internal static class BookmarkTextIcon
{
    private const int Resolution = 96;
    private static readonly Dictionary<(string Text, string Color, bool Dark), WriteableBitmap> Cache = [];

    internal static WriteableBitmap CreateBitmap(Bookmark bookmark)
    {
        var text = Bookmark.NormalizeIconText(bookmark.IconText);
        var dark = AppearanceService.ResolveTheme(AppServices.Settings.Current) == ElementTheme.Dark;
        var key = (text, bookmark.IconColor, dark);
        if (Cache.TryGetValue(key, out var cached)) return cached;
        var accent = ParseColor(bookmark.IconColor);
        var background = Blend(accent, dark ? .35 : .24, dark ? (33, 43, 57) : (255, 255, 255));
        var ink = Blend(accent, dark ? .58 : .54, dark ? (255, 255, 255) : (25, 41, 61));
        var border = Blend(accent, dark ? .80 : .68, dark ? (100, 126, 156) : (96, 130, 167));
        var mask = RenderMask(text);
        var pixels = new byte[mask.Length];
        var radius = Resolution * .23;
        var half = Resolution / 2d;
        for (var y = 0; y < Resolution; y++)
        for (var x = 0; x < Resolution; x++)
        {
            var qx = Math.Abs(x + .5 - half) - half + radius;
            var qy = Math.Abs(y + .5 - half) - half + radius;
            var distance = Math.Sqrt(Math.Pow(Math.Max(qx, 0), 2) + Math.Pow(Math.Max(qy, 0), 2)) + Math.Min(Math.Max(qx, qy), 0) - radius;
            var alpha = Math.Clamp(.5 - distance, 0, 1);
            // Keep a half-pixel border visible even when the 96px raster is reduced to 16px.
            var edge = Math.Clamp(3.5 + distance, 0, 1);
            var offset = (y * Resolution + x) * 4;
            var glyph = Math.Max(mask[offset], Math.Max(mask[offset + 1], mask[offset + 2])) / 255d;
            byte Channel(byte fill, byte outline, byte foreground) =>
                (byte)Math.Round(((fill * (1 - edge) + outline * edge) * (1 - glyph) + foreground * glyph) * alpha);
            pixels[offset] = Channel(background.B, border.B, ink.B);
            pixels[offset + 1] = Channel(background.G, border.G, ink.G);
            pixels[offset + 2] = Channel(background.R, border.R, ink.R);
            pixels[offset + 3] = (byte)Math.Round(255 * alpha);
        }
        var bitmap = new WriteableBitmap(Resolution, Resolution);
        using (var stream = bitmap.PixelBuffer.AsStream()) stream.Write(pixels);
        bitmap.Invalidate();
        if (Cache.Count >= 128) Cache.Clear();
        Cache[key] = bitmap;
        return bitmap;
    }

    internal static Color ParseColor(string? hex)
    {
        if (hex?.Length == 7 && hex[0] == '#' && uint.TryParse(hex.AsSpan(1), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out var rgb))
            return Color.FromArgb(255, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb);
        return Color.FromArgb(255, 136, 174, 224);
    }

    private static Color Blend(Color color, double strength, (int R, int G, int B) basis) => Color.FromArgb(255,
        (byte)Math.Round(color.R * strength + basis.R * (1 - strength)),
        (byte)Math.Round(color.G * strength + basis.G * (1 - strength)),
        (byte)Math.Round(color.B * strength + basis.B * (1 - strength)));

    private static byte[] RenderMask(string text)
    {
        var info = new BitmapInfo { Size = 40, Width = Resolution, Height = -Resolution, Planes = 1, BitCount = 32 };
        var dc = CreateCompatibleDC(0);
        var bitmap = CreateDIBSection(dc, ref info, 0, out var bits, 0, 0);
        if (dc == 0 || bitmap == 0 || bits == 0)
        {
            if (bitmap != 0) DeleteObject(bitmap);
            if (dc != 0) DeleteDC(dc);
            throw new InvalidOperationException("Could not create the bookmark text icon surface.");
        }
        var previousBitmap = SelectObject(dc, bitmap);
        var mask = new byte[Resolution * Resolution * 4];
        try
        {
            Marshal.Copy(mask, 0, bits, mask.Length);
            SetBkMode(dc, 1); // TRANSPARENT
            SetTextColor(dc, 0xFFFFFF);
            var count = StringInfo.ParseCombiningCharacters(text).Length;
            var fontSize = count switch { 1 => .65, 2 => .40, 3 => .38, _ => .39 };
            var font = CreateFont(-(int)Math.Round(Resolution * fontSize), 0, 0, 0, 600, 0, 0, 0, 1, 0, 0, 4, 0, "Microsoft YaHei");
            if (font == 0) throw new InvalidOperationException("Could not create the bookmark text icon font.");
            var previousFont = SelectObject(dc, font);
            try
            {
                if (count <= 2) DrawRow(text, 0, Resolution);
                else
                {
                    var starts = StringInfo.ParseCombiningCharacters(text);
                    var split = starts[count == 3 ? 1 : 2];
                    DrawRow(text[..split], Resolution * .08, Resolution * .52);
                    DrawRow(text[split..], Resolution * .48, Resolution * .92);
                }
                GdiFlush();
                Marshal.Copy(bits, mask, 0, mask.Length);
            }
            finally { SelectObject(dc, previousFont); DeleteObject(font); }
            void DrawRow(string row, double top, double bottom)
            {
                var rect = new NativeRect { Left = 0, Top = (int)Math.Round(top), Right = Resolution, Bottom = (int)Math.Round(bottom) };
                DrawText(dc, row, row.Length, ref rect, 0x0001 | 0x0004 | 0x0020 | 0x0800); // CENTER, VCENTER, SINGLELINE, NOPREFIX
            }
        }
        finally { SelectObject(dc, previousBitmap); DeleteObject(bitmap); DeleteDC(dc); }
        return mask;
    }

    [StructLayout(LayoutKind.Sequential)] private struct NativeRect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct BitmapInfo
    {
        public uint Size; public int Width, Height; public ushort Planes, BitCount;
        public uint Compression, ImageSize; public int XPelsPerMeter, YPelsPerMeter; public uint ColorsUsed, ColorsImportant;
    }
    [DllImport("gdi32.dll")] private static extern nint CreateCompatibleDC(nint dc);
    [DllImport("gdi32.dll")] private static extern nint CreateDIBSection(nint dc, ref BitmapInfo info, uint usage, out nint bits, nint section, uint offset);
    [DllImport("gdi32.dll")] private static extern nint SelectObject(nint dc, nint item);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(nint item);
    [DllImport("gdi32.dll")] private static extern bool DeleteDC(nint dc);
    [DllImport("gdi32.dll")] private static extern int SetBkMode(nint dc, int mode);
    [DllImport("gdi32.dll")] private static extern uint SetTextColor(nint dc, uint color);
    [DllImport("gdi32.dll")] private static extern bool GdiFlush();
    [DllImport("gdi32.dll", CharSet = CharSet.Unicode)] private static extern nint CreateFont(int height, int width, int escapement, int orientation, int weight, uint italic, uint underline, uint strikeout, uint charSet, uint outputPrecision, uint clipPrecision, uint quality, uint pitch, string face);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int DrawText(nint dc, string text, int length, ref NativeRect rect, uint format);
}
