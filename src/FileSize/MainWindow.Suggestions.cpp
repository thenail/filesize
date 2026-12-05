#include "pch.h"
#include "MainWindow.xaml.h"
#include "Format.h"
#include "OpenPlan.h"
#include "Shell.h"
#include "Strings.h"
#include "Trace.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Core = ::FileSize::Core;
namespace Strings = ::FileSize::Strings;
namespace Format = ::FileSize::Format;
namespace WinShell = ::FileSize::Shell;
using ::FileSize::RowData;
using ::FileSize::RowKind;

// The pane's fixed lists of what is worth deleting, below the drives:
// caches and temporary files, which come back by themselves; duplicates and
// disk images, to look over; and large files untouched for years, which
// only the user can judge. Each is a page of its own, in place of a drive's:
// the same table, one row per item with the reason it is there, and a
// button that selects them all. Opening one leaves the selection as it is.
// The rules are in Core\Suggestions.cpp.

namespace winrt::FileSize::implementation
{
    namespace
    {
        constexpr std::wstring_view SuggestTag = L"suggest:";

        struct ListInfo
        {
            Core::SuggestionKind Kind;
            /// Where a selected item came from, kept in selection.json: a
            /// name, so the lists can be put in another order.
            wchar_t const* Key;
            wchar_t const* Name;
            wchar_t const* Tip;
            wchar_t const* Glyph;
        };

        /// In the pane's order: the quick wins first, what needs judging last.
        constexpr ListInfo Lists[] = {
            { Core::SuggestionKind::Cleanup, L"cleanup", L"SuggestCleanup", L"SuggestCleanupTip", L"\uE75C" },
            { Core::SuggestionKind::RecycleBin, L"recycle", L"SuggestRecycle", L"SuggestRecycleTip", L"\uE74D" },
            { Core::SuggestionKind::Downloads, L"downloads", L"SuggestDownloads", L"SuggestDownloadsTip", L"\uE896" },
            { Core::SuggestionKind::Duplicates, L"duplicates", L"SuggestDuplicates", L"SuggestDuplicatesTip", L"\uE8C8" },
            { Core::SuggestionKind::Windows, L"windows", L"SuggestWindows", L"SuggestWindowsTip", L"\uE770" },
            { Core::SuggestionKind::Versions, L"versions", L"SuggestVersions", L"SuggestVersionsTip", L"\uE7B8" },
            { Core::SuggestionKind::Old, L"old", L"SuggestOld", L"SuggestOldTip", L"\uE823" },
        };

        bool IsRecycleBin(int which)
        {
            return which >= 0 && which < static_cast<int>(std::size(Lists)) &&
                   Lists[which].Kind == Core::SuggestionKind::RecycleBin;
        }

        /// Folders open the way they would in Explorer, the table's own glyphs.
        constexpr wchar_t FolderGlyph[] = L"\uE8B7";
        constexpr wchar_t FileGlyph[] = L"\uE8A5";

        std::int64_t Now()
        {
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            return static_cast<std::int64_t>((static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime);
        }

        std::wstring Lower(std::wstring text)
        {
            CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
            return text;
        }

        std::wstring_view Leaf(std::wstring const& path)
        {
            auto slash = path.find_last_of(L'\\');
            return slash == std::wstring::npos ? std::wstring_view(path) : std::wstring_view(path).substr(slash + 1);
        }

        /// "C:\" for a path on a lettered drive.
        std::wstring RootOf(std::wstring const& path)
        {
            if (path.size() < 3 || path[1] != L':') return {};
            auto root = path.substr(0, 3);
            root[0] = static_cast<wchar_t>(towupper(root[0]));
            return root;
        }

        /// This user's folders, where the lists look: read once.
        Core::SuggestionPlaces const& Places()
        {
            static auto const places = Core::SuggestionPlaces::ForThisUser();
            return places;
        }

        /// A path is a folder, or somewhere under it.
        bool Within(std::wstring_view path, std::wstring_view folder)
        {
            if (path.size() < folder.size() || !Core::SameName(path.substr(0, folder.size()), folder)) return false;
            return path.size() == folder.size() || folder.ends_with(L'\\') || path[folder.size()] == L'\\';
        }

        /// What a worth-deleting item picked under a folder is grouped by.
        constexpr std::wstring_view WorthSource = L"in:";
    }

