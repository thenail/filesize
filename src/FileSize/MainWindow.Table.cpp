#include "pch.h"
#include "MainWindow.xaml.h"
#include "Format.h"
#include "Listing.h"
#include "Strings.h"
#include "Trace.h"

#include <cmath>
#include <limits>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Core = ::FileSize::Core;
namespace Strings = ::FileSize::Strings;
namespace Format = ::FileSize::Format;
namespace WinShell = ::FileSize::Shell;
using ::FileSize::RowData;
using ::FileSize::RowKind;
using Core::SortColumn;

namespace winrt::FileSize::implementation
{
    namespace
    {
        /// More rows than this in one folder, and the rest wait behind a
        /// "more" line: a folder of 50,000 files would bury everything else.
        constexpr std::size_t RowLimit = 200;

        constexpr wchar_t FolderGlyph[] = L"";
        constexpr wchar_t FileGlyph[] = L"";
        constexpr wchar_t LinkGlyph[] = L"";
        constexpr wchar_t MoreGlyph[] = L"";

        GridLength Pixels(double value) { return GridLength{ value, GridUnitType::Pixel }; }
        GridLength Stars(double value) { return GridLength{ value, GridUnitType::Star }; }

        double ShareOf(std::uint64_t part, std::uint64_t whole)
        {
            return whole ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : 0.0;
        }

        std::wstring Lower(std::wstring text)
        {
            CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
            return text;
        }
    }

    namespace
    {
        /// What sorting a row needs, and no more: a folder can hold tens of
        /// thousands of entries, and only the ones shown become rows.
        struct Entry
        {
            RowKind Kind{};
            std::wstring_view Name;
            std::uint64_t OnDisk{};
            std::uint64_t Size{};
            std::uint64_t Files{};
            std::uint64_t Folders{};
            std::int64_t Modified{};
            Core::NodeId Id{ Core::NoNode };
            /// What Explorer calls it; filled in only when it is needed.
            std::wstring const* Type{};
        };

        struct EntryOrder
        {
            SortColumn Column;
            bool Descending;

            template <typename T>
            static int Compare(T x, T y) { return x < y ? -1 : x > y ? 1 : 0; }

            bool operator()(Entry const& a, Entry const& b) const
            {
                // Folders above files, whatever the column, as Explorer lists them.
                if (a.Kind != b.Kind) return a.Kind == RowKind::Folder;

                int order = 0;
                switch (Column)
                {
                case SortColumn::Name:
                    order = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS,
                                            a.Name.data(), static_cast<int>(a.Name.size()), b.Name.data(),
                                            static_cast<int>(b.Name.size()), nullptr, nullptr, 0) - CSTR_EQUAL;
                    break;
                case SortColumn::Size: order = Compare(a.Size, b.Size); break;
                case SortColumn::Files: order = Compare(a.Files, b.Files); break;
                case SortColumn::Folders: order = Compare(a.Folders, b.Folders); break;
                case SortColumn::Modified: order = Compare(a.Modified, b.Modified); break;
                case SortColumn::Type:
                    order = a.Type && b.Type ? CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE,
                                                               a.Type->data(), static_cast<int>(a.Type->size()),
                                                               b.Type->data(), static_cast<int>(b.Type->size()),
                                                               nullptr, nullptr, 0) - CSTR_EQUAL
                                             : 0;
                    break;
                default: order = Compare(a.OnDisk, b.OnDisk); break;
                }
                if (order != 0) return Descending ? order > 0 : order < 0;

