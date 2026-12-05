#include "pch.h"
#include "MainWindow.xaml.h"
#include "Format.h"
#include "Strings.h"
#include "SelectionStore.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Input;
namespace Core = ::FileSize::Core;
namespace Strings = ::FileSize::Strings;
namespace Format = ::FileSize::Format;
using ::FileSize::RowData;
using ::FileSize::RowKind;

namespace winrt::FileSize::implementation
{
    namespace
    {
        std::wstring Lower(std::wstring text)
        {
            CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
            return text;
        }

        bool IsItem(RowData const& row)
        {
            return row.Kind == RowKind::File || row.Kind == RowKind::Folder;
        }

        std::wstring Escaped(std::wstring const& text)
        {
            std::wstring out;
            for (wchar_t c : text)
            {
                switch (c)
                {
                case L'&': out += L"&amp;"; break;
                case L'<': out += L"&lt;"; break;
                case L'>': out += L"&gt;"; break;
                case L'"': out += L"&quot;"; break;
                default: out.push_back(c);
                }
            }
            return out;
        }

        /// The row of the selection list an element belongs to, and the tag
        /// of the button it is in, if any: "remove", or a group's "clear".
        RowData const* SelectionRowOf(Windows::Foundation::IInspectable const& source, std::wstring& button)
        {
            button.clear();
            for (auto at = source.try_as<DependencyObject>(); at; at = Media::VisualTreeHelper::GetParent(at))
            {
                if (auto element = at.try_as<FrameworkElement>())
                {
                    std::wstring tag{ unbox_value_or<hstring>(element.Tag(), L"") };
                    if (button.empty() && (tag == L"remove" || tag == L"clear")) button = tag;
                    if (auto row = element.DataContext().try_as<FileSize::Row>()) return &get_self<Row>(row)->Data();
                }
            }
            return nullptr;
        }

        /// The group a selected item is shown in: where it was picked, or,
        /// picked in a drive's table, its drive.
        std::wstring GroupOf(RowData const& row)
        {
            if (!row.Source.empty()) return row.Source;
            auto root = row.Path.size() >= 3 && row.Path[1] == L':' ? row.Path.substr(0, 3) : row.Path;
            if (!root.empty()) root[0] = static_cast<wchar_t>(towupper(root[0]));
            return L"drive:" + root;
        }
    }

    // ---- the selection list

    void MainWindow::WireSelection()
    {
        // A row of the list: what it is, where it is, its size, and an x to
        // take it out again. Or a group's heading: where the items below it
        // were picked, how much they come to, and, with more than one
        // group, a Clear for just these.
        std::wstring xaml =
            LR"(<DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                              xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">
                    <Grid>
                    <Grid Visibility="{Binding GroupVisibility}" Padding="12,14,8,4" ColumnSpacing="10">
                        <Grid.ColumnDefinitions>
                            <ColumnDefinition Width="*" />
                            <ColumnDefinition Width="Auto" />
                        </Grid.ColumnDefinitions>
                        <StackPanel VerticalAlignment="Center">
                            <TextBlock Text="{Binding Name}" Style="{StaticResource BodyStrongTextBlockStyle}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap" />
                            <TextBlock Text="{Binding Detail}" Visibility="{Binding ActionVisibility}" Style="{StaticResource CaptionTextBlockStyle}"
                                       Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap" />
                        </StackPanel>
                        <Border Grid.Column="1" Tag="clear" Visibility="{Binding ActionVisibility}" Padding="8,4" CornerRadius="4"
                                Background="Transparent" VerticalAlignment="Center">
                            <TextBlock Text=")" + Escaped(Strings::Get(L"ClearShort")) + LR"(" Foreground="{ThemeResource AccentTextFillColorPrimaryBrush}" />
                        </Border>
                    </Grid>
                    <Grid Visibility="{Binding TickVisibility}" MinHeight="48" Padding="12,6,4,6" ColumnSpacing="10" Background="Transparent" ToolTipService.ToolTip="{Binding Hint}">
                        <Grid.ColumnDefinitions>
                            <ColumnDefinition Width="Auto" />
                            <ColumnDefinition Width="*" />
                            <ColumnDefinition Width="Auto" />
                            <ColumnDefinition Width="Auto" />
                        </Grid.ColumnDefinitions>
                        <FontIcon Glyph="{Binding Glyph}" FontSize="16" VerticalAlignment="Center" />
                        <StackPanel Grid.Column="1" VerticalAlignment="Center">
                            <TextBlock Text="{Binding Name}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap" />
                            <TextBlock Text="{Binding Detail}" Visibility="{Binding DetailVisibility}" Style="{StaticResource CaptionTextBlockStyle}"
                                       Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap" />
                            <TextBlock Text="{Binding Note}" Visibility="{Binding NoteVisibility}" Style="{StaticResource CaptionTextBlockStyle}"
                                       Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap" />
                        </StackPanel>
                        <TextBlock Grid.Column="2" Text="{Binding OnDisk}" Style="{StaticResource SecondaryNumberCell}" Margin="0" />
                        <Border Grid.Column="3" Tag="remove" Width="28" Height="28" CornerRadius="4" Background="Transparent"
                                ToolTipService.ToolTip=")" + Escaped(Strings::Get(L"RemoveFromSelection")) + LR"(">
                            <FontIcon Glyph="&#xE711;" FontSize="10" />
                        </Border>
                    </Grid>
                    </Grid>
                </DataTemplate>)";
        SelectedList().ItemTemplate(Markup::XamlReader::Load(xaml).as<DataTemplate>());