    void MainWindow::AddSuggestionItems()
    {
        static bool wired = false;
        if (!wired)
        {
            wired = true;
            ListActionButton().Content(box_value(Strings::Get(L"EmptyRecycleBin")));
            ListActionButton().Click([this](auto&&, auto&&) { EmptyRecycleBinAsync(); });
        }

        auto items = Nav().MenuItems();
        for (int i = 0; i < static_cast<int>(std::size(Lists)); ++i)
        {
            auto const& list = Lists[i];
            NavigationViewItem item;
            item.Content(box_value(Strings::Get(list.Name)));
            item.Tag(box_value(std::wstring(SuggestTag) + std::to_wstring(i)));
            FontIcon icon;
            icon.Glyph(list.Glyph);
            item.Icon(icon);
            ToolTipService::SetToolTip(item, box_value(Strings::Get(list.Tip)));
            // The gap between the drives and these.
            if (i == 0) item.Margin(ThicknessHelper::FromLengths(0, 16, 0, 0));
            items.Append(item);
        }

    }

    std::wstring MainWindow::SuggestionNote(Core::Suggestion const& s)
    {
        using Core::SuggestionReason;
        switch (s.Reason)
        {
        case SuggestionReason::Temp: return Strings::Get(L"NoteTemp");
        case SuggestionReason::Cache: return Strings::Format(L"NoteCache", { s.Detail });
        case SuggestionReason::CrashDumps: return Strings::Get(L"NoteCrashDumps");
        case SuggestionReason::BuildOutput:
            return Strings::Format(L"NoteBuild", { std::wstring(Leaf(s.Detail)), Format::Date(s.Since) });
        case SuggestionReason::Installer: return Strings::Format(L"NoteInstaller", { Format::Date(s.Since) });
        case SuggestionReason::Duplicate: return Strings::Format(L"NoteDuplicate", { s.Detail });
        case SuggestionReason::DiskImage: return Strings::Format(L"NoteDiskImage", { Format::Date(s.Since) });
        case SuggestionReason::Unchanged: return Strings::Format(L"NoteOld", { Format::Date(s.Since) });
        case SuggestionReason::OldDownload: return Strings::Format(L"NoteDownload", { Format::Date(s.Since) });
        case SuggestionReason::WindowsOld: return Strings::Get(L"NoteWindowsOld");
        case SuggestionReason::UpgradeFiles: return Strings::Get(L"NoteUpgrade");
        case SuggestionReason::UpdateCache: return Strings::Get(L"NoteUpdateCache");
        case SuggestionReason::DeliveryCache: return Strings::Get(L"NoteDelivery");
        case SuggestionReason::SystemDump: return Strings::Get(L"NoteSystemDump");
        case SuggestionReason::OlderVersion: return Strings::Format(L"NoteOlderVersion", { s.Detail });
        case SuggestionReason::UnusedEditor: return Strings::Format(L"NoteUnusedEditor", { s.Detail });
        case SuggestionReason::PhoneBackup: return Strings::Format(L"NoteBackup", { Format::Date(s.Since) });
        case SuggestionReason::Recycled:
            return Strings::Format(L"NoteRecycled", { Format::Date(s.Since), s.Detail });
        }
        return {};
    }

    std::wstring MainWindow::SuggestionTag(Core::Suggestion const& s)
    {
        using Core::SuggestionReason;
        switch (s.Reason)
        {
        case SuggestionReason::Cache: return Strings::Format(L"TagCache", { s.Detail });
        case SuggestionReason::BuildOutput: return Strings::Format(L"TagBuild", { std::wstring(Leaf(s.Detail)) });
        case SuggestionReason::Installer: return Strings::Get(L"TagInstaller");
        case SuggestionReason::Duplicate: return Strings::Get(L"TagDuplicate");
        case SuggestionReason::DiskImage: return Strings::Get(L"TagDiskImage");
        case SuggestionReason::OldDownload: return Strings::Format(L"NoteOld", { Format::Date(s.Since) });
        case SuggestionReason::WindowsOld: return Strings::Get(L"TagWindowsOld");
        case SuggestionReason::UpgradeFiles: return Strings::Get(L"TagUpgrade");
        case SuggestionReason::UpdateCache: return Strings::Get(L"TagUpdateCache");
        case SuggestionReason::DeliveryCache: return Strings::Get(L"TagDelivery");
        case SuggestionReason::SystemDump: return Strings::Get(L"TagSystemDump");
        case SuggestionReason::OlderVersion: return Strings::Get(L"TagOlderVersion");
        case SuggestionReason::UnusedEditor: return Strings::Get(L"TagUnusedEditor");
        case SuggestionReason::PhoneBackup: return Strings::Get(L"TagBackup");
        case SuggestionReason::Recycled: return Strings::Format(L"TagRecycled", { Format::Date(s.Since) });
        default: return SuggestionNote(s);
        }
    }

