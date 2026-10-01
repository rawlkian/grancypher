using System.Runtime.CompilerServices;
using GranblueBrowser.Models;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace GranblueBrowser.Services;

public static partial class LocalizationService
{
    private static readonly ConditionalWeakTable<DependencyObject, Dictionary<string, string>> Originals = new();
    private sealed class MenuLanguage { public AppLanguage Value; }
    private static readonly ConditionalWeakTable<MenuFlyout, MenuLanguage> MenuLanguages = new();

    public static void Apply(FrameworkElement root, AppLanguage language)
    {
        if (root is null) return;
        ApplyElement(root, language, new HashSet<DependencyObject>(ReferenceEqualityComparer.Instance));
    }

    public static void ApplyMenu(MenuFlyout menu, AppLanguage language)
    {
        var visited = new HashSet<DependencyObject>(ReferenceEqualityComparer.Instance);
        foreach (var item in menu.Items) ApplyElement(item, language, visited);
    }

    public static void SetText(TextBlock element, string source, AppLanguage language)
    {
        Originals.GetOrCreateValue(element)["Text"] = source;
        element.Text = Translate(source, language);
        element.FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Microsoft YaHei");
    }

    private static void ApplyElement(DependencyObject element, AppLanguage language,
        HashSet<DependencyObject> visited)
    {
        if (!visited.Add(element)) return;
        if (element is TextBlock fontText) fontText.FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Microsoft YaHei");
        if (element is Control fontControl && element is not IconElement)
            fontControl.FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Microsoft YaHei");
        switch (element)
        {
            case ContentDialog dialog:
                if (dialog.Title is string title) dialog.Title = Value(element, "Title", title, language);
                dialog.PrimaryButtonText = Value(element, "Primary", dialog.PrimaryButtonText, language);
                dialog.SecondaryButtonText = Value(element, "Secondary", dialog.SecondaryButtonText, language);
                dialog.CloseButtonText = Value(element, "Close", dialog.CloseButtonText, language);
                if (dialog.Content is string body) dialog.Content = Value(element, "Content", body, language);
                break;
            case MenuFlyoutItem menuItem:
                menuItem.Text = Value(element, "Text", menuItem.Text, language);
                break;
            case MenuFlyoutSubItem subMenu:
                subMenu.Text = Value(element, "Text", subMenu.Text, language);
                foreach (var item in subMenu.Items) ApplyElement(item, language, visited);
                break;
            case TextBlock text when !Equals(text.Tag, "user-content"):
                text.Text = Value(element, "Text", text.Text, language);
                break;
            case TextBox box:
                if (box.Header is string header) box.Header = Value(element, "Header", header, language);
                box.PlaceholderText = Value(element, "Placeholder", box.PlaceholderText, language);
                break;
            case ToggleSwitch toggle:
                if (toggle.Header is string toggleHeader)
                    toggle.Header = Value(element, "Header", toggleHeader, language);
                if (toggle.OnContent is string on)
                    toggle.OnContent = Value(element, "On", on, language);
                if (toggle.OffContent is string off)
                    toggle.OffContent = Value(element, "Off", off, language);
                break;
            case ComboBox selector:
                if (selector.Header is string selectorHeader)
                    selector.Header = Value(element, "Header", selectorHeader, language);
                selector.PlaceholderText = Value(element, "Placeholder", selector.PlaceholderText, language);
                break;
            case ContentControl control when control.Content is string content &&
                                             (control is not ComboBoxItem item || item.Tag is not string):
                control.Content = Value(element, "Content", content, language);
                break;
        }
        if (element is FrameworkElement framework &&
            ToolTipService.GetToolTip(framework) is string tip)
            ToolTipService.SetToolTip(framework, Value(element, "Tooltip", tip, language));
        if (element is Button button && button.Flyout is MenuFlyout menu)
        {
            if (!MenuLanguages.TryGetValue(menu, out var state))
            {
                state = new MenuLanguage();
                MenuLanguages.Add(menu, state);
                var trackedState = state;
                menu.Opening += (_, _) => ApplyMenu(menu, trackedState.Value);
            }
            state.Value = language;
            foreach (var item in menu.Items) ApplyElement(item, language, visited);
        }
        if (element is ComboBox combo)
            foreach (var item in combo.Items.OfType<DependencyObject>())
                ApplyElement(item, language, visited);
        if (element is Panel panel)
            foreach (var child in panel.Children)
                ApplyElement(child, language, visited);
        if (element is Border border && border.Child is DependencyObject borderChild)
            ApplyElement(borderChild, language, visited);
        if (element is ScrollViewer scroll && scroll.Content is DependencyObject scrollContent)
            ApplyElement(scrollContent, language, visited);
        if (element is ContentControl host && host.Content is DependencyObject hostedContent)
            ApplyElement(hostedContent, language, visited);
    }

    private static string Value(DependencyObject element, string property, string current, AppLanguage language)
    {
        var originals = Originals.GetOrCreateValue(element);
        if (!originals.TryGetValue(property, out var source) ||
            current != source && current != Translate(source, AppLanguage.TraditionalChinese) &&
            current != Translate(source, AppLanguage.English) &&
            current != Translate(source, AppLanguage.Japanese))
            originals[property] = source = current;
        return Translate(source, language);
    }
}