        SelectedList().Tapped([this](auto&&, TappedRoutedEventArgs const& e)
        {
            std::wstring button;
            auto row = SelectionRowOf(e.OriginalSource(), button);
            if (!row) return;
            if (button == L"remove" && row->Kind != RowKind::Group)
            {
                auto path = row->Path;
                RemoveFromSelection(path);
                e.Handled(true);
            }
            else if (button == L"clear" && row->Kind == RowKind::Group)
            {
                // Just this group; the rest stays.
                auto group = row->Path;
                std::erase_if(m_selection, [&](RowData const& r) { return GroupOf(r) == group; });
                TickSelectedRows();
                UpdateSelectionPanel();
                e.Handled(true);
            }
        });
        SelectedList().DoubleTapped([this](auto&&, DoubleTappedRoutedEventArgs const& e)
        {
            std::wstring button;
            if (auto row = SelectionRowOf(e.OriginalSource(), button); row && button.empty() && row->Kind != RowKind::Group)
            {
                auto path = row->Path;
                OpenInShell(path);
                e.Handled(true);
            }
        });

        // The buttons under the list act on the list, and nothing else: to
        // the Recycle Bin (for good with Shift), or for good.
        ToolTipService::SetToolTip(RecycleButton(), box_value(Strings::Get(L"DeleteTooltip")));
        RecycleButton().Click([this](auto&&, auto&&)
        {
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            DeleteAsync(Selection(), shift);
        });
        DeleteForGoodButton().Content(box_value(Strings::Get(L"MenuDelete")));
        DeleteForGoodButton().Click([this](auto&&, auto&&) { DeleteAsync(Selection(), true); });

        ClearButton().Content(box_value(Strings::Get(L"ClearShort")));
        ClearButton().Click([this](auto&&, auto&&) { ClearSelection(); });
        ToolTipService::SetToolTip(HideSelectionButton(), box_value(Strings::Get(L"HideSelection")));
        Automation::AutomationProperties::SetName(HideSelectionButton(), Strings::Get(L"HideSelection"));
        HideSelectionButton().Click([this](auto&&, auto&&) { SetSelectionPaneOpen(false); });

        ToolTipService::SetToolTip(SelectionToggle(), box_value(Strings::Get(L"SelectionPaneTip")));
        Automation::AutomationProperties::SetName(SelectionToggle(), Strings::Get(L"SelectionPaneTip"));
        auto toggled = [this](auto&&, auto&&)
        {
            bool on = SelectionToggle().IsChecked() && SelectionToggle().IsChecked().Value();
            if (on != m_settings.SelectionOpen) SetSelectionPaneOpen(on);
        };
        SelectionToggle().Checked(toggled);
        SelectionToggle().Unchecked(toggled);
        SetSelectionPaneOpen(m_settings.SelectionOpen);