    fire_and_forget MainWindow::OpenListAsync(int which)
    {
        auto strong = get_strong();
        if (which < 0 || which >= static_cast<int>(std::size(Lists))) co_return;

        // The page straight away, saying it is looking; the list follows.
        int generation = ++m_listGeneration;
        m_list = ListPage{ which };
        m_folderRows.clear();
        FolderList().Items().Clear();
        ShowPage(Page::Drive);
        UpdateListBar();
        Rebuild();

        auto kind = Lists[which].Kind;
        auto const& places = Places();
        auto now = Now();

        // What each drive's scan says, read here while the drives are sure
        // to be there: quick, with each tree held only for its own part.
        // Then one list across them all.
        std::vector<Core::SuggestionDraft> drafts;
        for (auto const& entry : m_drives)
            entry->Model->Read([&](Core::DirTree const* tree)
            {
                if (tree) drafts.push_back(Core::DraftSuggestions(kind, *tree, places, now));
            });
        auto draft = Core::MergeDrafts(kind, std::move(drafts));

        // The disk - copies are compared byte for byte - away from the window.
        // What turns up is shown as it does; the whole, in order, at the end.
        auto cancel = m_suggestCancel;
        auto queue = DispatcherQueue();
        Core::SuggestionsFound onFound = [weak = get_weak(), queue, generation](std::vector<Core::Suggestion> const& part)
        {
            queue.TryEnqueue([weak, generation, part]
            {
                if (auto self = weak.get()) self->AddToList(generation, part, false);
            });
        };
        co_await winrt::resume_background();
        auto found = Core::FinishSuggestions(std::move(draft), places, now, *cancel, onFound);
        co_await wil::resume_foreground(queue);
        AddToList(generation, found, true);
    }

    void MainWindow::AddToList(int generation, std::vector<Core::Suggestion> const& found, bool done)
    {
        // Another page was picked meanwhile, or this one is already whole.
        if (m_closed || generation != m_listGeneration || !m_list || !m_list->Loading) return;

        auto kind = Lists[m_list->Kind].Kind;
        auto source = std::wstring(L"list:") + Lists[m_list->Kind].Key;
        if (done) m_list->Items.clear();
        std::unordered_set<std::wstring> have;
        for (auto const& item : m_list->Items) have.insert(Lower(item.Path));
        for (auto const& suggestion : found)
        {
            if (!have.insert(Lower(suggestion.Item.Path)).second) continue;
            auto item = suggestion.Item;
            item.Note = SuggestionTag(suggestion);
            item.Source = source;
            m_list->Hints[item.Path] = SuggestionNote(suggestion);
            if (!suggestion.Name.empty()) m_list->Names[item.Path] = suggestion.Name;
            if (kind == Core::SuggestionKind::Cleanup) m_regenerates.insert(item.Path);
            m_list->Items.push_back(std::move(item));
        }
        if (done)
        {
            m_list->Loading = false;
            // A likely copy that proved not to be one, selected meanwhile,
            // leaves the selection with the list.
            if (kind == Core::SuggestionKind::Duplicates)
            {
                auto before = m_selection.size();
                std::erase_if(m_selection, [&](RowData const& row)
                {
                    return row.Source == source && !have.contains(Lower(row.Path));
                });
                if (m_selection.size() != before)
                {
                    TickSelectedRows();
                    UpdateSelectionPanel();
                }
            }
        }
        UpdateListBar();
        if (done) Rebuild();
        else ScheduleRebuild();
    }

    std::wstring MainWindow::ListTitle(int which)
    {
        if (which < 0 || which >= static_cast<int>(std::size(Lists))) return {};
        return Strings::Get(Lists[which].Name);
    }

    bool MainWindow::OnRecycleBin() const
    {
        return m_list && IsRecycleBin(m_list->Kind);
    }

