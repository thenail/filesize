#pragma once

#include "MainWindow.g.h"
#include "Row.h"
#include "Shell.h"
#include "DriveModel.h"
#include "Settings.h"
#include "SelectionStore.h"
#include "Suggestions.h"

namespace winrt::FileSize::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        /// The window property a second launch looks for (Main.cpp).
        static constexpr wchar_t InstanceProperty[] = L"FileSize.MainWindow";

        /// WM_COPYDATA's tag for a folder to show, sent by a second launch
        /// with --open=<folder>: "FSOP".
        static constexpr ULONG_PTR OpenMessage = 0x504F5346;

        MainWindow();

    private:
        /// One drive in the pane: its scan, and where the user is in it.
        struct DriveEntry
        {
            ::FileSize::Shell::Drive Info;
            std::unique_ptr<::FileSize::Core::DriveModel> Model;
            Microsoft::UI::Xaml::Controls::NavigationViewItem Item{ nullptr };

            /// A scan has been asked for this session.
            bool Scanned{};

            /// The folder the tables show, at the end of the breadcrumb.
            std::wstring ViewRoot;
            std::set<std::wstring> Expanded;
            /// Folders whose "more" line was clicked.
            std::set<std::wstring> ShowAll;

            /// The largest folders have been opened for a first look, or the
            /// user's own were brought back: either way, not again.
            bool AutoExpanded{};

            /// What a scan under way is expected to reach, on disk: the last
            /// scan's total, or the space in use. Its progress bar's end.
            std::uint64_t ScanGoal{};

            /// The scan what is worth deleting was last drawn up from, by
            /// when it finished: a new one draws it up again.
            std::int64_t WorthScan{ -1 };
        };

        /// A file in the one-list view, read from the disk.
        struct FlatFile
        {
            std::wstring Path;
            std::uint64_t Size{};
            std::uint64_t OnDisk{};
            std::int64_t Modified{};
        };

        /// A file as the folder table lists it, read from the disk.
        struct FileInfo
        {
            std::wstring Name;
            std::uint64_t Size{};
            std::uint64_t OnDisk{};
            std::int64_t Modified{};
        };

        // ---- MainWindow.xaml.cpp: the window, the drives, the summary, Settings

        void SetUpChrome();
        void RefreshDrives();
        void SelectDrive(DriveEntry* entry);
        DriveEntry* FindDrive(std::wstring const& root);
        void PumpScans();
        void OnDriveChanged(std::wstring const& root, ::FileSize::Core::DriveChange const& change);
        void OnDriveStatus(std::wstring const& root);
        void UpdateSummary();
        /// The page beside the pane: a drive, or Settings.
        enum class Page { Drive, Settings };
        void ShowPage(Page page);
        void SaveSettings();
        /// Shows a folder asked for from outside: --open, or a second launch.
        void OpenFromOutside(std::wstring path);
        void RestoreWindow();
        void RememberWindow();
        void Shutdown();
        static LRESULT CALLBACK SubclassProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

        // ---- MainWindow.Table.cpp: the rows

        std::vector<std::wstring> ShownColumns() const;
        std::vector<std::wstring> FittedColumns() const;
        void FitColumns();
        bool IsShown(::FileSize::Core::SortColumn sort) const;
        void SetColumns(std::vector<std::wstring> ids);
        void BuildHeader();
        void WireHeaderDrag(Microsoft::UI::Xaml::Controls::Button const& button, int index);
        /// A column's width: as the user dragged it, or its own.
        double ColumnWidth(std::wstring const& id) const;
        /// The grip on a column's left edge that resizes it.
        void AddColumnGrip(int index, std::wstring const& id);
        /// The heading's and every row's column, while it is dragged.
        void SetColumnWidth(int index, double width);
        int HeaderTargetAt(double x);
        void ShowColumnMenu(Microsoft::UI::Xaml::UIElement const& target, Windows::Foundation::Point const& at);
        fire_and_forget ChooseColumnsAsync();
        void UpdateHeaderGlyphs();
        void SortBy(::FileSize::Core::SortColumn column);
        void ScheduleRebuild();
        void Rebuild();
        std::vector<::FileSize::RowData> BuildFolderRows();
        std::vector<::FileSize::RowData> BuildFlatRows();
        fire_and_forget LoadFlatAsync(std::wstring key, std::vector<std::wstring> folders);
        bool Matches(std::wstring_view name) const;
        void AutoExpand();
        void ApplyRows(Microsoft::UI::Xaml::Controls::ListView const& list,
                       std::vector<com_ptr<Row>>& mirror, std::vector<::FileSize::RowData> rows);
        void UpdateCrumbs();
        void UpdateEmptyState(bool hasRows);
        bool EnsureFiles(std::wstring const& folder);
        fire_and_forget LoadFilesAsync(std::wstring folder);

        // ---- MainWindow.Selection.cpp: what is ticked, and the pane's edge

        void WireSelection();
        /// Ticks or unticks a row of the table: into the selection or out.
        void SetTicked(Row& row, bool ticked);
        void TickSelectedRows();
        void UpdateSelectionPanel();
        void RemoveFromSelection(std::wstring const& path);
        void ClearSelection();
        std::vector<::FileSize::RowData> Selection() const;
        /// From the file the MCP server writes too; reveal opens the pane.
        void ReloadSelection(bool reveal);
        void SaveSelectionFile();
        void SetSelectionPaneOpen(bool open);
        void WirePaneGrip();
        void PlacePaneGrip();
        /// A row for the selection lists, from what is kept on disk.
        static ::FileSize::RowData RowFromStore(::FileSize::Core::SelectedItem const& item);
        static ::FileSize::Core::SelectedItem RowToStore(::FileSize::RowData const& row);

        // ---- MainWindow.Suggestions.cpp: the pane's fixed lists, each a page

        /// Below the drives: what is worth deleting, one item per list.
        void AddSuggestionItems();
        /// Shows a list's page, then draws the list up.
        fire_and_forget OpenListAsync(int kind);
        /// Back to the drives: the list's page is left.
        void CloseList();
        /// Found items onto the list's page: some, while it is still being
        /// drawn up, or (done) the whole of it.
        void AddToList(int generation, std::vector<::FileSize::Core::Suggestion> const& found, bool done);
        /// A Selected pane group's heading: a list's name, "an AI app", a drive's.
        std::wstring SourceTitle(std::wstring const& group);
        std::vector<::FileSize::RowData> BuildListRows();
        /// The list's bar, and which of the page's parts show.
        void UpdateListBar();
        /// The heading's box: every item the list shows into the selection,
        /// or, all of them in it already, out again.
        void ToggleAllInList();
        /// The heading's box: shown on a list's page, ticked as its rows are.
        void UpdateHeaderTick();
        /// A file or folder among everything else in its drive's table: the
        /// folders down to it opened, and it scrolled into view.
        void RevealInTable(std::wstring const& path);
        static std::wstring SuggestionNote(::FileSize::Core::Suggestion const& suggestion);
        /// The reason in a word or two, beside a name.
        static std::wstring SuggestionTag(::FileSize::Core::Suggestion const& suggestion);
        /// A list's name, for the breadcrumb.
        static std::wstring ListTitle(int which);
        /// The list's page is the Recycle Bin's: shown, not ticked.
        bool OnRecycleBin() const;

        // What is worth deleting under the folder shown: every list's items
        // but the Recycle Bin's, drawn up in the background across all the
        // drives, and shown in the drive's table - a bar under the drive,
        // the reason beside each item, and how much is inside a folder.

        /// Draws it up again, after a moment: a scan has finished.
        void RefreshWorth();
        fire_and_forget DrawUpWorthAsync();
        /// m_worthAt and m_worthInside, from m_worth.
        void IndexWorth();
        /// What of it is under a folder (or is the folder).
        std::vector<::FileSize::Core::SelectedItem> WorthUnder(std::wstring const& folder) const;
        void UpdateWorthBar();
        /// All of it under the folder shown into the selection.
        void SelectWorth();
        /// A page of it under a folder, like a list's.
        void OpenWorthPage(std::wstring const& folder);
        /// A row of the drive's table: its reason, if it is worth deleting,
        /// or how much inside it is.
        void NoteWorth(::FileSize::RowData& row) const;

        // ---- MainWindow.Actions.cpp: what can be done to rows

        void WireTableEvents(Microsoft::UI::Xaml::Controls::ListView const& list);
        void UpdateCommands();
        void ToggleExpanded(::FileSize::RowData const& row, std::optional<bool> open = std::nullopt);
        void Open(::FileSize::RowData const& row);
        void OpenFolder(std::wstring const& path);
        void GoUp();
        void ShowInExplorer(std::wstring const& path);
        /// As a double-click in Explorer opens it.
        void OpenInShell(std::wstring const& path);
        void CopyPaths(std::vector<::FileSize::RowData> const& rows);
        void ShowProperties(std::wstring const& path);
        void ShowContextMenu(::FileSize::RowData const& row, Microsoft::UI::Xaml::UIElement const& target,
                             Windows::Foundation::Point const& at);
        fire_and_forget DeleteAsync(std::vector<::FileSize::RowData> rows, bool permanent);
        void AfterDelete(std::vector<::FileSize::Core::SelectedItem> const& items, bool permanent);
        /// What a delete did, above the table: freed, or moved to the
        /// Recycle Bin - which frees nothing until it is emptied.
        void ShowDeleted(std::uint64_t bytes, bool permanent);
        /// A delete for good under way: how many files have gone so far.
        void ShowDeleting(std::uint64_t files);
        fire_and_forget EmptyRecycleBinAsync();

        HWND m_hwnd{};
        HICON m_icon{};
        ::FileSize::Core::AppSettings m_settings;
        std::vector<std::unique_ptr<DriveEntry>> m_drives;
        DriveEntry* m_current{};
        bool m_loading{ true };
        bool m_closed{};

        std::vector<com_ptr<Row>> m_folderRows;

        /// What is ticked, from any folder on any drive, in the order it was
        /// ticked: what the buttons beside the table act on. By lower-case path.
        std::vector<::FileSize::RowData> m_selection;
        std::vector<com_ptr<Row>> m_selectionRows;
        /// Off for the one update that follows reading the file, which
        /// would only write the same back.
        bool m_savingSelection{ true };

        /// The list whose page shows in place of a drive's.
        struct ListPage
        {
            int Kind{ -1 };
            /// Still being drawn up: the page says so.
            bool Loading{ true };
            std::vector<::FileSize::Core::SelectedItem> Items;
            /// Each item's reason in full, by path: the items carry it short.
            std::unordered_map<std::wstring, std::wstring> Hints;
            /// What an item is called where its path does not say: the
            /// Recycle Bin's, by path.
            std::unordered_map<std::wstring, std::wstring> Names;
            /// The folder whose worth-deleting items this is (Kind -1), not
            /// one of the lists.
            std::wstring Scope;
        };
        std::optional<ListPage> m_list;
        /// Bumped each time a list is opened, so a slow one that finishes
        /// after another was picked is dropped.
        int m_listGeneration{};
        /// Set on closing, to stop comparing files for copies.
        std::shared_ptr<std::atomic<bool>> m_suggestCancel{ std::make_shared<std::atomic<bool>>(false) };
        /// What the caches list found: app data, but only a cache, so
        /// deleting it needs no "may stop working" warning.
        std::set<std::wstring> m_regenerates;

        /// One worth-deleting item, with its reason short and in full.
        struct WorthItem
        {
            ::FileSize::Core::SelectedItem Item;
            std::wstring Tag;
            std::wstring Note;
        };
        /// None inside another: a cache folder's files are not listed again.
        std::vector<WorthItem> m_worth;
        /// By lower-case path: which item a path is, and how much of it is
        /// inside a folder.
        std::unordered_map<std::wstring, std::size_t> m_worthAt;
        std::unordered_map<std::wstring, std::uint64_t> m_worthInside;
        bool m_worthRunning{};
        bool m_worthAgain{};

        /// The table scrolls to this row once it is there (RevealInTable).
        std::wstring m_scrollTo;

        /// The pane's edge being dragged: where from, and how wide it was.
        bool m_gripDragging{};
        double m_gripStartX{};
        double m_gripStartWidth{};
        std::vector<std::pair<::FileSize::Core::SortColumn, Microsoft::UI::Xaml::Controls::FontIcon>> m_sortGlyphs;
        std::vector<std::wstring> m_crumbPaths;
        /// The Name heading, and the box beside it on a list's page.
        Microsoft::UI::Xaml::Controls::Button m_nameHeading{ nullptr };
        Microsoft::UI::Xaml::Controls::CheckBox m_headerTick{ nullptr };

        /// The files of folders shown in the folder table, current drive.
        std::unordered_map<std::wstring, std::vector<FileInfo>> m_files;
        std::set<std::wstring> m_filesLoading;

        /// Every file under a folder, for the one-list view, by folder.
        std::unordered_map<std::wstring, std::vector<FlatFile>> m_flatFiles;
        std::set<std::wstring> m_flatLoading;

        /// What the filter box holds.
        std::wstring m_filter;

        /// The drive the hero row shows, so its picture is made once.
        std::wstring m_heroDrive;

        /// A heading being dragged to another place: which column, from
        /// where, whether it has moved far enough to count, and where it
        /// would land.
        struct HeaderDrag
        {
            int From{ -1 };
            double StartX{};
            bool Active{};
            int To{ -1 };
        };
        HeaderDrag m_headerDrag;
        struct ColumnResize
        {
            int Index{ -1 };
            double StartX{};
            double StartWidth{};
            double MaxWidth{};
            bool Moved{};
        };
        ColumnResize m_columnResize;

        /// The folder a click just opened in the table, and when: a
        /// double-click that began with it opens that folder in Explorer.
        std::wstring m_clickedFolder;
        ULONGLONG m_clickedAt{};
        /// The mouse went down on a heading: its button's click is not a sort.
        bool m_headerDragged{};
        Microsoft::UI::Xaml::Controls::Border m_dropMarker{ nullptr };

        /// How many of the chosen columns fit the window's width.
        std::size_t m_fitCount{ SIZE_MAX };

        Microsoft::UI::Dispatching::DispatcherQueueTimer m_rebuildTimer{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_statusTimer{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_spaceTimer{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_worthTimer{ nullptr };
    };
}

namespace winrt::FileSize::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