        // What was selected last time, and what an AI app has suggested since.
        ReloadSelection(false);
    }

    std::vector<RowData> MainWindow::Selection() const
    {
        return m_selection;
    }

    RowData MainWindow::RowFromStore(Core::SelectedItem const& item)
    {
        RowData row;
        row.Kind = item.IsFolder ? RowKind::Folder : RowKind::File;
        row.Path = item.Path;
        row.Key = item.Path;
        row.Name = item.Path.substr(item.Path.find_last_of(L'\\') + 1);
        if (row.Name.empty()) row.Name = item.Path;
        row.Detail = Core::ParentPath(item.Path);
        row.Glyph = item.IsFolder ? L"\uE8B7" : L"\uE8A5";
        row.OnDiskBytes = item.OnDisk;
        row.SizeBytes = item.Size;
        row.ModifiedTime = item.Modified;
        row.OnDisk = Format::Bytes(item.OnDisk);
        row.Size = Format::Bytes(item.Size);
        row.Note = item.Note;
        // Where it is, and why, when the row is pointed at.
        row.Hint = item.Path + (item.Note.empty() ? std::wstring{} : L"\n" + item.Note);
        row.Source = item.Source;
        return row;
    }

    Core::SelectedItem MainWindow::RowToStore(RowData const& row)
    {
        Core::SelectedItem item;
        item.Path = row.Path;
        item.IsFolder = row.Kind == RowKind::Folder;
        item.Size = row.SizeBytes;
        item.OnDisk = row.OnDiskBytes;
        item.Modified = row.ModifiedTime;
        item.Note = row.Note;
        item.Source = row.Source;
        return item;
    }

    void MainWindow::ReloadSelection(bool reveal)
    {
        // Gone since - deleted elsewhere - is left out.
        m_selection.clear();
        for (auto const& item : Core::LoadSelection(Core::SelectionPath()))
            if (GetFileAttributesW(item.Path.c_str()) != INVALID_FILE_ATTRIBUTES)
                m_selection.push_back(RowFromStore(item));

        TickSelectedRows();
        m_savingSelection = false;
        UpdateSelectionPanel();

        // Suggestions from an AI app: the pane comes out to show them.
        if (reveal && !m_selection.empty()) SetSelectionPaneOpen(true);
    }

    void MainWindow::SaveSelectionFile()
    {
        std::vector<Core::SelectedItem> items;
        for (auto const& row : m_selection) items.push_back(RowToStore(row));
        Core::SaveSelection(Core::SelectionPath(), items);
    }

    void MainWindow::SetSelectionPaneOpen(bool open)
    {
        m_settings.SelectionOpen = open;
        SelectionPane().Visibility(open ? Visibility::Visible : Visibility::Collapsed);
        SelectionColumn().Width(open ? GridLength{ 320, GridUnitType::Pixel } : GridLength{ 0, GridUnitType::Pixel });
        TableArea().ColumnSpacing(open ? 16 : 0);
        auto checked = SelectionToggle().IsChecked();
        if (!checked || checked.Value() != open) SelectionToggle().IsChecked(open);
    }

    void MainWindow::SetTicked(Row& row, bool ticked)
    {
        auto data = row.Data();
        if (!IsItem(data) || data.NoTick) return;
        row.Ticked(ticked);

        auto key = Lower(data.Path);
        auto it = std::find_if(m_selection.begin(), m_selection.end(), [&](RowData const& r) { return Lower(r.Path) == key; });
        if (ticked == (it != m_selection.end())) return;

        if (ticked)
        {
            // In the list, said by where it is rather than how deep.
            data.Detail = Core::ParentPath(data.Path);
            data.Depth = 0;
            data.Expanded = false;
            data.CanExpand = false;
            data.Dim = false;
            m_selection.push_back(std::move(data));

            // The first tick brings the list out, so what would be deleted
            // is in view from the start.
            if (m_selection.size() == 1) SetSelectionPaneOpen(true);
        }
        else
        {
            m_selection.erase(it);
        }
        UpdateSelectionPanel();
    }

    void MainWindow::TickSelectedRows()
    {
        std::unordered_set<std::wstring> keys;
        for (auto const& row : m_selection) keys.insert(Lower(row.Path));
        for (auto const& row : m_folderRows)
            row->Ticked(IsItem(row->Data()) && keys.contains(Lower(row->Data().Path)));
    }

    void MainWindow::UpdateSelectionPanel()
    {
        // The bar's button, which has nothing to do once all is selected.
        UpdateWorthBar();
        std::vector<Core::SelectedItem> items;
        for (auto const& row : m_selection) items.push_back(RowToStore(row));

        // Grouped by where they were picked - a list, an AI app, a drive's
        // table - each group where its first item was, so what this page
        // did not pick is plain to see.
        std::vector<std::wstring> order;
        std::unordered_map<std::wstring, std::vector<RowData const*>> groups;
        for (auto const& row : m_selection)
        {
            auto key = GroupOf(row);
            auto& members = groups[key];
            if (members.empty()) order.push_back(key);
            members.push_back(&row);
        }

        std::vector<RowData> rows;
        for (auto const& key : order)
        {
            auto const& members = groups[key];
            std::vector<Core::SelectedItem> part;
            for (auto const* row : members) part.push_back(RowToStore(*row));

            RowData heading;
            heading.Kind = RowKind::Group;
            heading.Key = L"group:" + key;
            heading.Path = key;
            heading.Name = SourceTitle(key);
            // Its own count only beside others: alone, the pane's says it.
            heading.Action = order.size() > 1;
            if (heading.Action)
                heading.Detail = Strings::Format(members.size() == 1 ? L"SelectedCountOne" : L"SelectedCount",
                                                 { Format::Count(members.size()), Format::Bytes(Core::SelectionOnDisk(part)) });
            rows.push_back(std::move(heading));

            for (auto const* row : members)
            {
                auto copy = *row;
                copy.Key = row->Path;
                rows.push_back(std::move(copy));
            }
        }
        ApplyRows(SelectedList(), m_selectionRows, std::move(rows));

        // A file inside a selected folder is counted once, with the folder.
        auto total = Core::SelectionOnDisk(items);
        bool any = !m_selection.empty();
        SelectedSummary().Text(Strings::Format(m_selection.size() == 1 ? L"SelectedCountOne" : L"SelectedCount", { Format::Count(m_selection.size()), Format::Bytes(total) }));
        SelectedSummary().Visibility(any ? Visibility::Visible : Visibility::Collapsed);
        SelectedEmpty().Visibility(any ? Visibility::Collapsed : Visibility::Visible);
        PaneActions().Visibility(any ? Visibility::Visible : Visibility::Collapsed);
        RecycleButton().Content(box_value(Strings::Format(L"RecycleWithSize", { Format::Bytes(total) })));
        ClearButton().Visibility(any ? Visibility::Visible : Visibility::Collapsed);
        SelectionBadge().Value(static_cast<int>(m_selection.size()));
        SelectionBadge().Visibility(any ? Visibility::Visible : Visibility::Collapsed);
        UpdateCommands();

        // Kept where the MCP server reads it, and for next time.
        if (m_savingSelection) SaveSelectionFile();
        m_savingSelection = true;
    }

    void MainWindow::RemoveFromSelection(std::wstring const& path)
    {
        auto key = Lower(path);
        std::erase_if(m_selection, [&](RowData const& r) { return Lower(r.Path) == key; });
        TickSelectedRows();
        UpdateSelectionPanel();
    }

    void MainWindow::ClearSelection()
    {
        m_selection.clear();
        TickSelectedRows();
        UpdateSelectionPanel();
    }

    // ---- the pane's edge

    void MainWindow::WirePaneGrip()
    {
        Nav().OpenPaneLength(std::clamp(m_settings.PaneWidth, 220, 520));
        ToolTipService::SetToolTip(PaneGrip(), box_value(Strings::Get(L"ResizePane")));
        Automation::AutomationProperties::SetName(PaneGrip(), Strings::Get(L"ResizePane"));

        Nav().DisplayModeChanged([this](auto&&, auto&&) { PlacePaneGrip(); });
        Nav().PaneOpened([this](auto&&, auto&&) { PlacePaneGrip(); });
        Nav().PaneClosed([this](auto&&, auto&&) { PlacePaneGrip(); });

        PaneGrip().PointerPressed([this](auto&&, PointerRoutedEventArgs const& e)
        {
            m_gripDragging = PaneGrip().CapturePointer(e.Pointer());
            m_gripStartX = e.GetCurrentPoint(Root()).Position().X;
            m_gripStartWidth = Nav().OpenPaneLength();
            e.Handled(true);
        });
        PaneGrip().PointerMoved([this](auto&&, PointerRoutedEventArgs const& e)
        {
            if (!m_gripDragging) return;
            double width = std::clamp(m_gripStartWidth + e.GetCurrentPoint(Root()).Position().X - m_gripStartX, 220.0, 520.0);
            Nav().OpenPaneLength(width);
            PlacePaneGrip();
        });
        auto stop = [this](auto&&, PointerRoutedEventArgs const& e)
        {
            if (!m_gripDragging) return;
            m_gripDragging = false;
            PaneGrip().ReleasePointerCapture(e.Pointer());
            m_settings.PaneWidth = static_cast<int>(Nav().OpenPaneLength());
        };
        PaneGrip().PointerReleased(stop);
        PaneGrip().PointerCaptureLost(stop);

        PlacePaneGrip();
    }

    void MainWindow::PlacePaneGrip()
    {
        // On the pane's right edge, while the pane is out; not over a pane
        // that has folded to icons, which keeps its own width.
        bool shown = Nav().DisplayMode() == NavigationViewDisplayMode::Expanded && Nav().IsPaneOpen();
        PaneGrip().Visibility(shown ? Visibility::Visible : Visibility::Collapsed);
        PaneGrip().Margin(ThicknessHelper::FromLengths(Nav().OpenPaneLength() - 4, 0, 0, 0));
    }
}