    std::wstring MainWindow::SourceTitle(std::wstring const& group)
    {
        if (group.starts_with(L"list:"))
            for (auto const& list : Lists)
                if (group.substr(5) == list.Key) return Strings::Get(list.Name);
        if (group == L"ai") return Strings::Get(L"GroupAi");
        if (group.starts_with(WorthSource))
        {
            auto folder = group.substr(WorthSource.size());
            auto entry = FindDrive(RootOf(folder));
            bool root = entry && Core::SameName(folder, entry->Info.Root);
            return Strings::Format(L"GroupWorth", { root ? entry->Info.Name : std::wstring(Leaf(folder)) });
        }
        if (group.starts_with(L"drive:"))
        {
            auto root = group.substr(6);
            if (auto entry = FindDrive(root)) return entry->Info.Name;
            return root;
        }
        return group;
    }

    void MainWindow::CloseList()
    {
        if (!m_list) return;
        m_list.reset();
        ++m_listGeneration;
        m_folderRows.clear();
        FolderList().Items().Clear();
        UpdateListBar();
    }

    std::vector<RowData> MainWindow::BuildListRows()
    {
        std::vector<RowData> rows;
        if (!m_list) return rows;

        std::uint64_t whole = 0;
        std::vector<Core::SelectedItem const*> shown;
        for (auto const& item : m_list->Items)
        {
            whole += item.OnDisk;
            // By the name it is shown with: the Recycle Bin's own, there.
            auto named = m_list->Names.find(item.Path);
            if (Matches(named != m_list->Names.end() ? std::wstring_view(named->second) : Leaf(item.Path)))
                shown.push_back(&item);
        }

        // In the table's order, but folders and files together: a list is
        // about what is largest, whatever it is.
        auto column = m_settings.Sort;
        bool descending = m_settings.Descending;
        std::stable_sort(shown.begin(), shown.end(), [&](auto const* a, auto const* b)
        {
            int order = 0;
            auto compare = [](auto x, auto y) { return x < y ? -1 : x > y ? 1 : 0; };
            switch (column)
            {
            case Core::SortColumn::Name:
            {
                auto x = Leaf(a->Path), y = Leaf(b->Path);
                order = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS, x.data(),
                                        static_cast<int>(x.size()), y.data(), static_cast<int>(y.size()), nullptr, nullptr,
                                        0) - CSTR_EQUAL;
                break;
            }
            case Core::SortColumn::Size: order = compare(a->Size, b->Size); break;
            case Core::SortColumn::Modified: order = compare(a->Modified, b->Modified); break;
            default: order = compare(a->OnDisk, b->OnDisk); break;
            }
            if (order == 0) return a->OnDisk > b->OnDisk;
            return descending ? order > 0 : order < 0;
        });

        for (auto const* item : shown)
        {
            RowData row;
            row.Kind = item->IsFolder ? RowKind::Folder : RowKind::File;
            row.Path = item->Path;
            row.Key = item->Path;
            auto named = m_list->Names.find(item->Path);
            row.Name = named != m_list->Names.end() ? named->second : std::wstring(Leaf(item->Path));
            row.NoTick = IsRecycleBin(m_list->Kind);
            row.Glyph = item->IsFolder ? FolderGlyph : FileGlyph;
            row.OnDiskBytes = item->OnDisk;
            row.SizeBytes = item->Size;
            row.ModifiedTime = item->Modified;
            row.OnDisk = Format::Bytes(item->OnDisk);
            row.Size = Format::Bytes(item->Size);
            row.Share = whole ? 100.0 * static_cast<double>(item->OnDisk) / static_cast<double>(whole) : 0.0;
            row.ShareText = Format::Percent(row.Share);
            row.Modified = Format::DateTime(item->Modified);
            if (!item->IsFolder) row.Detail = WinShell::TypeName(Core::ExtensionOf(row.Name));
            // Why it is here, in a word; the whole of it, and where, on pointing.
            row.Note = item->Note;
            row.Source = item->Source;
            auto hint = m_list->Hints.find(item->Path);
            row.Hint = (hint != m_list->Hints.end() ? hint->second : item->Note) + L"\n" + item->Path;
            rows.push_back(std::move(row));
        }
        return rows;
    }

