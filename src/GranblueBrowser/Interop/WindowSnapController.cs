using Microsoft.UI.Input;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Graphics;

namespace GranblueBrowser.Interop;

/// <summary>
/// Marks the existing XAML title bar as native non-client input regions without
/// changing its rendering. Windows owns the entire press/drag/release sequence.
/// </summary>
internal sealed class WindowSnapController : IDisposable
{
    private readonly InputNonClientPointerSource _source;
    private readonly FrameworkElement _titleBar;
    private readonly FrameworkElement _captionButtons;
    private readonly Button _maximizeButton;
    private XamlRoot? _xamlRoot;
    private bool _updatePending;
    private bool _disposed;

    public WindowSnapController(AppWindow window, FrameworkElement titleBar,
        FrameworkElement captionButtons, Button maximizeButton)
    {
        _source = InputNonClientPointerSource.GetForWindowId(window.Id);
        _titleBar = titleBar;
        _captionButtons = captionButtons;
        _maximizeButton = maximizeButton;
        _titleBar.Loaded += OnLoaded;
        _titleBar.SizeChanged += OnSizeChanged;
        _captionButtons.SizeChanged += OnSizeChanged;
        _maximizeButton.SizeChanged += OnSizeChanged;
        _source.PointerEntered += OnPointerEntered;
        _source.PointerExited += OnPointerExited;
        _source.PointerPressed += OnPointerPressed;
        _source.PointerReleased += OnPointerReleased;
        if (_titleBar.IsLoaded) OnLoaded(_titleBar, new RoutedEventArgs());
    }

    private void OnLoaded(object sender, RoutedEventArgs args)
    {
        if (_xamlRoot != _titleBar.XamlRoot)
        {
            if (_xamlRoot is not null) _xamlRoot.Changed -= OnXamlRootChanged;
            _xamlRoot = _titleBar.XamlRoot;
            if (_xamlRoot is not null) _xamlRoot.Changed += OnXamlRootChanged;
        }
        QueueUpdate();
    }

    private void OnSizeChanged(object sender, SizeChangedEventArgs args) => QueueUpdate();
    private void OnXamlRootChanged(XamlRoot sender, XamlRootChangedEventArgs args) => QueueUpdate();

    private void QueueUpdate()
    {
        if (_disposed || _updatePending) return;
        _updatePending = true;
        // Read the completed layout, including the right-aligned caption buttons.
        if (!_titleBar.DispatcherQueue.TryEnqueue(() =>
        {
            _updatePending = false;
            if (!_disposed) UpdateRegions();
        })) _updatePending = false;
    }

    private void UpdateRegions()
    {
        if (_xamlRoot is null || _titleBar.ActualWidth <= 0 || _captionButtons.ActualWidth <= 0) return;
        var title = GetBounds(_titleBar);
        var buttons = GetBounds(_captionButtons);
        // Keep minimize/close as XAML buttons; only their surrounding title area drags.
        var caption = new RectInt32(title.X, title.Y, Math.Max(0, buttons.X - title.X), title.Height);
        _source.SetRegionRects(NonClientRegionKind.Caption, caption.Width > 0 ? [caption] : []);
        _source.SetRegionRects(NonClientRegionKind.Maximize, [GetBounds(_maximizeButton)]);
    }

    private RectInt32 GetBounds(FrameworkElement element)
    {
        var bounds = element.TransformToVisual(null).TransformBounds(
            new Windows.Foundation.Rect(0, 0, element.ActualWidth, element.ActualHeight));
        var scale = _xamlRoot!.RasterizationScale;
        var left = (int)Math.Round(bounds.Left * scale);
        var top = (int)Math.Round(bounds.Top * scale);
        return new RectInt32(left, top, (int)Math.Round(bounds.Right * scale) - left,
            (int)Math.Round(bounds.Bottom * scale) - top);
    }

    private void OnPointerEntered(InputNonClientPointerSource sender, NonClientPointerEventArgs args)
    {
        if (args.RegionKind == NonClientRegionKind.Maximize) SetButtonState("PointerOver");
    }

    private void OnPointerExited(InputNonClientPointerSource sender, NonClientPointerEventArgs args)
    {
        if (args.RegionKind == NonClientRegionKind.Maximize) SetButtonState("Normal");
    }

    private void OnPointerPressed(InputNonClientPointerSource sender, NonClientPointerEventArgs args)
    {
        if (args.RegionKind == NonClientRegionKind.Maximize) SetButtonState("Pressed");
    }

    private void OnPointerReleased(InputNonClientPointerSource sender, NonClientPointerEventArgs args)
    {
        if (args.RegionKind == NonClientRegionKind.Maximize)
            SetButtonState(args.IsPointInRegion ? "PointerOver" : "Normal");
    }

    private void SetButtonState(string state) => VisualStateManager.GoToState(_maximizeButton, state, true);

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _titleBar.Loaded -= OnLoaded;
        _titleBar.SizeChanged -= OnSizeChanged;
        _captionButtons.SizeChanged -= OnSizeChanged;
        _maximizeButton.SizeChanged -= OnSizeChanged;
        if (_xamlRoot is not null) _xamlRoot.Changed -= OnXamlRootChanged;
        _source.PointerEntered -= OnPointerEntered;
        _source.PointerExited -= OnPointerExited;
        _source.PointerPressed -= OnPointerPressed;
        _source.PointerReleased -= OnPointerReleased;
    }
}
