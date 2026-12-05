#include "pch.h"
#include "MainWindow.xaml.h"
#include "DeleteGuard.h"
#include "Deleter.h"
#include "Format.h"
#include "Strings.h"
#include "Trace.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Input;
namespace Core = ::FileSize::Core;
namespace Strings = ::FileSize::Strings;
namespace Format = ::FileSize::Format;
namespace WinShell = ::FileSize::Shell;
using ::FileSize::RowData;
using ::FileSize::RowKind;
using Windows::System::VirtualKey;

namespace winrt::FileSize::implementation
{
    namespace
    {
        /// The row an element of a row template belongs to.
        RowData const* RowOf(Windows::Foundation::IInspectable const& source)
        {
            // Up from whatever was hit to the row it is in: a run inside a
            // TextBlock, or the row's own selection chrome, has no row of
            // its own as data.
            for (auto at = source.try_as<DependencyObject>(); at; at = Media::VisualTreeHelper::GetParent(at))
            {
                if (auto item = at.try_as<ListViewItem>())
                {
                    auto row = item.Content().try_as<FileSize::Row>();
                    return row ? &get_self<Row>(row)->Data() : nullptr;
                }
                if (auto element = at.try_as<FrameworkElement>())
                    if (auto row = element.DataContext().try_as<FileSize::Row>())
                        return &get_self<Row>(row)->Data();
            }
            return nullptr;
        }

        /// Whether the element is the row template's part tagged so - the
        /// chevron, the tick box - or inside it.
        bool IsPart(DependencyObject at, DependencyObject const& stop, wchar_t const* tag)
        {
            while (at && at != stop)
            {
                if (auto element = at.try_as<FrameworkElement>())
                    if (unbox_value_or<hstring>(element.Tag(), L"") == tag) return true;
                at = Media::VisualTreeHelper::GetParent(at);
            }
            return false;
        }

        bool IsItem(RowData const& row)
        {
            return row.Kind == RowKind::File || row.Kind == RowKind::Folder;
        }

        Style DialogStyle()
        {
            return Application::Current().Resources().Lookup(box_value(L"DefaultContentDialogStyle")).as<Style>();
        }

        std::wstring Lower(std::wstring text)
        {
            CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
            return text;
        }
    }