    void MainWindow::UpdateListBar()
    {
        bool list = m_list.has_value();
        HeroRow().Visibility(list ? Visibility::Collapsed : Visibility::Visible);
        ListBar().Visibility(list ? Visibility::Visible : Visibility::Collapsed);
        FlatButton().Visibility(list ? Visibility::Collapsed : Visibility::Visible);
        ExplorerButton().Visibility(list ? Visibility::Collapsed : Visibility::Visible);
        UpdateHeaderTick();
        UpdateWorthBar();
        if (!list) return;

        if (!m_list->Scope.empty())
        {
            auto entry = FindDrive(RootOf(m_list->Scope));
            bool root = entry && Core::SameName(m_list->Scope, entry->Info.Root);
            ListDescription().Text(Strings::Format(L"WorthTip", { root ? entry->Info.Name : std::wstring(Leaf(m_list->Scope)) }));
        }
        else ListDescription().Text(Strings::Get(Lists[m_list->Kind].Tip));
        bool emptying = OnRecycleBin() && !m_list->Loading && !m_list->Items.empty();
        ListActionButton().Visibility(emptying ? Visibility::Visible : Visibility::Collapsed);
        // What it comes to so far, and, while there is more to come, that.
        auto const& items = m_list->Items;
        std::wstring summary;
        if (!items.empty())
            summary = Strings::Format(items.size() == 1 ? L"SelectedCountOne" : L"SelectedCount",
                                      { Format::Count(items.size()), Format::Bytes(Core::SelectionOnDisk(items)) });
        if (m_list->Loading)
            summary = summary.empty() ? Strings::Get(L"SuggestLooking") : summary + L"  ·  " + Strings::Get(L"SuggestLooking");
        ListSummary().Text(summary);

    }

    void MainWindow::UpdateHeaderTick()
    {
        if (!m_headerTick) return;
        bool list = m_list.has_value() && !OnRecycleBin();
        m_headerTick.Visibility(list ? Visibility::Visible : Visibility::Collapsed);
        // The heading's word clear of the box, over the names below it.
        if (m_nameHeading) m_nameHeading.Margin(ThicknessHelper::FromLengths(list ? 32 : 0, 0, 0, 0));
        if (!list) return;

        // Ticked when all the list shows is selected, part-way when some is.
        std::unordered_set<std::wstring> selected;
        for (auto const& row : m_selection) selected.insert(Lower(row.Path));
        std::size_t shown = 0, ticked = 0;
        for (auto const& item : m_list->Items)
        {
            if (!Matches(Leaf(item.Path))) continue;
            ++shown;
            if (selected.contains(Lower(item.Path))) ++ticked;
        }
        m_headerTick.IsEnabled(shown > 0);
        if (ticked == 0) m_headerTick.IsChecked(false);
        else if (ticked == shown) m_headerTick.IsChecked(true);
        else m_headerTick.IsChecked(nullptr);
    }

    void MainWindow::ToggleAllInList()
    {
        // While the list is still filling: what is there so far.
        if (!m_list) return;

        std::unordered_set<std::wstring> selected;
        for (auto const& row : m_selection) selected.insert(Lower(row.Path));

        // What the filter shows: a filtered list selects only that. All of
        // it ticked already: the box unticks it.
        std::vector<Core::SelectedItem const*> shown;
        for (auto const& item : m_list->Items)
            if (Matches(Leaf(item.Path))) shown.push_back(&item);
        bool all = std::all_of(shown.begin(), shown.end(), [&](auto const* item) { return selected.contains(Lower(item->Path)); });

        if (all)
        {
            std::unordered_set<std::wstring> going;
            for (auto const* item : shown) going.insert(Lower(item->Path));
            std::erase_if(m_selection, [&](RowData const& row) { return going.contains(Lower(row.Path)); });
        }
        else
        {
            for (auto const* item : shown)
                if (selected.insert(Lower(item->Path)).second) m_selection.push_back(RowFromStore(*item));
            SetSelectionPaneOpen(true);
        }

        TickSelectedRows();
        UpdateSelectionPanel();
        UpdateListBar();
    }

