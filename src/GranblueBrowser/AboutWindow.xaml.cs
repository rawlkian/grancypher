using GranblueBrowser.Interop;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Input;
using Windows.Graphics;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed partial class AboutWindow : Window
{
    private readonly OverlappedPresenter? _presenter;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private PointInt32 _dragStartWindow;

    public AboutWindow(AppWindow owner)
    {
        InitializeComponent();
        Title = "Grancypher · 关于";
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: false);
        if (_presenter is not null)
        {
            _presenter.IsResizable = false;
            _presenter.IsMaximizable = false;
        }

        var area = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Primary).WorkArea;
        var scale = WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this));
        var width = Math.Min((int)Math.Ceiling(480 * scale), area.Width);
        var height = Math.Min((int)Math.Ceiling(390 * scale), area.Height);
        AppWindow.Resize(new SizeInt32(width, height));
        AppWindow.Move(new PointInt32(
            Math.Clamp(owner.Position.X + (owner.Size.Width - width) / 2, area.X, area.X + area.Width - width),
            Math.Clamp(owner.Position.Y + (owner.Size.Height - height) / 2, area.Y, area.Y + area.Height - height)));

        var version = typeof(App).Assembly.GetName().Version;
        VersionText.Text = $"版本 {version?.ToString(3) ?? "0.1.0"} · Windows x64";
        RefreshAppearance();
    }

    public void RefreshAppearance()
    {
        var settings = AppServices.Settings.Current;
        Title = LocalizationService.Translate("Grancypher · 关于", settings.Language);
        AppearanceService.Apply(settings, RootGrid);
        LocalizationService.Apply(RootGrid, settings.Language);
        AppearanceService.ApplyBackdrop(this, settings);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), settings.WindowOpacity);
    }

    public void SetAlwaysOnTop(bool enabled)
    {
        if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
    }

    private void CloseButton_OnClick(object sender, RoutedEventArgs e) => Close();

    private void TitleDragRegion_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (_presenter?.State != OverlappedPresenterState.Restored ||
            !e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) ||
            !TitleDragRegion.CapturePointer(e.Pointer)) return;

        _dragPointerId = e.Pointer.PointerId;
        _dragStartCursor = cursor;
        _dragStartWindow = AppWindow.Position;
        e.Handled = true;
    }

    private void TitleDragRegion_OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (_dragPointerId != e.Pointer.PointerId) return;
        if (!e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed)
        {
            StopDragging(e.Pointer);
            return;
        }
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
        AppWindow.Move(new PointInt32(
            _dragStartWindow.X + cursor.X - _dragStartCursor.X,
            _dragStartWindow.Y + cursor.Y - _dragStartCursor.Y));
        e.Handled = true;
    }

    private void TitleDragRegion_OnPointerReleased(object sender, PointerRoutedEventArgs e) => StopDragging(e.Pointer);
    private void TitleDragRegion_OnPointerCanceled(object sender, PointerRoutedEventArgs e) => StopDragging(e.Pointer);
    private void TitleDragRegion_OnPointerCaptureLost(object sender, PointerRoutedEventArgs e) => _dragPointerId = null;

    private void StopDragging(Pointer pointer)
    {
        if (_dragPointerId != pointer.PointerId) return;
        _dragPointerId = null;
        TitleDragRegion.ReleasePointerCapture(pointer);
    }
}
