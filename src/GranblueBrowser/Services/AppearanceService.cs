using GranblueBrowser.Models;
using Microsoft.UI.Composition;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using System.Runtime.CompilerServices;
using Windows.UI;
using Windows.UI.ViewManagement;
using WinRT;

namespace GranblueBrowser.Services;

public static class AppearanceService
{
    private static readonly ConditionalWeakTable<Window, BackdropState> Backdrops = new();
    public static ElementTheme ResolveTheme(AppSettings settings)
    {
        if (settings.ColorMode == ColorMode.Light) return ElementTheme.Light;
        if (settings.ColorMode == ColorMode.Dark) return ElementTheme.Dark;
        var background = new UISettings().GetColorValue(UIColorType.Background);
        return background.R < 128 ? ElementTheme.Dark : ElementTheme.Light;
    }

    public static void Apply(AppSettings settings, params FrameworkElement[] roots)
    {
        var dark = ResolveTheme(settings) == ElementTheme.Dark;
        var accent = Parse(settings.AccentColor, Color.FromArgb(255, 136, 174, 224));
        var strength = Math.Clamp(settings.MaterialStrength, 0, 1);
        byte OverlayAlpha(byte materialAlpha) => (byte)Math.Round(255 - (255 - materialAlpha) * strength);
        var appAlpha = settings.SurfaceMode switch { SurfaceMode.Mica or SurfaceMode.MicaAlt => OverlayAlpha(0), SurfaceMode.Acrylic => OverlayAlpha(18), _ => (byte)255 };
        var chromeAlpha = settings.SurfaceMode switch { SurfaceMode.Mica or SurfaceMode.MicaAlt => OverlayAlpha(40), SurfaceMode.Acrylic => OverlayAlpha(75), _ => (byte)255 };
        var cardAlpha = settings.SurfaceMode switch { SurfaceMode.Mica or SurfaceMode.MicaAlt => OverlayAlpha(165), SurfaceMode.Acrylic => OverlayAlpha(145), _ => (byte)255 };
        Set("AppSurfaceBrush", dark ? Tint(Color.FromArgb(appAlpha, 24, 34, 45), accent, .04) : Tint(Color.FromArgb(appAlpha, 244, 249, 253), accent, .04));
        Set("TitleBarBrush", dark ? Tint(Color.FromArgb(chromeAlpha, 31, 48, 63), accent, .10) : Tint(Color.FromArgb(chromeAlpha, 239, 247, 250), accent, .16));
        Set("SidebarBrush", dark ? Tint(Color.FromArgb(chromeAlpha, 30, 45, 58), accent, .08) : Tint(Color.FromArgb(chromeAlpha, 246, 250, 252), accent, .12));
        Set("CardBrush", dark ? Color.FromArgb(cardAlpha, 38, 52, 66) : Color.FromArgb(cardAlpha, 255, 255, 255));
        Set("HairlineBrush", dark ? Color.FromArgb(255, 69, 89, 104) : Color.FromArgb(255, 200, 222, 235));
        Set("GranblueAccentBrush", accent);
        Set("PrimaryTextBrush", dark ? Color.FromArgb(255, 225, 238, 245) : Color.FromArgb(255, 36, 70, 91));
        Set("SecondaryTextBrush", dark ? Color.FromArgb(255, 161, 185, 200) : Color.FromArgb(255, 114, 145, 166));
        Set("ButtonHoverBrush", Blend(accent, dark ? (byte)60 : (byte)220, dark));
        Set("ButtonPressedBrush", Blend(accent, dark ? (byte)85 : (byte)190, dark));
        Set("ButtonSelectedBrush", Blend(accent, dark ? (byte)75 : (byte)205, dark));
        Set("ButtonSelectedHoverBrush", Blend(accent, dark ? (byte)100 : (byte)180, dark));
        Set("WindowControlBrush", dark ? Tint(Color.FromArgb(255, 48, 69, 83), accent, .17) : Tint(Color.FromArgb(255, 235, 245, 249), accent, .17));
        Set("WindowControlAltBrush", dark ? Tint(Color.FromArgb(255, 55, 78, 93), accent, .25) : Tint(Color.FromArgb(255, 226, 241, 247), accent, .25));
        Set("WindowControlCloseBrush", dark ? Tint(Color.FromArgb(255, 64, 88, 103), accent, .33) : Tint(Color.FromArgb(255, 218, 236, 244), accent, .33));
        foreach (var root in roots) root.RequestedTheme = dark ? ElementTheme.Dark : ElementTheme.Light;
    }

    public static void ApplyBackdrop(Window window, AppSettings settings)
    {
        var state = Backdrops.GetValue(window, static owner => new BackdropState(owner));
        state.Apply(settings);
    }

    internal static BackdropDiagnostic ReadBackdropDiagnostic(Window window) => Backdrops.TryGetValue(window, out var state)
        ? state.Diagnostic : new(false, false, false);

    private sealed class BackdropState
    {
        private readonly Window _window;
        private SurfaceMode? _mode;
        private DesktopAcrylicController? _acrylic;
        private MicaController? _mica;
        private SystemBackdropConfiguration? _configuration;
        private bool _hasFocus;
        private bool _keepWhenInactive;
        public BackdropDiagnostic Diagnostic => new(_configuration is not null, _hasFocus, _configuration?.IsInputActive ?? false);