    void MainWindow::RevealInTable(std::wstring const& path)
    {
        auto entry = FindDrive(RootOf(path));
        if (!entry) return;
        CloseList();

        // Opened just so (Core\OpenPlan.cpp): its folder, with everything
        // else in it, the folders above it open.
        entry->Model->Read([&](Core::DirTree const* tree)
        {
            auto plan = Core::PlanOpen(tree, entry->Info.Root, { path });
            entry->ViewRoot = plan.ViewRoot;
            entry->Expanded = std::set<std::wstring>(plan.Expand.begin(), plan.Expand.end());
            entry->ShowAll.insert(plan.ShowAll.begin(), plan.ShowAll.end());
        });
        entry->AutoExpanded = true;
        m_scrollTo = path;

        // Its drive's page, picked in the pane: that builds the table.
        if (entry->Item) Nav().SelectedItem(entry->Item);
        if (entry == m_current)
        {
            ShowPage(Page::Drive);
            Rebuild();
        }
    }

    // ---- what is worth deleting under the folder shown

    void MainWindow::RefreshWorth()
    {
        // A moment's wait: drives that finish together are drawn up once.
        if (!m_worthTimer)
        {
            m_worthTimer = DispatcherQueue().CreateTimer();
            m_worthTimer.Interval(std::chrono::milliseconds(1500));
            m_worthTimer.IsRepeating(false);
            m_worthTimer.Tick([this](auto&&, auto&&) { DrawUpWorthAsync(); });
        }
        m_worthTimer.Stop();
        m_worthTimer.Start();
    }