    void MainWindow::WireTableEvents(ListView const& list)
    {
        // Only the tick box ticks a row: the list itself selects nothing,
        // so a click anywhere else on the row leaves it as it is.
        list.ContainerContentChanging([this](auto&&, ContainerContentChangingEventArgs const& e)
        {
            if (e.InRecycleQueue()) return;
            auto item = e.ItemContainer().try_as<ListViewItem>();
            auto content = item ? item.ContentTemplateRoot().try_as<FrameworkElement>() : nullptr;
            auto tick = content ? content.FindName(L"Tick").try_as<CheckBox>() : nullptr;
            // Once per row template, which stays with its container when
            // that is reused for another row.
            if (!tick || unbox_value_or<hstring>(content.Tag(), L"") == L"wired") return;
            content.Tag(box_value(L"wired"));
            tick.Click([this](Windows::Foundation::IInspectable const& sender, auto&&)
            {
                auto box = sender.as<CheckBox>();
                auto row = box.DataContext().try_as<FileSize::Row>();
                if (!row) return;
                auto checked = box.IsChecked();
                SetTicked(*get_self<Row>(row), checked && checked.Value());
            });
        });

        // A click on the chevron opens the folder in place; a click on the
        // "more" line shows the rest.
        list.Tapped([this, list](auto&&, TappedRoutedEventArgs const& e)
        {
            auto source = e.OriginalSource().try_as<DependencyObject>();
            auto found = RowOf(e.OriginalSource());
            if (!found) return;
            auto row = std::make_optional(*found);
            if (row->Kind == RowKind::More)
            {
                Open(*row);
                e.Handled(true);
            }
            else if (row->CanExpand && IsPart(source, list, L"expander"))
            {
                ToggleExpanded(*row);
                e.Handled(true);
            }
            else if (row->Kind == RowKind::Folder && !IsPart(source, list, L"tick"))
            {
                // A folder clicked: the table shows what is in it, and only that.
                m_clickedFolder = row->Path;
                m_clickedAt = GetTickCount64();
                OpenFolder(row->Path);
                e.Handled(true);
            }
        });

        list.DoubleTapped([this, list](auto&&, DoubleTappedRoutedEventArgs const& e)
        {
            // Two quick clicks on a tick box tick and untick; they open nothing.
            if (IsPart(e.OriginalSource().try_as<DependencyObject>(), list, L"tick")) return;

            // The first click opened a folder in the table, so what is under
            // the mouse now is in it: the folder clicked is the one meant.
            if (!m_clickedFolder.empty() && GetTickCount64() - m_clickedAt <= GetDoubleClickTime() + 200)
            {
                OpenInShell(m_clickedFolder);
                m_clickedFolder.clear();
                e.Handled(true);
                return;
            }
            if (auto found = RowOf(e.OriginalSource()))
            {
                auto row = std::make_optional(*found);
                // As in Explorer: a folder opens in a window of its own, a
                // file in what opens it. The "more" line shows the rest.
                if (IsItem(*row)) OpenInShell(row->Path);
                else Open(*row);
                e.Handled(true);
            }
        });

        // Explorer's keys: Enter opens, Right and Left open and close a
        // folder in place, Space ticks, Delete and Shift+Delete delete.
        list.PreviewKeyDown([this, list](auto&&, KeyRoutedEventArgs const& e)
        {
            // The row with the keyboard focus: with ticks, the selection is
            // not where the user is.
            std::optional<RowData> focused;
            com_ptr<Row> focusedRow;
            for (auto at = Input::FocusManager::GetFocusedElement(list.XamlRoot()).try_as<DependencyObject>(); at;
                 at = Media::VisualTreeHelper::GetParent(at))
            {
                if (auto container = at.try_as<ListViewItem>())
                {
                    if (auto row = list.ItemFromContainer(container).try_as<FileSize::Row>())
                    {
                        focusedRow.copy_from(get_self<Row>(row));
                        focused = focusedRow->Data();
                    }
                    break;
                }
            }
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

            switch (e.Key())
            {
            case VirtualKey::Enter:
                if (focused) Open(*focused);
                e.Handled(focused.has_value());
                break;
            case VirtualKey::Right:
                if (focused && focused->CanExpand && !focused->Expanded)
                {
                    ToggleExpanded(*focused, true);
                    e.Handled(true);
                }
                break;
            case VirtualKey::Left:
                if (focused && focused->Expanded)
                {
                    ToggleExpanded(*focused, false);
                    e.Handled(true);
                }
                break;
            case VirtualKey::Space:
                // The focused row's tick box, wherever in the row the focus is.
                if (focused && IsItem(*focused))
                {
                    SetTicked(*focusedRow, !focusedRow->Ticked());
                    e.Handled(true);
                }
                break;
            case VirtualKey::Delete:
                // What is in the selection list, as its buttons do.
                DeleteAsync(Selection(), shift);
                e.Handled(true);
                break;
            default:
                break;
            }
        });

        list.ContextRequested([this, list](UIElement const&, ContextRequestedEventArgs const& e)
        {
            // The row under the pointer, or the focused one from the keyboard.
            DependencyObject at = e.OriginalSource().try_as<DependencyObject>();
            ListViewItem container{ nullptr };
            while (at && !container)
            {
                container = at.try_as<ListViewItem>();
                if (!container) at = Media::VisualTreeHelper::GetParent(at);
            }
            if (!container) return;

            auto row = list.ItemFromContainer(container).try_as<FileSize::Row>();
            if (!row || !IsItem(get_self<Row>(row)->Data())) return;

            // The menu is about the row clicked, whatever is ticked.
            Windows::Foundation::Point point{ 0, 0 };
            if (!e.TryGetPosition(container, point))
                point = { 40, static_cast<float>(container.ActualHeight()) };
            ShowContextMenu(get_self<Row>(row)->Data(), container, point);
            e.Handled(true);
        });
    }

    void MainWindow::UpdateCommands()
    {
        RecycleButton().IsEnabled(!m_selection.empty());
        DeleteForGoodButton().IsEnabled(!m_selection.empty());
        if (m_list) UpdateListBar();
    }

    void MainWindow::ToggleExpanded(RowData const& row, std::optional<bool> open)
    {
        if (!m_current || row.Kind != RowKind::Folder || !row.CanExpand) return;

        bool wanted = open.value_or(!row.Expanded);
        if (wanted) m_current->Expanded.insert(row.Path);
        else m_current->Expanded.erase(row.Path);
        ::FileSize::Trace::Log((wanted ? L"expand: " : L"collapse: ") + row.Path);
        Rebuild();
    }