                // Ties: larger first, then by name, whichever way.
                if (a.OnDisk != b.OnDisk) return a.OnDisk > b.OnDisk;
                return a.Name < b.Name;
            }
        };
    }

    // ---- columns

    namespace
    {
        /// A column the table can show. Name is always there, first; the
        /// others are the user's to show, hide and put in order.
        struct ColumnSpec
        {
            wchar_t const* Id;
            wchar_t const* Label;
            std::optional<SortColumn> Sort;
            double Width;
            bool Right;
            /// The cell in the row template, with $col$ for its column.
            wchar_t const* Cell;
        };

        /// The tick box first, in a column of its own so that rows without
        /// one line up; only it ticks the row (MainWindow.Actions.cpp).
        constexpr wchar_t NameCell[] = LR"(
            <Grid>
                <Grid.ColumnDefinitions>
                    <ColumnDefinition Width="32" />
                    <ColumnDefinition Width="*" />
                </Grid.ColumnDefinitions>
                <CheckBox x:Name="Tick" Tag="tick" MinWidth="0" Width="20" Padding="0" Margin="12,0,0,0" VerticalAlignment="Center"
                          IsChecked="{Binding Ticked, Mode=TwoWay}" Visibility="{Binding TickVisibility}"
                          AutomationProperties.Name="{Binding Name}" />
                <Grid Grid.Column="1" Margin="{Binding Indent}">
                    <Grid.ColumnDefinitions>
                        <ColumnDefinition Width="Auto" />
                        <ColumnDefinition Width="Auto" />
                        <ColumnDefinition Width="*" />
                    </Grid.ColumnDefinitions>
                    <Border Tag="expander" Width="24" Margin="16,0,0,0" Background="Transparent" Opacity="{Binding ExpanderOpacity}">
                        <FontIcon Glyph="{Binding ExpanderGlyph}" FontSize="10" />
                    </Border>
                    <FontIcon Grid.Column="1" Glyph="{Binding Glyph}" FontSize="16" Margin="2,0,10,0" />
                    <Grid Grid.Column="2" VerticalAlignment="Center" ColumnSpacing="12">
                        <Grid.ColumnDefinitions>
                            <ColumnDefinition Width="3*" />
                            <ColumnDefinition Width="2*" MaxWidth="220" />
                        </Grid.ColumnDefinitions>
                        <TextBlock Text="{Binding Name}" Grid.ColumnSpan="{Binding NameSpan}" TextTrimming="CharacterEllipsis" />
                        <TextBlock Grid.Column="1" Text="{Binding Note}" Visibility="{Binding NoteVisibility}"
                                   Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap"
                                   ToolTipService.ToolTip="{Binding Hint}" />
                    </Grid>
                </Grid>
            </Grid>)";

        std::vector<ColumnSpec> const& Catalogue()
        {
            static std::vector<ColumnSpec> const columns = {
                { L"onDisk", L"ColOnDisk", SortColumn::OnDisk, 104, true,
                  LR"(<TextBlock Grid.Column="$col$" Text="{Binding OnDisk}" Style="{StaticResource NumberCell}" />)" },
                { L"share", L"ColShare", std::nullopt, 132, false,
                  LR"(<Grid Grid.Column="$col$" Margin="12,0,8,0" ColumnSpacing="8" Opacity="{Binding ShareOpacity}">
                        <Grid.ColumnDefinitions>
                            <ColumnDefinition Width="*" />
                            <ColumnDefinition Width="44" />
                        </Grid.ColumnDefinitions>
                        <ProgressBar Value="{Binding Share}" Maximum="100" VerticalAlignment="Center" />
                        <TextBlock Grid.Column="1" Text="{Binding ShareText}" Style="{StaticResource SecondaryNumberCell}" Margin="0" FontSize="12" />
                    </Grid>)" },
                { L"size", L"ColSize", SortColumn::Size, 104, true,
                  LR"(<TextBlock Grid.Column="$col$" Text="{Binding Size}" Style="{StaticResource SecondaryNumberCell}" />)" },
                { L"files", L"ColFiles", SortColumn::Files, 84, true,
                  LR"(<TextBlock Grid.Column="$col$" Text="{Binding Files}" Style="{StaticResource SecondaryNumberCell}" />)" },
                { L"folders", L"ColFolders", SortColumn::Folders, 84, true,
                  LR"(<TextBlock Grid.Column="$col$" Text="{Binding Folders}" Style="{StaticResource SecondaryNumberCell}" />)" },
                { L"modified", L"ColModified", SortColumn::Modified, 150, false,
                  LR"(<TextBlock Grid.Column="$col$" Text="{Binding Modified}" Style="{StaticResource SecondaryText}" Margin="12,0,8,0" VerticalAlignment="Center" TextTrimming="CharacterEllipsis" />)" },
                { L"type", L"ColType", SortColumn::Type, 150, false,
                  LR"(<TextBlock Grid.Column="$col$" Text="{Binding Detail}" Style="{StaticResource SecondaryText}" Margin="12,0,8,0" VerticalAlignment="Center" TextTrimming="CharacterEllipsis" />)" },
            };
            return columns;
        }

        ColumnSpec const* FindColumn(std::wstring_view id)
        {
            for (auto const& column : Catalogue())
                if (id == column.Id) return &column;
            return nullptr;
        }

        std::wstring Replace(std::wstring text, std::wstring_view token, std::wstring_view with)
        {
            for (auto at = text.find(token); at != std::wstring::npos; at = text.find(token, at + with.size()))
                text.replace(at, token.size(), with);
            return text;
        }
    }

    std::vector<std::wstring> MainWindow::ShownColumns() const
    {
        // Known ids only, each once, in the order the user put them.
        std::vector<std::wstring> shown;
        for (auto const& id : m_settings.Columns)
            if (FindColumn(id) && std::find(shown.begin(), shown.end(), id) == shown.end())
                shown.push_back(id);
        return shown;
    }

    std::vector<std::wstring> MainWindow::FittedColumns() const
    {
        auto shown = ShownColumns();
        if (m_fitCount < shown.size()) shown.resize(m_fitCount);
        return shown;
    }

    void MainWindow::FitColumns()
    {
        // The chosen columns, in their order, until the window runs out:
        // the last ones go first, and come back as it widens. Name keeps
        // room for a name.
        double width = HeaderHost().ActualWidth();
        if (width <= 0) return;

        double room = width - 220;
        std::size_t fit = 0;
        for (auto const& id : ShownColumns())
        {
            double needed = ColumnWidth(id);
            if (room < needed) break;
            room -= needed;
            ++fit;
        }
        if (fit == m_fitCount || (m_fitCount == SIZE_MAX && fit == ShownColumns().size())) return;

        m_fitCount = fit;
        BuildHeader();
        Rebuild();
    }

    bool MainWindow::IsShown(SortColumn sort) const
    {
        if (sort == SortColumn::Name) return true;
        for (auto const& id : ShownColumns())
            if (FindColumn(id)->Sort == sort) return true;
        return false;
    }

    void MainWindow::SetColumns(std::vector<std::wstring> ids)
    {
        m_settings.Columns = std::move(ids);

        // Sorted by a column that has gone: by size on disk instead, or by
        // name if that has gone too.
        if (!IsShown(m_settings.Sort))
        {
            m_settings.Sort = IsShown(SortColumn::OnDisk) ? SortColumn::OnDisk : SortColumn::Name;
            m_settings.Descending = m_settings.Sort != SortColumn::Name;
        }

        SaveSettings();
        m_fitCount = SIZE_MAX;
        BuildHeader();
        FitColumns();
        Rebuild();
    }

    // ---- headings, and the row template that goes with them

    void MainWindow::BuildHeader()
    {
        auto shown = FittedColumns();

        auto host = HeaderHost();
        host.Children().Clear();
        host.ColumnDefinitions().Clear();
        m_sortGlyphs.clear();

        auto style = Application::Current().Resources().Lookup(box_value(L"ColumnHeader")).as<Style>();

        // The row template, built from the same list so the two can never
        // disagree about a width.
        std::wstring definitions = LR"(<ColumnDefinition Width="*" MinWidth="160" />)";
        std::wstring cells = NameCell;

        auto addHeading = [&](int index, wchar_t const* label, std::optional<SortColumn> sort, GridLength width,
                              double minWidth, bool right)
        {
            ColumnDefinition definition;
            definition.Width(width);
            if (minWidth > 0) definition.MinWidth(minWidth);
            host.ColumnDefinitions().Append(definition);

            TextBlock text;
            text.Text(Strings::Get(label));
            text.TextTrimming(TextTrimming::CharacterEllipsis);
            text.VerticalAlignment(VerticalAlignment::Center);

            FontIcon glyph;
            glyph.FontSize(10);
            glyph.VerticalAlignment(VerticalAlignment::Center);

            StackPanel content;
            content.Orientation(Orientation::Horizontal);
            content.Spacing(6);
            content.Children().Append(right ? UIElement(glyph) : UIElement(text));
            content.Children().Append(right ? UIElement(text) : UIElement(glyph));

            Button button;
            button.Style(style);
            button.Content(content);
            button.HorizontalContentAlignment(right ? HorizontalAlignment::Right : HorizontalAlignment::Left);
            Automation::AutomationProperties::SetName(button, Strings::Get(label));
            // A click sorts - by this column, or the other way round if it
            // already is - unless the mouse went down to drag the heading.
            button.Click([this, sort](auto&&, auto&&)
            {
                bool dragged = m_headerDragged;
                m_headerDragged = false;
                if (!dragged && sort) SortBy(*sort);
            });
            Grid::SetColumn(button, index);
            host.Children().Append(button);
            if (index == 0) m_nameHeading = button;

            if (sort) m_sortGlyphs.emplace_back(*sort, glyph);

            // Every column but Name can be dragged along the headings to
            // another place, as in Explorer.
            WireHeaderDrag(button, index);
        };

        addHeading(0, L"ColName", SortColumn::Name, GridLength{ 1, GridUnitType::Star }, 160, false);

        // Over the tick boxes, on a list's page: one box for all of them.
        m_headerTick = CheckBox{};
        m_headerTick.IsThreeState(false);
        m_headerTick.MinWidth(0);
        m_headerTick.Width(20);
        m_headerTick.Padding(ThicknessHelper::FromUniformLength(0));
        m_headerTick.Margin(ThicknessHelper::FromLengths(12, 0, 0, 0));
        m_headerTick.VerticalAlignment(VerticalAlignment::Center);
        m_headerTick.HorizontalAlignment(HorizontalAlignment::Left);
        ToolTipService::SetToolTip(m_headerTick, box_value(Strings::Get(L"SelectAll")));
        Automation::AutomationProperties::SetName(m_headerTick, Strings::Get(L"SelectAll"));
        m_headerTick.Click([this](auto&&, auto&&) { ToggleAllInList(); });
        host.Children().Append(m_headerTick);
        UpdateListBar();

        int index = 1;
        for (auto const& id : shown)
        {
            auto const& column = *FindColumn(id);
            double width = ColumnWidth(id);
            addHeading(index, column.Label, column.Sort, GridLength{ width, GridUnitType::Pixel }, 0, column.Right);
            AddColumnGrip(index, id);

            definitions += L"<ColumnDefinition Width=\"" + std::to_wstring(static_cast<int>(width)) + L"\" />";
            cells += Replace(column.Cell, L"$col$", std::to_wstring(index));
            ++index;
        }

        // Where a dragged heading would land.
        m_dropMarker = Border();
        m_dropMarker.Width(2);
        m_dropMarker.Height(24);
        m_dropMarker.CornerRadius(CornerRadiusHelper::FromUniformRadius(1));
        m_dropMarker.Background(Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).as<Media::Brush>());
        m_dropMarker.HorizontalAlignment(HorizontalAlignment::Left);
        m_dropMarker.VerticalAlignment(VerticalAlignment::Center);
        m_dropMarker.Visibility(Visibility::Collapsed);
        m_dropMarker.IsHitTestVisible(false);
        Grid::SetColumnSpan(m_dropMarker, static_cast<int>(host.ColumnDefinitions().Size()));
        host.Children().Append(m_dropMarker);

        UpdateHeaderGlyphs();

        std::wstring xaml =
            LR"(<DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                              xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">
                    <Grid Height="34" Opacity="{Binding TextOpacity}" Background="Transparent">
                        <Grid.ColumnDefinitions>)" + definitions + LR"(</Grid.ColumnDefinitions>)" + cells + LR"(
                    </Grid>
                </DataTemplate>)";
        FolderList().ItemTemplate(Markup::XamlReader::Load(xaml).as<DataTemplate>());
    }

    double MainWindow::ColumnWidth(std::wstring const& id) const
    {
        if (auto it = m_settings.ColumnWidths.find(id); it != m_settings.ColumnWidths.end()) return it->second;
        auto column = FindColumn(id);
        if (!column) return 100;

        // Wide enough for its heading in this language - "Størrelse på disk"
        // is longer than "Size on disk" - with the sort arrow and the
        // heading's padding (ColumnHeader in App.xaml).
        TextBlock heading;
        heading.FontSize(12);
        heading.Text(Strings::Get(column->Label));
        heading.Measure({ std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity() });
        double needed = std::ceil(heading.DesiredSize().Width) + 6 + 10 + 16 + 4;
        return std::max(column->Width, needed);
    }

    void MainWindow::AddColumnGrip(int index, std::wstring const& id)
    {
        using namespace Microsoft::UI::Xaml::Input;

        // Narrower than this, a column says nothing.
        static constexpr double MinWidth = 40;
        // Name keeps the room FitColumns() keeps for it.
        static constexpr double NameRoom = 220;

        // On the column's left edge, the line between it and the one before:
        // Name takes up the rest of the row, so the columns sit against the
        // right edge, and this edge is the one that can follow the mouse.
        Border line;
        line.Width(1);
        line.Height(16);
        line.HorizontalAlignment(HorizontalAlignment::Left);
        line.VerticalAlignment(VerticalAlignment::Center);
        line.Background(Application::Current().Resources().Lookup(box_value(L"ControlStrongStrokeColorDefaultBrush")).as<Media::Brush>());
        line.Opacity(0);

        Border grip;
        grip.Width(8);
        grip.HorizontalAlignment(HorizontalAlignment::Left);
        grip.Background(Media::SolidColorBrush(Windows::UI::Colors::Transparent()));
        grip.Child(line);
        Grid::SetColumn(grip, index);
        Canvas::SetZIndex(grip, 5);
        if (auto cursor = grip.try_as<IUIElementProtected>())
            cursor.ProtectedCursor(Microsoft::UI::Input::InputSystemCursor::Create(Microsoft::UI::Input::InputSystemCursorShape::SizeWestEast));
        HeaderHost().Children().Append(grip);

        grip.PointerEntered([line](auto&&, auto&&) { line.Opacity(1); });
        grip.PointerExited([this, line, index](auto&&, auto&&)
        {
            if (m_columnResize.Index != index) line.Opacity(0);
        });

        grip.PointerPressed([this, grip, index](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e)
        {
            auto point = e.GetCurrentPoint(HeaderHost());
            if (!point.Properties().IsLeftButtonPressed()) return;
            auto columns = HeaderHost().ColumnDefinitions();
            double width = columns.GetAt(index).ActualWidth();
            double name = columns.GetAt(0).ActualWidth();
            m_columnResize = { index, point.Position().X, width, width + std::max(0.0, name - NameRoom), false };
            grip.CapturePointer(e.Pointer());
            e.Handled(true);
        });

        grip.PointerMoved([this, index, id](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e)
        {
            if (m_columnResize.Index != index) return;
            double x = e.GetCurrentPoint(HeaderHost()).Position().X;
            // Left widens: the edge goes with the mouse.
            double width = std::clamp(m_columnResize.StartWidth - (x - m_columnResize.StartX), MinWidth,
                                      std::max(MinWidth, m_columnResize.MaxWidth));
            width = std::round(width);
            m_columnResize.Moved = true;
            m_settings.ColumnWidths[id] = width;
            SetColumnWidth(index, width);
            e.Handled(true);
        });

        auto finish = [this, grip, line, index](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e)
        {
            if (m_columnResize.Index != index) return;
            bool moved = m_columnResize.Moved;
            m_columnResize = ColumnResize{};
            grip.ReleasePointerCaptures();
            line.Opacity(0);
            e.Handled(true);
            if (!moved) return;
            // Kept, and the row template made with it - not from inside the
            // grip's own event: the headings are rebuilt.
            DispatcherQueue().TryEnqueue([weak = get_weak()]
            {
                if (auto self = weak.get()) self->SetColumns(self->m_settings.Columns);
            });
        };
        grip.PointerReleased(finish);
        grip.PointerCaptureLost(finish);

        // Twice on the edge: the column at its own width again.
        grip.DoubleTapped([this, id](auto&&, DoubleTappedRoutedEventArgs const& e)
        {
            e.Handled(true);
            if (!m_settings.ColumnWidths.erase(id)) return;
            DispatcherQueue().TryEnqueue([weak = get_weak()]
            {
                if (auto self = weak.get()) self->SetColumns(self->m_settings.Columns);
            });
        });
    }

    void MainWindow::SetColumnWidth(int index, double width)
    {
        GridLength length{ width, GridUnitType::Pixel };
        auto columns = HeaderHost().ColumnDefinitions();
        if (index < static_cast<int>(columns.Size())) columns.GetAt(index).Width(length);

        // The rows on screen; the others are made from the template, which
        // gets the width when the drag ends.
        auto panel = FolderList().ItemsPanelRoot();
        if (!panel) return;
        for (auto const& child : panel.Children())
        {
            auto item = child.try_as<ListViewItem>();
            auto grid = item ? item.ContentTemplateRoot().try_as<Grid>() : nullptr;
            if (grid && index < static_cast<int>(grid.ColumnDefinitions().Size()))
                grid.ColumnDefinitions().GetAt(index).Width(length);
        }
    }

    int MainWindow::HeaderTargetAt(double x)
    {
        // The column under the pointer, Name aside: the one the dragged
        // column would take the place of.
        auto columns = HeaderHost().ColumnDefinitions();
        int count = static_cast<int>(columns.Size());
        double left = 0;
        int target = 1;
        for (int c = 0; c < count; ++c)
        {
            if (c >= 1 && x >= left) target = c;
            left += columns.GetAt(c).ActualWidth();
        }
        return std::clamp(target, 1, std::max(1, count - 1));
    }

    void MainWindow::WireHeaderDrag(Button const& button, int index)
    {
        using namespace Microsoft::UI::Xaml::Input;

        // Far enough to be a drag rather than a click.
        constexpr double DragDistance = 6;

        // A button keeps its pointer events to itself: these listen to the
        // handled ones too.
        button.AddHandler(UIElement::PointerPressedEvent(), box_value(PointerEventHandler(
            [this, index](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e)
            {
                auto point = e.GetCurrentPoint(HeaderHost());
                if (!point.Properties().IsLeftButtonPressed()) return;
                m_headerDragged = false;
                m_headerDrag = { index, point.Position().X, false, index };
            })), true);

        // Name stays first: it carries the tree's indent and chevrons.
        bool movable = index > 0;

        button.AddHandler(UIElement::PointerMovedEvent(), box_value(PointerEventHandler(
            [this, index, button, movable](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e)
            {
                if (!movable || m_headerDrag.From != index) return;
                double x = e.GetCurrentPoint(HeaderHost()).Position().X;
                double dx = x - m_headerDrag.StartX;

                if (!m_headerDrag.Active)
                {
                    if (std::abs(dx) < DragDistance) return;
                    m_headerDrag.Active = true;
                    m_headerDragged = true;
                    button.Opacity(0.7);
                    Canvas::SetZIndex(button, 10);
                }

                Media::TranslateTransform shift;
                shift.X(dx);
                button.RenderTransform(shift);

                // The marker on the edge of the target the column would land on.
                int target = HeaderTargetAt(x);
                auto columns = HeaderHost().ColumnDefinitions();
                double left = 0;
                for (int c = 0; c < target; ++c) left += columns.GetAt(c).ActualWidth();
                double edge = target > m_headerDrag.From ? left + columns.GetAt(target).ActualWidth() : left;

                m_headerDrag.To = target;
                m_dropMarker.Margin(ThicknessHelper::FromLengths(std::max(0.0, edge - 1), 0, 0, 0));
                m_dropMarker.Visibility(target == m_headerDrag.From ? Visibility::Collapsed : Visibility::Visible);
            })), true);

        auto reset = [this, button]
        {
            button.RenderTransform(nullptr);
            button.Opacity(1);
            Canvas::SetZIndex(button, 0);
            m_dropMarker.Visibility(Visibility::Collapsed);
            m_headerDrag = HeaderDrag{};
        };

        // The drag ends: the column moves to where the marker was. Called
        // from whichever comes first - the button lets go of the mouse
        // itself as it is released, so capture-lost can come before release.
        auto finish = [this, index, reset](bool drop)
        {
            if (m_headerDrag.From != index) return;
            bool active = m_headerDrag.Active;
            int from = m_headerDrag.From;
            int to = m_headerDrag.To;
            reset();
            if (!active)
            {
                // A click: the button's own Click sorts.
                m_headerDragged = false;
                return;
            }

            // The click the button raises next is the drag's end, not a sort;
            // after that, the keyboard sorts again.
            DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak = get_weak()]
            {
                if (auto self = weak.get()) self->m_headerDragged = false;
            });
            if (!drop || to == from) return;

            // The headings after Name are the shown columns, in order;
            // the ones the window has no room for come after them.
            auto ids = ShownColumns();
            auto a = static_cast<std::size_t>(from - 1);
            auto b = static_cast<std::size_t>(to - 1);
            if (a >= ids.size() || b >= ids.size()) return;
            auto id = ids[a];
            ids.erase(ids.begin() + static_cast<std::ptrdiff_t>(a));
            ids.insert(ids.begin() + static_cast<std::ptrdiff_t>(b), id);

            // Not from inside the button's own event: the headings are rebuilt.
            DispatcherQueue().TryEnqueue([weak = get_weak(), ids = std::move(ids)]() mutable
            {
                if (auto self = weak.get()) self->SetColumns(std::move(ids));
            });
        };

        button.AddHandler(UIElement::PointerReleasedEvent(), box_value(PointerEventHandler(
            [finish](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&) { finish(true); })), true);

        // Lost while the button is still held - another window took the
        // mouse - nothing moves; lost because it was let go, the drop counts.
        auto lost = [finish](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&)
        {
            finish((GetKeyState(VK_LBUTTON) & 0x8000) == 0);
        };
        button.AddHandler(UIElement::PointerCaptureLostEvent(), box_value(PointerEventHandler(lost)), true);
        button.AddHandler(UIElement::PointerCanceledEvent(), box_value(PointerEventHandler(
            [finish](Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&) { finish(false); })), true);
    }

    void MainWindow::ShowColumnMenu(UIElement const& target, Windows::Foundation::Point const& at)
    {
        // A tick for each column, as Explorer's heading menu has.
        MenuFlyout menu;
        auto shown = ShownColumns();
        for (auto const& column : Catalogue())
        {
            ToggleMenuFlyoutItem item;
            item.Text(Strings::Get(column.Label));
            std::wstring id = column.Id;
            item.IsChecked(std::find(shown.begin(), shown.end(), id) != shown.end());
            item.Click([this, id](auto&&, auto&&)
            {
                auto ids = ShownColumns();
                if (auto it = std::find(ids.begin(), ids.end(), id); it != ids.end())
                {
                    ids.erase(it);
                }
                else
                {
                    // Back where the catalogue keeps it, among those shown.
                    auto rank = [](std::wstring const& x) { return FindColumn(x) - Catalogue().data(); };
                    auto at = std::find_if(ids.begin(), ids.end(), [&](std::wstring const& x) { return rank(x) > rank(id); });
                    ids.insert(at, id);
                }
                SetColumns(std::move(ids));
            });
            menu.Items().Append(item);
        }

        menu.Items().Append(MenuFlyoutSeparator());
        MenuFlyoutItem choose;
        choose.Text(Strings::Get(L"ChooseColumns"));
        choose.Click([this](auto&&, auto&&) { ChooseColumnsAsync(); });
        menu.Items().Append(choose);

        Primitives::FlyoutShowOptions options;
        options.Position(at);
        menu.ShowAt(target, options);
    }

    fire_and_forget MainWindow::ChooseColumnsAsync()
    {
        auto strong = get_strong();

        // Every column, the shown ones first in their order, the rest after
        // in the catalogue's; ticked or not, and dragged into place.
        auto shown = ShownColumns();
        std::vector<std::wstring> order = shown;
        for (auto const& column : Catalogue())
            if (std::find(order.begin(), order.end(), column.Id) == order.end()) order.push_back(column.Id);

        auto items = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
        for (auto const& id : order)
        {
            // The tick box, then arrows to move it, as Explorer's own
            // "Choose Details" has: drag and drop inside a dialog is not
            // something every Windows can do.
            CheckBox box;
            box.Content(box_value(Strings::Get(FindColumn(id)->Label)));
            box.IsChecked(std::find(shown.begin(), shown.end(), id) != shown.end());

            Grid row;
            row.Tag(box_value(id));
            for (auto width : { GridLengthHelper::Auto(), GridLength{ 1, GridUnitType::Star }, GridLengthHelper::Auto(),
                                GridLengthHelper::Auto() })
            {
                ColumnDefinition column;
                column.Width(width);
                row.ColumnDefinitions().Append(column);
            }
            row.Children().Append(box);

            auto arrow = [&](wchar_t const* glyph, wchar_t const* name, int column, int step)
            {
                Button button;
                button.Style(Application::Current().Resources().Lookup(box_value(L"ToolButton")).as<Style>());
                FontIcon icon;
                icon.Glyph(glyph);
                icon.FontSize(12);
                button.Content(icon);
                Automation::AutomationProperties::SetName(button, Strings::Get(name));
                ToolTipService::SetToolTip(button, box_value(Strings::Get(name)));
                Grid::SetColumn(button, column);
                button.Click([items, row, step](auto&&, auto&&)
                {
                    uint32_t from = 0;
                    if (!items.IndexOf(row, from)) return;
                    int to = static_cast<int>(from) + step;
                    if (to < 0 || to >= static_cast<int>(items.Size())) return;
                    items.RemoveAt(from);
                    items.InsertAt(static_cast<uint32_t>(to), row);
                });
                row.Children().Append(button);
            };
            arrow(L"", L"MoveUp", 2, -1);
            arrow(L"", L"MoveDown", 3, +1);

            items.Append(row);
        }

        ListView list;
        list.ItemsSource(items);
        list.SelectionMode(ListViewSelectionMode::None);
        list.CanReorderItems(true);
        list.CanDragItems(true);
        list.AllowDrop(true);
        list.MaxHeight(360);
        list.ItemContainerStyle([]
        {
            Style style{ xaml_typename<ListViewItem>() };
            style.Setters().Append(Setter(Control::HorizontalContentAlignmentProperty(), box_value(HorizontalAlignment::Stretch)));
            return style;
        }());

        // Alt+Up and Alt+Down move the focused column, for the keyboard.
        list.KeyDown([items](Windows::Foundation::IInspectable const& sender, Input::KeyRoutedEventArgs const& e)
        {
            bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            auto key = e.Key();
            if (!alt || (key != Windows::System::VirtualKey::Up && key != Windows::System::VirtualKey::Down)) return;

            auto list = sender.as<ListView>();
            auto focused = Input::FocusManager::GetFocusedElement(list.XamlRoot()).try_as<DependencyObject>();
            for (; focused && !focused.try_as<ListViewItem>(); focused = Media::VisualTreeHelper::GetParent(focused)) {}
            if (!focused) return;

            int from = list.IndexFromContainer(focused);
            int to = from + (key == Windows::System::VirtualKey::Up ? -1 : 1);
            if (from < 0 || to < 0 || to >= static_cast<int>(items.Size())) return;

            auto item = items.GetAt(from);
            items.RemoveAt(from);
            items.InsertAt(to, item);
            list.UpdateLayout();
            if (auto container = list.ContainerFromIndex(to).try_as<Control>())
                container.Focus(FocusState::Keyboard);
            e.Handled(true);
        });

        TextBlock hint;
        hint.Text(Strings::Get(L"ColumnsHint"));
        hint.TextWrapping(TextWrapping::Wrap);
        hint.Margin(ThicknessHelper::FromLengths(0, 0, 0, 12));

        StackPanel body;
        body.Children().Append(hint);
        body.Children().Append(list);

        ContentDialog dialog;
        dialog.Style(Application::Current().Resources().Lookup(box_value(L"DefaultContentDialogStyle")).as<Style>());
        dialog.XamlRoot(Root().XamlRoot());
        dialog.Title(box_value(Strings::Get(L"ColumnsTitle")));
        dialog.Content(body);
        dialog.PrimaryButtonText(Strings::Get(L"OK"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);

        if (co_await dialog.ShowAsync() != ContentDialogResult::Primary) co_return;

        std::vector<std::wstring> ids;
        for (auto const& item : items)
        {
            auto row = item.as<Grid>();
            auto box = row.Children().GetAt(0).as<CheckBox>();
            if (box.IsChecked() && box.IsChecked().Value())
                ids.push_back(std::wstring(unbox_value<hstring>(row.Tag())));
        }
        SetColumns(std::move(ids));
    }

    void MainWindow::UpdateHeaderGlyphs()
    {
        for (auto& [column, glyph] : m_sortGlyphs)
        {
            bool active = column == m_settings.Sort;
            glyph.Glyph(active ? (m_settings.Descending ? L"" : L"") : L"");
            glyph.Visibility(active ? Visibility::Visible : Visibility::Collapsed);
        }
    }

    void MainWindow::SortBy(SortColumn column)
    {
        if (m_settings.Sort == column)
        {
            m_settings.Descending = !m_settings.Descending;
        }
        else
        {
            m_settings.Sort = column;
            // Sizes and dates read largest and newest first; names A to Z.
            m_settings.Descending = column != SortColumn::Name;
        }
        UpdateHeaderGlyphs();
        Rebuild();
    }

    // ---- rows

    void MainWindow::ScheduleRebuild()
    {
        m_rebuildTimer.Stop();
        m_rebuildTimer.Start();
    }

    void MainWindow::Rebuild()
    {
        m_rebuildTimer.Stop();
        if (m_closed || (!m_current && !m_list)) return;

        double start = ::FileSize::Trace::NowMs();
        if (!m_list && !m_settings.FlatList) AutoExpand();
        auto rows = m_list ? BuildListRows() : m_settings.FlatList ? BuildFlatRows() : BuildFolderRows();
        double built = ::FileSize::Trace::NowMs();
        // New rows come unticked: their ticks from the selection.
        ApplyRows(FolderList(), m_folderRows, std::move(rows));
        TickSelectedRows();
        double applied = ::FileSize::Trace::NowMs();

        // Something to show (RevealInTable): in view once its row is there.
        if (!m_scrollTo.empty())
        {
            auto target = std::find_if(m_folderRows.begin(), m_folderRows.end(),
                                       [&](auto const& r) { return Core::SameName(r->Data().Path, m_scrollTo); });
            if (target != m_folderRows.end())
            {
                FolderList().ScrollIntoView(**target, ScrollIntoViewAlignment::Leading);
                m_scrollTo.clear();
            }
        }
        UpdateEmptyState(!m_folderRows.empty());
        UpdateCrumbs();
        UpdateCommands();
        UpdateWorthBar();

        if (::FileSize::Trace::Enabled())
        {
            wchar_t line[160]{};
            swprintf_s(line, L"rebuild: %zu rows, build %.1f ms, apply %.1f ms, rest %.1f ms", m_folderRows.size(),
                       built - start, applied - built, ::FileSize::Trace::NowMs() - applied);
            ::FileSize::Trace::Log(line);
        }
    }

    std::vector<RowData> MainWindow::BuildFolderRows()
    {
        std::vector<RowData> rows;
        auto& drive = *m_current;

        drive.Model->Read([&](Core::DirTree const* tree)
        {
            if (!tree) return;

            Core::NodeId top = tree->Find(drive.ViewRoot);
            if (top == Core::NoNode)
            {
                // The folder being looked at is gone: back to the drive.
                top = tree->Root();
                drive.ViewRoot = tree->RootPath();
            }

            auto shownColumns = FittedColumns();
            bool typeShown = std::find(shownColumns.begin(), shownColumns.end(), L"type") != shownColumns.end();

            // A folder's rows, then each open subfolder's under it.
            std::function<void(Core::NodeId, int)> add = [&](Core::NodeId folder, int depth)
            {
                auto const& parent = (*tree)[folder];
                auto folderPath = tree->PathOf(folder);
                std::uint64_t whole = parent.Total.OnDisk;

                std::vector<Entry> entries;
                std::vector<FileInfo> const* files = nullptr;
                if (EnsureFiles(folderPath)) files = &m_files[Lower(folderPath)];
                entries.reserve(64 + (files ? files->size() : 0));

                for (Core::NodeId child : tree->Children(folder))
                {
                    auto const& node = (*tree)[child];
                    entries.push_back({ RowKind::Folder, tree->Name(child), node.Total.OnDisk, node.Total.Size,
                                        node.Total.Files, node.Total.Folders, node.Modified, child });
                }
                if (files)
                {
                    for (std::size_t i = 0; i < files->size(); ++i)
                    {
                        auto const& file = (*files)[i];
                        entries.push_back({ RowKind::File, file.Name, file.OnDisk, file.Size, 0, 0, file.Modified,
                                            static_cast<Core::NodeId>(i) });
                    }
                }

                // The filter: matching names, and the folders opened in place,
                // so what matches inside them shows too.
                if (!m_filter.empty())
                {
                    std::erase_if(entries, [&](Entry const& entry)
                    {
                        if (Matches(entry.Name)) return false;
                        return !(entry.Kind == RowKind::Folder &&
                                 drive.Expanded.contains(Core::JoinPath(folderPath, entry.Name)));
                    });
                }

                // Type names only when they are shown or sorted by: a lookup
                // per file is cheap, but not free for 50,000.
                bool typed = typeShown || m_settings.Sort == SortColumn::Type;
                if (typed)
                {
                    for (auto& entry : entries)
                        entry.Type = entry.Kind == RowKind::Folder ? &WinShell::FolderTypeName()
                                                                   : &WinShell::TypeName(Core::ExtensionOf(entry.Name));
                }

                bool all = drive.ShowAll.contains(folderPath);
                std::size_t shown = all ? entries.size() : std::min(entries.size(), RowLimit);
                // Only the rows shown need their order: for a folder of
                // 50,000 a partial sort is far quicker than a whole one.
                std::partial_sort(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(shown), entries.end(),
                                  EntryOrder{ m_settings.Sort, m_settings.Descending });

                for (std::size_t i = 0; i < shown; ++i)
                {
                    auto const& entry = entries[i];
                    RowData row;
                    row.Kind = entry.Kind;
                    row.Name = entry.Name;
                    row.Path = Core::JoinPath(folderPath, row.Name);
                    row.Key = row.Path;
                    row.Depth = depth;
                    row.OnDiskBytes = entry.OnDisk;
                    row.SizeBytes = entry.Size;
                    row.FileCount = entry.Files;
                    row.FolderCount = entry.Folders;
                    row.ModifiedTime = entry.Modified;
                    row.OnDisk = Format::Bytes(entry.OnDisk);
                    row.Size = Format::Bytes(entry.Size);
                    row.Share = ShareOf(entry.OnDisk, whole);
                    row.ShareText = Format::Percent(row.Share);
                    row.Modified = Format::DateTime(entry.Modified);
                    if (entry.Type) row.Detail = *entry.Type;

                    // Worth deleting: why, or how much inside.
                    NoteWorth(row);

                    if (entry.Kind == RowKind::File)
                    {
                        row.Glyph = FileGlyph;
                        rows.push_back(std::move(row));
                        continue;
                    }

                    auto const& node = (*tree)[entry.Id];
                    bool link = node.Flags & Core::NodeFlags::Link;
                    bool denied = node.Flags & Core::NodeFlags::NoAccess;
                    row.Glyph = link ? LinkGlyph : FolderGlyph;
                    row.CanExpand = !link && (node.FirstChild != Core::NoNode || node.Own.Files > 0);
                    row.Expanded = row.CanExpand && drive.Expanded.contains(row.Path);
                    row.Files = link ? Strings::Get(L"Link") : denied ? Strings::Get(L"NoAccess") : Format::Count(entry.Files);
                    row.Folders = link || denied ? L"" : Format::Count(entry.Folders);
                    row.Dim = link || denied;

                    bool open = row.Expanded;
                    rows.push_back(std::move(row));
                    if (open) add(entry.Id, depth + 1);
                }

                if (shown < entries.size())
                {
                    RowData more;
                    more.Kind = RowKind::More;
                    more.Path = folderPath;
                    more.Key = L"more:" + folderPath;
                    more.Depth = depth;
                    more.Glyph = MoreGlyph;
                    std::uint64_t rest = 0;
                    for (std::size_t i = shown; i < entries.size(); ++i) rest += entries[i].OnDisk;
                    more.Name = Strings::Format(L"MoreItems", { Format::Count(entries.size() - shown), Format::Bytes(rest) });
                    more.OnDiskBytes = rest;
                    more.Dim = true;
                    rows.push_back(std::move(more));
                }
            };

            add(top, 0);
        });

        return rows;
    }

    bool MainWindow::Matches(std::wstring_view name) const
    {
        if (m_filter.empty()) return true;

        // ".mp4" and "*.mp4" are the extension; anything else is part of
        // the name, ignoring case.
        std::wstring_view filter = m_filter;
        if (filter.starts_with(L"*.")) filter.remove_prefix(1);
        if (filter.size() > 1 && filter.front() == L'.' && filter.find_first_of(L" \\/*?") == std::wstring_view::npos)
            return name.size() >= filter.size() && Core::SameName(name.substr(name.size() - filter.size()), filter);

        return FindStringOrdinal(FIND_FROMSTART, name.data(), static_cast<int>(name.size()), m_filter.data(),
                                 static_cast<int>(m_filter.size()), TRUE) >= 0;
    }

    void MainWindow::AutoExpand()
    {
        // A first look at a drive opens the way to where the space went:
        // the largest folder, and on down while one folder holds most of
        // its parent.
        if (!m_current || m_current->AutoExpanded) return;
        auto status = m_current->Model->Status();
        if (!status.HasTree || status.Live || status.Loading) return;

        auto& drive = *m_current;
        drive.AutoExpanded = true;
        if (!drive.Expanded.empty()) return;

        drive.Model->Read([&](Core::DirTree const* tree)
        {
            Core::NodeId at = tree->Find(drive.ViewRoot);
            for (int depth = 0; at != Core::NoNode && depth < 5; ++depth)
            {
                Core::NodeId largest = Core::NoNode;
                for (Core::NodeId child : tree->Children(at))
                {
                    if ((*tree)[child].Flags & Core::NodeFlags::Link) continue;
                    if (largest == Core::NoNode || (*tree)[child].Total.OnDisk > (*tree)[largest].Total.OnDisk)
                        largest = child;
                }
                if (largest == Core::NoNode || (*tree)[largest].Total.OnDisk == 0) break;
                if (depth > 0 && (*tree)[largest].Total.OnDisk * 2 < (*tree)[at].Total.OnDisk) break;

                drive.Expanded.insert(tree->PathOf(largest));
                at = largest;
            }
        });
    }

    std::vector<RowData> MainWindow::BuildFlatRows()
    {
        std::vector<RowData> rows;
        auto& drive = *m_current;

        std::wstring viewPath;
        std::uint64_t whole = 0;
        std::vector<FlatFile> fromTree;
        std::vector<FlatFile> const* files = nullptr;
        bool largestOnly = false;

        drive.Model->Read([&](Core::DirTree const* tree)
        {
            if (!tree) return;
            Core::NodeId top = tree->Find(drive.ViewRoot);
            if (top == Core::NoNode)
            {
                top = tree->Root();
                drive.ViewRoot = tree->RootPath();
            }
            viewPath = tree->PathOf(top);
            whole = (*tree)[top].Total.OnDisk;

            // A small folder is read whole, every file; a big one would take
            // too long, and gets the scan's list of the drive's largest files
            // instead - which, for a big folder, is the part that matters.
            constexpr std::uint64_t ReadWholeUpTo = 3000;
            auto key = Lower(viewPath);
            if ((*tree)[top].Total.Folders <= ReadWholeUpTo)
            {
                if (auto it = m_flatFiles.find(key); it != m_flatFiles.end())
                {
                    files = &it->second;
                    return;
                }
                if (!m_flatLoading.contains(key))
                {
                    std::vector<std::wstring> folders;
                    std::vector<Core::NodeId> stack{ top };
                    while (!stack.empty())
                    {
                        Core::NodeId id = stack.back();
                        stack.pop_back();
                        if ((*tree)[id].Flags & Core::NodeFlags::Link) continue;
                        folders.push_back(tree->PathOf(id));
                        for (Core::NodeId child : tree->Children(id)) stack.push_back(child);
                    }
                    m_flatLoading.insert(key);
                    LoadFlatAsync(key, std::move(folders));
                }
            }
            else
            {
                largestOnly = true;
            }

            // Until the whole folder is read, or for good on a big one.
            for (auto const& file : tree->TopFiles())
                if (tree->IsUnder(file.Folder, top))
                    fromTree.push_back({ Core::JoinPath(tree->PathOf(file.Folder), file.Name), file.Size, file.OnDisk,
                                         file.Modified });
            files = &fromTree;
        });
        if (!files) return rows;

        // Named by where they are under the open folder: "Videos\clip.mp4".
        std::size_t prefix = viewPath.size() + (viewPath.empty() || viewPath.back() == L'\\' ? 0 : 1);
        auto shownColumns = FittedColumns();
        bool typed = m_settings.Sort == SortColumn::Type ||
                     std::find(shownColumns.begin(), shownColumns.end(), L"type") != shownColumns.end();

        std::vector<Entry> entries;
        entries.reserve(files->size());
        for (std::size_t i = 0; i < files->size(); ++i)
        {
            auto const& file = (*files)[i];
            std::wstring_view relative = std::wstring_view(file.Path).substr(std::min(prefix, file.Path.size()));
            std::wstring_view leaf = relative.substr(relative.find_last_of(L'\\') + 1);
            if (!Matches(leaf)) continue;

            Entry entry{ RowKind::File, relative, file.OnDisk, file.Size, 0, 0, file.Modified, static_cast<Core::NodeId>(i) };
            if (typed) entry.Type = &WinShell::TypeName(Core::ExtensionOf(leaf));
            entries.push_back(entry);
        }

        bool all = drive.ShowAll.contains(L"flat:" + viewPath);
        std::size_t shown = all ? entries.size() : std::min(entries.size(), RowLimit);
        std::partial_sort(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(shown), entries.end(),
                          EntryOrder{ m_settings.Sort, m_settings.Descending });

        for (std::size_t i = 0; i < shown; ++i)
        {
            auto const& entry = entries[i];
            auto const& file = (*files)[entry.Id];
            RowData row;
            row.Kind = RowKind::File;
            row.Name = entry.Name;
            row.Path = file.Path;
            row.Key = file.Path;
            row.Glyph = FileGlyph;
            row.OnDiskBytes = file.OnDisk;
            row.SizeBytes = file.Size;
            row.ModifiedTime = file.Modified;
            row.OnDisk = Format::Bytes(file.OnDisk);
            row.Size = Format::Bytes(file.Size);
            row.Share = ShareOf(file.OnDisk, whole);
            row.ShareText = Format::Percent(row.Share);
            row.Modified = Format::DateTime(file.Modified);
            if (entry.Type) row.Detail = *entry.Type;
            NoteWorth(row);
            rows.push_back(std::move(row));
        }

        if (shown < entries.size() || largestOnly)
        {
            RowData more;
            more.Kind = RowKind::More;
            more.Path = L"flat:" + viewPath;
            more.Key = L"more:flat:" + viewPath;
            more.Glyph = MoreGlyph;
            more.Dim = true;
            if (shown < entries.size())
            {
                std::uint64_t rest = 0;
                for (std::size_t i = shown; i < entries.size(); ++i) rest += entries[i].OnDisk;
                more.Name = Strings::Format(L"MoreItems", { Format::Count(entries.size() - shown), Format::Bytes(rest) });
                more.OnDiskBytes = rest;
            }
            else
            {
                // A big folder's list is its share of the drive's largest
                // files, and says so.
                more.Kind = RowKind::Type;   // nothing to open
                more.Key = L"note:flat:" + viewPath;
                more.Name = Strings::Format(L"FlatLargestOnly", { Format::Count(Core::DirTree::TopFileLimit) });
            }
            rows.push_back(std::move(more));
        }

        return rows;
    }

    fire_and_forget MainWindow::LoadFlatAsync(std::wstring key, std::vector<std::wstring> folders)
    {
        auto weak = get_weak();
        auto queue = DispatcherQueue();

        co_await resume_background();

        std::vector<FlatFile> files;
        for (auto const& folder : folders)
        {
            Core::EnumerateFolder(folder, [&](Core::Entry const& entry)
            {
                if (entry.IsFolder()) return;
                files.push_back({ Core::JoinPath(folder, entry.Name), entry.Size, entry.OnDisk, entry.Modified });
            });
        }

        co_await wil::resume_foreground(queue);
        auto self = weak.get();
        if (!self || self->m_closed) co_return;
        if (!self->m_flatLoading.erase(key)) co_return;
        self->m_flatFiles[key] = std::move(files);
        self->ScheduleRebuild();
    }

    void MainWindow::ApplyRows(ListView const& list, std::vector<com_ptr<Row>>& mirror, std::vector<RowData> rows)
    {
        // Edits rather than a new list, so the scroll position, the
        // selection and the focus survive a live update.
        auto items = list.Items();

        std::unordered_set<std::wstring> wanted;
        for (auto const& row : rows) wanted.insert(row.Key);

        std::unordered_map<std::wstring, com_ptr<Row>> existing;
        for (auto const& row : mirror) existing.emplace(row->Data().Key, row);

        // Many new rows at once - "show all" on a big folder - go in as one
        // reset: one by one, every insert is a round of the list's own work.
        std::size_t added = 0;
        for (auto const& row : rows)
            if (!existing.contains(row.Key)) ++added;

        // Rows trading places - sizes growing during a scan - are as costly:
        // each move is a removal and an insertion.
        std::size_t moved = 0;
        {
            std::vector<std::wstring const*> before, after;
            for (auto const& row : mirror)
                if (wanted.contains(row->Data().Key)) before.push_back(&row->Data().Key);
            for (auto const& row : rows)
                if (existing.contains(row.Key)) after.push_back(&row.Key);
            for (std::size_t i = 0; i < std::min(before.size(), after.size()); ++i)
                if (*before[i] != *after[i]) ++moved;
        }

        if (added > 300 || moved > 24)
        {
            std::vector<Windows::Foundation::IInspectable> all;
            std::vector<com_ptr<Row>> next;
            all.reserve(rows.size());
            next.reserve(rows.size());
            for (auto& data : rows)
            {
                auto it = existing.find(data.Key);
                com_ptr<Row> row = it != existing.end() ? it->second : make_self<Row>();
                row->Assign(std::move(data));
                all.push_back(*row);
                next.push_back(row);
            }
            items.ReplaceAll(all);
            mirror = std::move(next);
            return;
        }

        for (std::size_t i = mirror.size(); i-- > 0;)
        {
            if (wanted.contains(mirror[i]->Data().Key)) continue;
            existing.erase(mirror[i]->Data().Key);
            items.RemoveAt(static_cast<uint32_t>(i));
            mirror.erase(mirror.begin() + static_cast<std::ptrdiff_t>(i));
        }

        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            if (i < mirror.size() && mirror[i]->Data().Key == rows[i].Key)
            {
                mirror[i]->Assign(std::move(rows[i]));
                continue;
            }

            // Only a row already in the list needs looking for.
            auto found = mirror.end();
            if (existing.contains(rows[i].Key))
                found = std::find_if(mirror.begin() + static_cast<std::ptrdiff_t>(std::min(i, mirror.size())), mirror.end(),
                                     [&](com_ptr<Row> const& r) { return r->Data().Key == rows[i].Key; });
            com_ptr<Row> row;
            if (found != mirror.end())
            {
                auto from = static_cast<std::size_t>(found - mirror.begin());
                row = *found;
                mirror.erase(found);
                items.RemoveAt(static_cast<uint32_t>(from));
            }
            else
            {
                row = make_self<Row>();
            }
            row->Assign(std::move(rows[i]));
            mirror.insert(mirror.begin() + static_cast<std::ptrdiff_t>(i), row);
            items.InsertAt(static_cast<uint32_t>(i), *row);
        }
    }

    void MainWindow::UpdateCrumbs()
    {
        std::vector<std::wstring> paths;
        std::vector<std::wstring> labels;
        if (m_list && !m_list->Scope.empty())
        {
            // What is worth deleting in a folder: under the folder, which
            // the back button goes back to.
            paths.push_back(m_list->Scope);
            auto entry = FindDrive(m_list->Scope.substr(0, 3));
            bool root = entry && Core::SameName(m_list->Scope, entry->Info.Root);
            labels.push_back(root ? entry->Info.Name : m_list->Scope.substr(m_list->Scope.find_last_of(L'\\') + 1));
            paths.push_back(L"worth:");
            labels.push_back(Strings::Get(L"WorthTitle"));
        }
        else if (m_list)
        {
            // A list's page: its name, and nowhere to go up to.
            paths.push_back(L"list:" + std::to_wstring(m_list->Kind));
            labels.push_back(ListTitle(m_list->Kind));
        }
        else if (m_current)
        {
            auto const& root = m_current->Info.Root;
            for (std::wstring at = m_current->ViewRoot; !at.empty();)
            {
                paths.insert(paths.begin(), at);
                bool isRoot = Core::SameName(at, root) || at.size() <= root.size();
                labels.insert(labels.begin(), isRoot ? m_current->Info.Name : at.substr(at.find_last_of(L'\\') + 1));
                if (isRoot) break;
                at = Core::ParentPath(at);
            }
        }

        AppTitleBar().IsBackButtonEnabled(paths.size() > 1);

        if (paths == m_crumbPaths) return;
        m_crumbPaths = paths;

        auto items = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
        for (auto const& label : labels) items.Append(box_value(label));
        Crumbs().ItemsSource(items);
    }

    void MainWindow::UpdateEmptyState(bool hasRows)
    {
        if (m_list)
        {
            EmptyState().Visibility(hasRows ? Visibility::Collapsed : Visibility::Visible);
            EmptyRing().IsActive(m_list->Loading);
            EmptyRing().Visibility(m_list->Loading ? Visibility::Visible : Visibility::Collapsed);
            EmptyText().Text(m_list->Loading          ? Strings::Get(L"SuggestLooking")
                             : !m_filter.empty()      ? Strings::Format(L"NoMatches", { m_filter })
                                                      : Strings::Get(L"SuggestNothingText"));
            return;
        }
        if (!m_current) return;
        auto status = m_current->Model->Status();

        bool show = !hasRows;
        EmptyState().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
        if (!show) return;

        bool working = status.Loading || (status.Scanning && (!status.HasTree || status.Live));
        EmptyRing().IsActive(working);
        EmptyRing().Visibility(working ? Visibility::Visible : Visibility::Collapsed);

        std::wstring text;
        if (status.Loading) text = Strings::Get(L"StatusLoading");
        else if (status.Scanning && !status.HasTree) text = Strings::Get(L"FirstScan");
        else if (!status.HasTree) text = Strings::Get(L"StatusNotScanned");
        else if (!m_filter.empty()) text = Strings::Format(L"NoMatches", { m_filter });
        else text = Strings::Get(L"EmptyFolder");
        EmptyText().Text(text);
    }

    bool MainWindow::EnsureFiles(std::wstring const& folder)
    {
        auto key = Lower(folder);
        if (m_files.contains(key)) return true;
        if (m_filesLoading.insert(key).second) LoadFilesAsync(folder);
        return false;
    }

    fire_and_forget MainWindow::LoadFilesAsync(std::wstring folder)
    {
        auto weak = get_weak();
        auto queue = DispatcherQueue();
        auto key = Lower(folder);

        // Off the UI thread: a network folder can take a while to answer.
        co_await resume_background();

        std::vector<FileInfo> files;
        Core::EnumerateFolder(folder, [&](Core::Entry const& entry)
        {
            if (entry.IsFolder()) return;
            files.push_back({ std::wstring(entry.Name), entry.Size, entry.OnDisk, entry.Modified });
        });

        ::FileSize::Trace::Log(L"files: " + std::to_wstring(files.size()) + L" in " + folder);
        co_await wil::resume_foreground(queue);
        auto self = weak.get();
        if (!self || self->m_closed) co_return;

        // Dropped if the drive changed while it was being read.
        if (!self->m_filesLoading.erase(key)) co_return;
        self->m_files[key] = std::move(files);
        self->ScheduleRebuild();
    }
}