        public BackdropState(Window window)
        {
            _window = window;
            window.Activated += OnActivated;
            window.Closed += OnClosed;
        }

        public void Apply(AppSettings settings)
        {
            _keepWhenInactive = settings.KeepBackdropWhenInactive;
            if (_mode != settings.SurfaceMode)
            {
                _acrylic?.Dispose();
                _acrylic = null;
                _mica?.Dispose();
                _mica = null;
                _configuration = null;
                _window.SystemBackdrop = null;
                _mode = settings.SurfaceMode;
                if (_mode is SurfaceMode.Mica or SurfaceMode.MicaAlt && MicaController.IsSupported())
                {
                    _window.DispatcherQueue.EnsureSystemDispatcherQueue();
                    _configuration = new SystemBackdropConfiguration();
                    _mica = new MicaController
                    {
                        Kind = _mode == SurfaceMode.MicaAlt ? MicaKind.BaseAlt : MicaKind.Base
                    };
                    _mica.AddSystemBackdropTarget(_window.As<ICompositionSupportsSystemBackdrop>());
                    _mica.SetSystemBackdropConfiguration(_configuration);
                }
                else if (_mode == SurfaceMode.Acrylic && DesktopAcrylicController.IsSupported())
                {
                    _window.DispatcherQueue.EnsureSystemDispatcherQueue();
                    _configuration = new SystemBackdropConfiguration();
                    _acrylic = new DesktopAcrylicController();
                    _acrylic.AddSystemBackdropTarget(_window.As<ICompositionSupportsSystemBackdrop>());
                    _acrylic.SetSystemBackdropConfiguration(_configuration);
                }
                else
                {
                    _window.SystemBackdrop = _mode switch
                    {
                        SurfaceMode.Mica => new MicaBackdrop(),
                        SurfaceMode.MicaAlt => new MicaBackdrop { Kind = MicaKind.BaseAlt },
                        SurfaceMode.Acrylic => new DesktopAcrylicBackdrop(),
                        _ => null
                    };
                }
            }

            if (_configuration is null) return;
            var dark = ResolveTheme(settings) == ElementTheme.Dark;
            _configuration.Theme = dark ? SystemBackdropTheme.Dark : SystemBackdropTheme.Light;
            // An owned floating toolbar should retain the same material as its browser even
            // when the browser itself has focus.
            _configuration.IsInputActive = BackdropActivationPolicy.IsInputActive(_hasFocus,
                _keepWhenInactive, _window is FloatingBookmarkWindow);
            if (_acrylic is null) return;
            var strength = Math.Clamp(settings.MaterialStrength, 0, 1);
            _acrylic.TintColor = dark ? Color.FromArgb(255, 24, 34, 45) : Color.FromArgb(255, 244, 249, 253);
            _acrylic.FallbackColor = dark ? Color.FromArgb(255, 24, 34, 45) : Color.FromArgb(255, 244, 249, 253);
            _acrylic.TintOpacity = (float)(0.72 * (1 - strength));
            _acrylic.LuminosityOpacity = (float)(0.55 * (1 - strength));
        }

        private void OnActivated(object sender, WindowActivatedEventArgs args)
        {
            _hasFocus = args.WindowActivationState != WindowActivationState.Deactivated;
            if (_configuration is not null)
                _configuration.IsInputActive = BackdropActivationPolicy.IsInputActive(_hasFocus,
                    _keepWhenInactive, _window is FloatingBookmarkWindow);
        }

        private void OnClosed(object sender, WindowEventArgs args)
        {
            _acrylic?.Dispose();
            _acrylic = null;
            _mica?.Dispose();
            _mica = null;
            _configuration = null;
            _window.Activated -= OnActivated;
            _window.Closed -= OnClosed;
            Backdrops.Remove(_window);
        }
    }

    private static Color Parse(string? text, Color fallback)
    {
        if (text is not { Length: 7 } || text[0] != '#') return fallback;
        try { return Color.FromArgb(255, Convert.ToByte(text.Substring(1, 2), 16), Convert.ToByte(text.Substring(3, 2), 16), Convert.ToByte(text.Substring(5, 2), 16)); }
        catch (FormatException) { return fallback; }
    }

    private static Color Blend(Color accent, byte baseValue, bool dark)
    {
        var amount = dark ? .25 : .18;
        return Color.FromArgb(255,
            (byte)(baseValue * (1 - amount) + accent.R * amount),
            (byte)(baseValue * (1 - amount) + accent.G * amount),
            (byte)(baseValue * (1 - amount) + accent.B * amount));
    }

    private static Color Tint(Color foundation, Color accent, double amount) => Color.FromArgb(
        foundation.A,
        (byte)(foundation.R * (1 - amount) + accent.R * amount),
        (byte)(foundation.G * (1 - amount) + accent.G * amount),
        (byte)(foundation.B * (1 - amount) + accent.B * amount));

    private static void Set(string key, Color color)
    {
        if (Application.Current.Resources[key] is SolidColorBrush brush) brush.Color = color;
    }
}

internal sealed record BackdropDiagnostic(bool Supported, bool HasFocus, bool IsInputActive);