    void MainWindow::Open(RowData const& row)
    {
        // On a list's page a folder opens in its drive's table, among
        // everything else there.
        if (m_list)
        {
            if (row.NoTick) return;
            if (row.Kind == RowKind::Folder) RevealInTable(row.Path);
            else if (row.Kind == RowKind::File) OpenInShell(row.Path);
            return;
        }
        if (!m_current) return;

        switch (row.Kind)
        {
        case RowKind::Folder:
            OpenFolder(row.Path);
            break;
        case RowKind::File:
            OpenInShell(row.Path);
            break;
        case RowKind::More:
            m_current->ShowAll.insert(row.Path);
            Rebuild();
            break;
        default:
            break;
        }
    }

    void MainWindow::OpenFolder(std::wstring const& path)
    {
        if (!m_current) return;
        m_current->ViewRoot = path;
        Rebuild();

        auto list = FolderList();
        if (list.Items().Size() > 0) list.ScrollIntoView(list.Items().GetAt(0));
    }

    void MainWindow::GoUp()
    {
        // From what is worth deleting in a folder: back to the folder.
        if (m_list && !m_list->Scope.empty())
        {
            auto folder = m_list->Scope;
            CloseList();
            OpenFolder(folder);
            return;
        }
        if (!m_current) return;
        auto const& root = m_current->Info.Root;
        if (m_current->ViewRoot.size() <= root.size()) return;
        OpenFolder(Core::ParentPath(m_current->ViewRoot));
    }

    void MainWindow::OpenInShell(std::wstring const& path)
    {
        // What Explorer's double-click does: the default verb, which for a
        // folder is a File Explorer window at it.
        ShellExecuteW(m_hwnd, nullptr, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void MainWindow::ShowInExplorer(std::wstring const& path)
    {
        // The folder it is in, opened with it selected.
        if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str()))
        {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
        }
    }

    void MainWindow::CopyPaths(std::vector<RowData> const& rows)
    {
        std::wstring text;
        for (auto const& row : rows)
        {
            if (!IsItem(row)) continue;
            if (!text.empty()) text += L"\r\n";
            text += row.Path;
        }
        if (text.empty()) return;

        Windows::ApplicationModel::DataTransfer::DataPackage package;
        package.SetText(text);
        Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(package);
    }

    void MainWindow::ShowProperties(std::wstring const& path)
    {
        SHObjectProperties(m_hwnd, SHOP_FILEPATH, path.c_str(), nullptr);
    }

    void MainWindow::ShowContextMenu(RowData const& row, UIElement const& target, Windows::Foundation::Point const& at)
    {
        // What is in the Recycle Bin goes by emptying it, not one by one.
        if (row.NoTick) return;
        MenuFlyout menu;
        auto add = [&](wchar_t const* key, wchar_t const* glyph, std::function<void()> action,
                       wchar_t const* keys = nullptr)
        {
            MenuFlyoutItem item;
            item.Text(Strings::Get(key));
            FontIcon icon;
            icon.Glyph(glyph);
            item.Icon(icon);
            if (keys) item.KeyboardAcceleratorTextOverride(keys);
            item.Click([action](auto&&, auto&&) { action(); });
            menu.Items().Append(item);
        };

        std::vector<RowData> one{ row };
        add(L"MenuOpen", L"\uE8E5", [this, row] { Open(row); });
        add(L"MenuShow", L"\uE838", [this, row] { ShowInExplorer(row.Path); });
        add(L"MenuCopyPath", L"\uE8C8", [this, one] { CopyPaths(one); });
        menu.Items().Append(MenuFlyoutSeparator());
        add(L"MenuRecycle", L"\uE74D", [this, one] { DeleteAsync(one, false); });
        add(L"MenuDelete", L"\uE894", [this, one] { DeleteAsync(one, true); });
        menu.Items().Append(MenuFlyoutSeparator());
        add(L"MenuProperties", L"\uE946", [this, row] { ShowProperties(row.Path); });

        Primitives::FlyoutShowOptions options;
        options.Position(at);
        menu.ShowAt(target, options);
    }

