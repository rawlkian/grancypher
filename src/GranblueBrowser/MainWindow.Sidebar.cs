using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private Grid? _activeSectionDivider;
    private int _sectionDividerUpperIndex;
    private double[] _sectionDividerStartHeights = [];
    private List<SidebarSection> _activeSidebarSections = [];
    private bool _sidebarRefreshQueued;
    private double? _pendingSectionDividerHeight;
    private RowDefinition[] SidebarRows => [UpperSectionRow, LowerSectionRow, BottomSectionRow];
    private void InitializeSidebarDividers()
    {
        // ScrollViewer and ButtonBase can mark captured pointer events handled.
        // Keep receiving them while the cursor crosses into the adjacent section.
        foreach (var divider in new[] { BookmarkFunctionDivider, NavigationDivider })
        {
            divider.AddHandler(UIElement.PointerPressedEvent, new PointerEventHandler(BookmarkFunctionDivider_OnPointerPressed), true);
            divider.AddHandler(UIElement.PointerMovedEvent, new PointerEventHandler(BookmarkFunctionDivider_OnPointerMoved), true);
            divider.AddHandler(UIElement.PointerReleasedEvent, new PointerEventHandler(BookmarkFunctionDivider_OnPointerReleased), true);
            divider.AddHandler(UIElement.PointerCanceledEvent, new PointerEventHandler(BookmarkFunctionDivider_OnPointerCanceled), true);
            divider.AddHandler(UIElement.PointerCaptureLostEvent, new PointerEventHandler(BookmarkFunctionDivider_OnPointerCaptureLost), true);
        }
    }
    private double MinimumSidebarHeight()
    {
        var settings = AppServices.Settings.Current;
        var navigationCount = SidebarLayoutPolicy.NavigationIds.Count(id => !settings.HiddenTools.Contains(id));
        var integrated = settings.BookmarkBarMode == BookmarkBarMode.Integrated;
        var sections = 1 + (integrated ? 1 : 0) + (navigationCount > 0 ? 1 : 0);
        return 28 + (30 + (integrated ? 30 : 0) + 6 * (sections - 1)) * SidebarScale +
            SidebarLayoutPolicy.NavigationMinimum(navigationCount, SidebarScale);
    }

    private void ApplyBookmarkSectionLayout()
    {
        var settings = AppServices.Settings.Current;
        SidebarLayoutPolicy.Normalize(settings);
        var navigationCount = NavigationButtons().Count(item => !settings.HiddenTools.Contains(item.Id));
        var integrated = settings.BookmarkBarMode == BookmarkBarMode.Integrated;
        BookmarkSectionHost.Visibility = integrated ? Visibility.Visible : Visibility.Collapsed;
        NavigationSectionHost.Visibility = navigationCount > 0 ? Visibility.Visible : Visibility.Collapsed;
        _activeSidebarSections = settings.SidebarSectionOrder.Where(section =>
            section != SidebarSection.Bookmarks || integrated).Where(section =>
            section != SidebarSection.Navigation || navigationCount > 0).ToList();
        var rows = SidebarRows;
        for (var index = 0; index < rows.Length; index++)
        {
            if (index >= _activeSidebarSections.Count) { rows[index].MinHeight = 0; rows[index].Height = new GridLength(0); continue; }
            var section = _activeSidebarSections[index];
            var host = section switch { SidebarSection.Bookmarks => BookmarkSectionHost, SidebarSection.Tools => FunctionSectionHost, _ => NavigationSectionHost };
            Grid.SetRow(host, index * 2);
            rows[index].MinHeight = section == SidebarSection.Navigation
                ? SidebarLayoutPolicy.NavigationMinimum(navigationCount, SidebarScale) : 30 * SidebarScale;
            rows[index].Height = new GridLength(settings.SidebarSectionWeights[section], GridUnitType.Star);
        }
        BookmarkFunctionDivider.Visibility = _activeSidebarSections.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        NavigationDivider.Visibility = _activeSidebarSections.Count > 2 ? Visibility.Visible : Visibility.Collapsed;
        SectionDividerRow.Height = new GridLength(_activeSidebarSections.Count > 1 ? 6 * SidebarScale : 0);
        NavigationDividerRow.Height = new GridLength(_activeSidebarSections.Count > 2 ? 6 * SidebarScale : 0);
        if (AppWindow.Size.Height < _sidebarMinimumSize.MinimumHeight)
            AppWindow.Resize(new SizeInt32(AppWindow.Size.Width, _sidebarMinimumSize.MinimumHeight));
        foreach (var button in _toolButtons.Values.Concat(NavigationButtons().Select(item => item.Button)))
            button.CanDrag = button.AllowDrop = !settings.SidebarLayoutLocked;
        BookmarkFunctionDivider.IsHitTestVisible = NavigationDivider.IsHitTestVisible = !settings.SidebarLayoutLocked;
        QueueSidebarRefresh();
    }

    private void SidebarSectionHost_OnSizeChanged(object sender, SizeChangedEventArgs e) => QueueSidebarRefresh();
    private void QueueSidebarRefresh()
    {
        if (_sidebarRefreshQueued) return;
        _sidebarRefreshQueued = DispatcherQueue.TryEnqueue(() =>
        {
            _sidebarRefreshQueued = false;
            if (!_extensionHostClosed) RefreshSidebarSections();
        });
    }
    private void RefreshSidebarSections() { RefreshFunctionButtons(); RefreshPinnedBookmarks(layoutOnly: true); }

    private void BookmarkFunctionDivider_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (sender is not Grid divider || AppServices.Settings.Current.SidebarLayoutLocked ||
            !e.GetCurrentPoint(divider).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) || !divider.CapturePointer(e.Pointer)) return;
        _activeSectionDivider = divider;
        _sectionDividerUpperIndex = divider == BookmarkFunctionDivider ? 0 : 1;
        _sectionDividerPointerId = e.Pointer.PointerId;
        _sectionDividerStartCursor = cursor;
        _sectionDividerStartHeights = SidebarRows.Select(row => row.ActualHeight).ToArray();
        foreach (var (row, height) in SidebarRows.Zip(_sectionDividerStartHeights)) row.Height = new GridLength(height);
        _pendingSectionDividerHeight = null;
        CompositionTarget.Rendering += ApplyPendingSectionDivider;
        e.Handled = true;
    }

    private void BookmarkFunctionDivider_OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (_activeSectionDivider is not { } divider || _sectionDividerPointerId != e.Pointer.PointerId) return;
        if (AppServices.Settings.Current.SidebarLayoutLocked || !e.GetCurrentPoint(divider).Properties.IsLeftButtonPressed)
        { StopSectionDividerDrag(e.Pointer); return; }
        if (RootGrid.XamlRoot is null || !WindowInterop.TryGetCursorPosition(out var cursor)) return;
        var index = _sectionDividerUpperIndex;
        var rows = SidebarRows;
        var total = _sectionDividerStartHeights[index] + _sectionDividerStartHeights[index + 1];
        if (total < rows[index].MinHeight + rows[index + 1].MinHeight) return;
        var delta = (cursor.Y - _sectionDividerStartCursor.Y) / RootGrid.XamlRoot.RasterizationScale;
        var upper = SidebarLayoutPolicy.ClampDivider(_sectionDividerStartHeights[index] + delta, total,
            rows[index].MinHeight, rows[index + 1].MinHeight);
        _pendingSectionDividerHeight = upper;
        e.Handled = true;
    }

    private void ApplyPendingSectionDivider(object? sender, object e)
    {
        if (_pendingSectionDividerHeight is not { } upper) return;
        _pendingSectionDividerHeight = null;
        var index = _sectionDividerUpperIndex;
        var rows = SidebarRows;
        var total = _sectionDividerStartHeights[index] + _sectionDividerStartHeights[index + 1];
        if (Math.Abs(rows[index].Height.Value - upper) < .05) return;
        rows[index].Height = new GridLength(upper);
        rows[index + 1].Height = new GridLength(total - upper);
    }

    private void BookmarkFunctionDivider_OnPointerReleased(object sender, PointerRoutedEventArgs e) => StopSectionDividerDrag(e.Pointer);
    private void BookmarkFunctionDivider_OnPointerCanceled(object sender, PointerRoutedEventArgs e) => StopSectionDividerDrag(e.Pointer);
    private void BookmarkFunctionDivider_OnPointerCaptureLost(object sender, PointerRoutedEventArgs e)
    { if (_sectionDividerPointerId == e.Pointer.PointerId) FinishSectionDividerDrag(); }

    private void StopSectionDividerDrag(Pointer pointer)
    {
        if (_sectionDividerPointerId != pointer.PointerId) return;
        var divider = _activeSectionDivider;
        FinishSectionDividerDrag();
        divider?.ReleasePointerCapture(pointer);
    }

    private void FinishSectionDividerDrag()
    {
        ApplyPendingSectionDivider(this, EventArgs.Empty);
        CompositionTarget.Rendering -= ApplyPendingSectionDivider;
        // Settle the final frame once so saved proportions match the pointer release.
        RootGrid.UpdateLayout();
        _sectionDividerPointerId = null;
        _activeSectionDivider = null;
        var rows = SidebarRows;
        var total = rows.Take(_activeSidebarSections.Count).Sum(row => row.ActualHeight);
        if (total > 0)
            for (var index = 0; index < _activeSidebarSections.Count; index++)
                AppServices.Settings.Current.SidebarSectionWeights[_activeSidebarSections[index]] = Math.Max(.001, rows[index].ActualHeight / total);
        ApplyBookmarkSectionLayout();
        _ = AppServices.Settings.SaveAsync();
    }
}
