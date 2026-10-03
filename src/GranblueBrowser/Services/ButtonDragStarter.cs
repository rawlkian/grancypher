using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Windows.Foundation;

namespace GranblueBrowser.Services;

internal static class ButtonDragStarter
{
    public static void Attach(ButtonBase button, Action<Exception> failed)
    {
        uint? pointerId = null;
        Point start = default;
        var dragging = false;
        // ButtonBase handles and captures pointer input before ordinary handlers.
        // Receive handled events and explicitly start dragging after mouse movement.
        button.AddHandler(UIElement.PointerPressedEvent, new PointerEventHandler((_, args) =>
        {
            var point = args.GetCurrentPoint(button);
            if (!point.Properties.IsLeftButtonPressed || dragging) return;
            pointerId = args.Pointer.PointerId;
            start = point.Position;
        }), true);
        button.AddHandler(UIElement.PointerMovedEvent, new PointerEventHandler(async (_, args) =>
        {
            if (dragging || pointerId != args.Pointer.PointerId) return;
            var point = args.GetCurrentPoint(button);
            if (!point.Properties.IsLeftButtonPressed) { pointerId = null; return; }
            if (Math.Abs(point.Position.X - start.X) < 5 && Math.Abs(point.Position.Y - start.Y) < 5) return;
            pointerId = null;
            dragging = true;
            args.Handled = true;
            try { await button.StartDragAsync(point); }
            catch (Exception ex) { failed(ex); }
            finally { dragging = false; }
        }), true);
        button.AddHandler(UIElement.PointerReleasedEvent, new PointerEventHandler((_, _) => pointerId = null), true);
        button.PointerCanceled += (_, _) => pointerId = null;
        button.DragStarting += (_, _) => { pointerId = null; dragging = true; };
        button.DropCompleted += (_, _) => dragging = false;
    }
}