    fire_and_forget MainWindow::DeleteAsync(std::vector<RowData> rows, bool permanent)
    {
        std::erase_if(rows, [](RowData const& r) { return !IsItem(r) || r.NoTick; });
        if (rows.empty()) co_return;
        auto strong = get_strong();

        // Never Windows, a drive, or a folder Windows needs: those are not
        // even offered for confirmation.
        static auto const folders = Core::ProtectedFolders::ForThisPc();
        bool caution = false;
        for (auto const& row : rows)
        {
            auto risk = Core::AssessDelete(row.Path, folders);
            // A cache the caches list found is app data, but nothing stops
            // working without it.
            if (risk == Core::DeleteRisk::Caution && !m_regenerates.count(row.Path)) caution = true;
            if (risk != Core::DeleteRisk::Refused) continue;

            ContentDialog refused;
            refused.Style(DialogStyle());
            refused.XamlRoot(Root().XamlRoot());
            refused.Title(box_value(Strings::Get(L"RefusedTitle")));
            TextBlock text;
            text.Text(Strings::Format(L"RefusedText", { row.Name }));
            text.TextWrapping(TextWrapping::Wrap);
            refused.Content(text);
            refused.CloseButtonText(Strings::Get(L"OK"));
            refused.DefaultButton(ContentDialogButton::Close);
            co_await refused.ShowAsync();
            co_return;
        }

        std::uint64_t total = 0;
        for (auto const& row : rows) total += row.OnDiskBytes;

        std::wstring body = rows.size() == 1
            ? Strings::Format(permanent ? L"DeleteOne" : L"RecycleOne", { rows.front().Name, Format::Bytes(total) })
            : Strings::Format(permanent ? L"DeleteMany" : L"RecycleMany", { Format::Count(rows.size()), Format::Bytes(total) });
        if (caution) body += L"\n\n" + Strings::Get(L"CautionNote");

        ContentDialog dialog;
        dialog.Style(DialogStyle());
        dialog.XamlRoot(Root().XamlRoot());
        dialog.Title(box_value(Strings::Get(permanent ? L"DeleteTitle" : L"RecycleTitle")));
        TextBlock text;
        text.Text(body);
        text.TextWrapping(TextWrapping::Wrap);
        dialog.Content(text);
        dialog.PrimaryButtonText(Strings::Get(permanent ? L"DeleteButton" : L"RecycleButton"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        // Enter confirms a move to the Recycle Bin, which can be undone;
        // for a permanent delete it cancels.
        dialog.DefaultButton(permanent ? ContentDialogButton::Close : ContentDialogButton::Primary);

        if (co_await dialog.ShowAsync() != ContentDialogResult::Primary) co_return;

        std::vector<Core::SelectedItem> items;
        for (auto const& row : rows) items.push_back(RowToStore(row));
        std::vector<std::wstring> paths;
        for (auto const& row : rows) paths.push_back(row.Path);

        // To the Recycle Bin: Windows' own, with its own progress, errors
        // and "needs administrator" prompts (Core\Deleter.cpp). For good:
        // the quick way first, its count above the table, then Windows'
        // own for whatever it had to leave - a file in use, one only an
        // administrator may delete - so those ask as they always have.
        // On a thread of its own, so the window keeps drawing.
        HWND owner = m_hwnd;
        auto weak = get_weak();
        auto queue = DispatcherQueue();
        if (permanent) ShowDeleting(0);
        std::thread([paths, items, permanent, owner, weak, queue]
        {
            if (permanent)
            {
                auto left = Core::DeleteForGood(paths, [weak, queue](std::uint64_t files)
                {
                    queue.TryEnqueue([weak, files]
                    {
                        if (auto self = weak.get()) self->ShowDeleting(files);
                    });
                });
                if (!left.Remaining.empty()) Core::DeleteItems(left.Remaining, Core::DeleteMode::Permanent, owner);
            }
            else
            {
                Core::DeleteItems(paths, Core::DeleteMode::Recycle, owner);
            }

            queue.TryEnqueue([weak, items, permanent]
            {
                if (auto self = weak.get()) self->AfterDelete(items, permanent);
            });
        }).detach();
    }

    void MainWindow::AfterDelete(std::vector<Core::SelectedItem> const& items, bool permanent)
    {
        if (m_closed) return;

        auto gone = [](std::wstring const& path) { return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES; };
        std::vector<std::wstring> paths;
        for (auto const& item : items) paths.push_back(item.Path);

        // What went leaves the selection, and a list's page; what Windows
        // kept (in use, refused, cancelled) stays, to try again.
        std::vector<Core::SelectedItem> went;
        for (auto const& item : items)
        {
            if (!gone(item.Path)) continue;
            went.push_back(item);
            RemoveFromSelection(item.Path);
        }
        // Nor is it, or anything that was inside it, worth deleting now.
        if (!went.empty() && !m_worth.empty())
        {
            std::erase_if(m_worth, [&](WorthItem const& worth)
            {
                return std::any_of(went.begin(), went.end(), [&](Core::SelectedItem const& item)
                {
                    auto const& path = worth.Item.Path;
                    return Core::SameName(path, item.Path) ||
                           (path.size() > item.Path.size() && path[item.Path.size()] == L'\\' &&
                            Core::SameName(std::wstring_view(path).substr(0, item.Path.size()), item.Path));
                });
            });
            IndexWorth();
        }
        if (m_list)
        {
            std::erase_if(m_list->Items, [&](Core::SelectedItem const& item) { return gone(item.Path); });
            UpdateListBar();
            ScheduleRebuild();
        }
        ShowDeleted(Core::SelectionOnDisk(went), permanent);

        // Each drive reads again the folders things went from: now, without
        // waiting for the watcher (removable drives have none).
        std::map<std::wstring, std::vector<std::wstring>> byDrive;
        for (auto const& path : paths)
            if (path.size() >= 3 && path[1] == L':')
            {
                std::wstring root = path.substr(0, 2) + L"\\";
                root[0] = static_cast<wchar_t>(towupper(root[0]));
                byDrive[root].push_back(path);
            }

        for (auto const& [root, list] : byDrive)
        {
            auto entry = FindDrive(root);
            if (!entry) continue;

            std::vector<std::wstring> parents;
            for (auto const& path : list)
            {
                auto parent = Core::ParentPath(path);
                if (std::none_of(parents.begin(), parents.end(), [&](auto const& p) { return Core::SameName(p, parent); }))
                    parents.push_back(parent);

                auto inside = [&](std::wstring const& p)
                {
                    return Core::SameName(p, path) ||
                           (p.size() > path.size() && Core::SameName(p.substr(0, path.size()), path) && p[path.size()] == L'\\');
                };
                std::erase_if(entry->Expanded, inside);
                std::erase_if(entry->ShowAll, inside);
                if (inside(entry->ViewRoot)) entry->ViewRoot = parent;
            }
            entry->Model->Refresh(parents, true);
            WinShell::UpdateSpace(entry->Info);

            if (entry == m_current)
            {
                for (auto const& parent : parents)
                    m_files.erase(Lower(parent));
                m_flatFiles.clear();
                UpdateSummary();
                ScheduleRebuild();
            }
        }
    }

    void MainWindow::ShowDeleting(std::uint64_t files)
    {
        // Until ShowDeleted, or AfterDelete with nothing freed, says otherwise.
        DoneBar().Severity(InfoBarSeverity::Informational);
        DoneBar().IsClosable(false);
        DoneBar().ActionButton(nullptr);
        DoneBar().Message(Strings::Format(L"DeletingCount", { Format::Count(files) }));
        DoneBar().IsOpen(true);
    }

    void MainWindow::ShowDeleted(std::uint64_t bytes, bool permanent)
    {
        DoneBar().Severity(InfoBarSeverity::Success);
        DoneBar().IsClosable(true);
        if (bytes == 0)
        {
            DoneBar().IsOpen(false);
            return;
        }

        // The Recycle Bin keeps what it is given on the same drive: nothing
        // is freed until it is emptied, so the bar says so, and offers to.
        DoneBar().Message(Strings::Format(permanent ? L"DoneDeleted" : L"DoneRecycled", { Format::Bytes(bytes) }));
        if (permanent)
        {
            DoneBar().ActionButton(nullptr);
        }
        else
        {
            Button empty;
            empty.Content(box_value(Strings::Get(L"EmptyRecycleBin")));
            empty.Click([this](auto&&, auto&&) { EmptyRecycleBinAsync(); });
            DoneBar().ActionButton(empty);
        }
        DoneBar().IsOpen(true);
    }

    fire_and_forget MainWindow::EmptyRecycleBinAsync()
    {
        auto strong = get_strong();
        HWND owner = m_hwnd;
        auto queue = DispatcherQueue();

        // Windows asks first, and shows its own progress: on a thread of its
        // own, so the window keeps drawing.
        co_await resume_background();
        std::thread([owner]
        {
            if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
            {
                SHEmptyRecycleBinW(owner, nullptr, 0);
                CoUninitialize();
            }
        }).join();
        co_await wil::resume_foreground(queue);
        if (m_closed) co_return;

        DoneBar().IsOpen(false);
        for (auto const& entry : m_drives) WinShell::UpdateSpace(entry->Info);
        UpdateSummary();
        // The Recycle Bin's own page, emptied: drawn up again.
        if (OnRecycleBin()) OpenListAsync(m_list->Kind);
    }
}