    fire_and_forget MainWindow::DrawUpWorthAsync()
    {
        auto strong = get_strong();
        if (m_closed) co_return;
        // One at a time; asked for meanwhile, once more after.
        if (m_worthRunning)
        {
            m_worthAgain = true;
            co_return;
        }
        m_worthRunning = true;

        // Each list as its page draws it up: the scans here, the disk away
        // from the window. The Recycle Bin's are not in any folder shown.
        auto const& places = Places();
        auto now = Now();
        double start = ::FileSize::Trace::NowMs();
        std::vector<Core::SuggestionDraft> work;
        for (auto const& list : Lists)
        {
            if (list.Kind == Core::SuggestionKind::RecycleBin) continue;
            std::vector<Core::SuggestionDraft> drafts;
            for (auto const& entry : m_drives)
                entry->Model->Read([&](Core::DirTree const* tree)
                {
                    if (tree) drafts.push_back(Core::DraftSuggestions(list.Kind, *tree, places, now));
                });
            work.push_back(Core::MergeDrafts(list.Kind, std::move(drafts)));
        }
        double drafted = ::FileSize::Trace::NowMs();

        auto cancel = m_suggestCancel;
        auto queue = DispatcherQueue();
        co_await winrt::resume_background();
        std::vector<Core::Suggestion> found;
        for (auto& draft : work)
        {
            if (*cancel) break;
            auto part = Core::FinishSuggestions(std::move(draft), places, now, *cancel);
            found.insert(found.end(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
        }
        co_await wil::resume_foreground(queue);
        m_worthRunning = false;
        if (m_closed) co_return;

        // Outermost first, so nothing is counted twice: what is inside a
        // cache folder already listed is that folder's.
        std::stable_sort(found.begin(), found.end(), [](auto const& a, auto const& b)
        {
            return a.Item.Path.size() < b.Item.Path.size();
        });
        std::vector<WorthItem> worth;
        std::unordered_set<std::wstring> kept;
        for (auto const& suggestion : found)
        {
            auto key = Lower(suggestion.Item.Path);
            bool inside = false;
            for (auto at = Core::ParentPath(key); !inside && !at.empty(); )
            {
                inside = kept.contains(at);
                auto up = Core::ParentPath(at);
                if (up == at) break;
                at = std::move(up);
            }
            if (inside || !kept.insert(key).second) continue;
            if (suggestion.Reason == Core::SuggestionReason::Temp || suggestion.Reason == Core::SuggestionReason::Cache ||
                suggestion.Reason == Core::SuggestionReason::CrashDumps || suggestion.Reason == Core::SuggestionReason::BuildOutput)
                m_regenerates.insert(suggestion.Item.Path);
            worth.push_back({ suggestion.Item, SuggestionTag(suggestion), SuggestionNote(suggestion) });
        }
        m_worth = std::move(worth);
        IndexWorth();

        if (::FileSize::Trace::Enabled())
            ::FileSize::Trace::Log(L"worth: " + std::to_wstring(m_worth.size()) + L" items, drafts " +
                                   std::to_wstring(static_cast<int>(drafted - start)) + L" ms, all " +
                                   std::to_wstring(static_cast<int>(::FileSize::Trace::NowMs() - start)) + L" ms");

        UpdateWorthBar();
        if (!m_list) ScheduleRebuild();
        if (m_worthAgain)
        {
            m_worthAgain = false;
            DrawUpWorthAsync();
        }
    }

    void MainWindow::IndexWorth()
    {
        m_worthAt.clear();
        m_worthInside.clear();
        for (std::size_t i = 0; i < m_worth.size(); ++i)
        {
            auto const& item = m_worth[i].Item;
            auto key = Lower(item.Path);
            // Into every folder above it, up to the drive.
            for (auto at = Core::ParentPath(key); !at.empty(); )
            {
                m_worthInside[at] += item.OnDisk;
                auto up = Core::ParentPath(at);
                if (up == at) break;
                at = std::move(up);
            }
            m_worthAt.emplace(std::move(key), i);
        }
    }

    std::vector<Core::SelectedItem> MainWindow::WorthUnder(std::wstring const& folder) const
    {
        std::vector<Core::SelectedItem> items;
        for (auto const& worth : m_worth)
            if (Within(worth.Item.Path, folder))
            {
                auto item = worth.Item;
                item.Note = worth.Tag;
                item.Source = std::wstring(WorthSource) + folder;
                items.push_back(std::move(item));
            }
        return items;
    }

    void MainWindow::UpdateWorthBar()
    {
        // On a drive's page only: a list's page is all of it already.
        auto items = m_list || !m_current ? std::vector<Core::SelectedItem>{} : WorthUnder(m_current->ViewRoot);
        if (items.empty())
        {
            WorthBar().Visibility(Visibility::Collapsed);
            return;
        }

        auto const& folder = m_current->ViewRoot;
        bool root = Core::SameName(folder, m_current->Info.Root);
        WorthText().Text(Strings::Format(L"WorthHere", { Format::Bytes(Core::SelectionOnDisk(items)),
                                                         root ? m_current->Info.Name : std::wstring(Leaf(folder)) }));

        // Nothing left to select: the button rests.
        std::unordered_set<std::wstring> selected;
        for (auto const& row : m_selection) selected.insert(Lower(row.Path));
        WorthSelectButton().IsEnabled(std::any_of(items.begin(), items.end(), [&](auto const& item)
        {
            return !selected.contains(Lower(item.Path));
        }));
        WorthBar().Visibility(Visibility::Visible);
    }

    void MainWindow::SelectWorth()
    {
        if (!m_current) return;
        std::unordered_set<std::wstring> selected;
        for (auto const& row : m_selection) selected.insert(Lower(row.Path));
        for (auto const& item : WorthUnder(m_current->ViewRoot))
            if (selected.insert(Lower(item.Path)).second) m_selection.push_back(RowFromStore(item));

        SetSelectionPaneOpen(true);
        TickSelectedRows();
        UpdateSelectionPanel();
        UpdateWorthBar();
    }

    void MainWindow::OpenWorthPage(std::wstring const& folder)
    {
        // Already drawn up: the page is whole at once.
        ++m_listGeneration;
        m_list = ListPage{};
        m_list->Loading = false;
        m_list->Scope = folder;
        for (auto const& item : WorthUnder(folder))
        {
            m_list->Hints[item.Path] = m_worth[m_worthAt.at(Lower(item.Path))].Note;
            m_list->Items.push_back(item);
        }
        m_folderRows.clear();
        FolderList().Items().Clear();
        ShowPage(Page::Drive);
        UpdateListBar();
        Rebuild();
    }

    void MainWindow::NoteWorth(RowData& row) const
    {
        if (m_worth.empty()) return;
        auto key = Lower(row.Path);
        if (auto at = m_worthAt.find(key); at != m_worthAt.end())
        {
            auto const& worth = m_worth[at->second];
            row.Note = worth.Tag;
            row.Hint = worth.Note;
            return;
        }
        if (row.Kind != RowKind::Folder) return;
        if (auto inside = m_worthInside.find(key); inside != m_worthInside.end() && inside->second > 0)
        {
            row.Note = Strings::Format(L"WorthInside", { Format::Bytes(inside->second) });
            row.Hint = row.Note;
        }
    }
}
