using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace GranblueBrowser.Controls;

internal sealed record IconManagerItem(string Id, string Name, string Group, UIElement Icon, bool Visible);

internal sealed class IconManagerPanel : UserControl
{
    public Dictionary<string, ToggleSwitch> Choices { get; } = [];

    public IconManagerPanel(IReadOnlyList<IconManagerItem> items, AppLanguage language, double contentHeight, double availableWidth)
    {
        string T(string text) => LocalizationService.Translate(text, language);
        Brush Brush(string key) => (Brush)Application.Current.Resources[key];
        var compact = contentHeight < 350;
        var root = new Grid { RowSpacing = compact ? 8 : 16, MinWidth = Math.Clamp(availableWidth - 64, 240, 340), MaxHeight = contentHeight };
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        root.Children.Add(new TextBlock
        {
            Text = T("让侧栏只留下你常用的入口。隐藏的按钮不会出现在更多菜单中。"),
            FontSize = 12, Foreground = Brush("SecondaryTextBrush"), TextWrapping = TextWrapping.Wrap,
            Visibility = compact ? Visibility.Collapsed : Visibility.Visible
        });
        var summary = new TextBlock
        {
            FontSize = 12, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
            Foreground = Brush("PrimaryTextBrush"), VerticalAlignment = VerticalAlignment.Center, Tag = "user-content"
        };
        var showAll = new Button { Content = T("全部显示"), FontSize = 12, Padding = new Thickness(12, 5, 12, 5),
            HorizontalAlignment = HorizontalAlignment.Right, CornerRadius = new CornerRadius(6) };
        AutomationProperties.SetAutomationId(showAll, "icon-manager:show-all");
        showAll.Click += (_, _) => { foreach (var choice in Choices.Values) choice.IsOn = true; };
        var toolbar = new Grid { ColumnSpacing = 16 };
        toolbar.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        toolbar.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        toolbar.Children.Add(summary);
        Grid.SetColumn(showAll, 1);
        toolbar.Children.Add(showAll);
        Grid.SetRow(toolbar, 1);
        root.Children.Add(toolbar);
        var groups = new Pivot();
        groups.HeaderTemplate = (DataTemplate)Microsoft.UI.Xaml.Markup.XamlReader.Load("""
            <DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">
                <TextBlock Text="{Binding}" FontSize="14" FontWeight="SemiBold" />
            </DataTemplate>
            """);
        foreach (var group in items.GroupBy(item => item.Group))
        {
            var section = new StackPanel { Spacing = 7 };
            foreach (var item in group)
            {
                var choice = new ToggleSwitch
                {
                    IsOn = item.Visible, OnContent = T("显示"), OffContent = T("隐藏"),
                    MinWidth = 102, VerticalAlignment = VerticalAlignment.Center
                };
                AutomationProperties.SetName(choice, T(item.Name));
                AutomationProperties.SetAutomationId(choice, "icon-manager:" + item.Id);
                Choices[item.Id] = choice;
                var row = new Grid { ColumnSpacing = 12, Padding = new Thickness(12, 6, 12, 6), MinHeight = 54 };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                row.Children.Add(new Border
                {
                    Width = 32, Height = 32, CornerRadius = new CornerRadius(8), Background = Brush("SidebarBrush"),
                    Child = item.Icon, VerticalAlignment = VerticalAlignment.Center
                });
                var name = new TextBlock
                {
                    Text = item.Group == "插件" ? item.Name : T(item.Name), FontSize = 13,
                    Foreground = Brush("PrimaryTextBrush"), VerticalAlignment = VerticalAlignment.Center,
                    TextWrapping = TextWrapping.Wrap, Tag = "user-content"
                };
                Grid.SetColumn(name, 1);
                row.Children.Add(name);
                Grid.SetColumn(choice, 2);
                row.Children.Add(choice);
                var card = new Border { Child = row, CornerRadius = new CornerRadius(9),
                    Background = Brush("CardBrush"), BorderBrush = Brush("HairlineBrush"), BorderThickness = new Thickness(1) };
                void Update()
                {
                    card.BorderBrush = Brush(choice.IsOn ? "GranblueAccentBrush" : "HairlineBrush");
                    summary.Text = string.Format(T("已显示 {0} / {1}"), Choices.Values.Count(value => value.IsOn), items.Count);
                }
                choice.Toggled += (_, _) => Update();
                Update();
                section.Children.Add(card);
            }
            groups.Items.Add(new PivotItem
            {
                Header = T(group.Key), Margin = new Thickness(0),
                Content = new ScrollViewer { Content = section,
                    VerticalScrollBarVisibility = ScrollBarVisibility.Auto, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled }
            });
        }
        Grid.SetRow(groups, 2);
        root.Children.Add(groups);
        var footer = new Border
        {
            Visibility = compact ? Visibility.Collapsed : Visibility.Visible,
            Padding = new Thickness(12), CornerRadius = new CornerRadius(8), Background = Brush("SidebarBrush"),
            Child = new TextBlock { Text = T("工具与导航图标可拖动排序，锁定侧栏布局后不可拖动。更多入口始终保留。"),
                FontSize = 11, Foreground = Brush("SecondaryTextBrush"), TextWrapping = TextWrapping.Wrap }
        };
        Grid.SetRow(footer, 3);
        root.Children.Add(footer);
        Content = root;
    }
}
