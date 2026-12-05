#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Json.h"

namespace FileSize::Core
{
    /// The columns a table can be sorted by.
    enum class SortColumn
    {
        Name,
        OnDisk,
        Size,
        Files,
        Folders,
        Modified,
        Type,
    };

    /// Where the window was, in physical pixels, to open there again.
    struct WindowPlacement
    {
        bool Known{};
        int X{};
        int Y{};
        int Width{};
        int Height{};
        bool Maximized{};
    };

    /// Where the user was in a drive: the folder open in the breadcrumb, and
    /// the folders opened in place under it.
    struct DriveState
    {
        std::wstring ViewRoot;
        std::vector<std::wstring> Expanded;
    };

    /// Persisted preferences, as JSON in %APPDATA%\FileSize\settings.json.
    /// A file that cannot be read gives the defaults: forgetting a
    /// preference beats refusing to start.
    struct AppSettings
    {
        /// Removable, network and optical drives too, not only fixed ones.
        bool OtherDrives{ false };

        SortColumn Sort{ SortColumn::OnDisk };
        bool Descending{ true };

        /// The drive last looked at, so the app opens on it again.
        std::wstring LastDrive;

        /// The table's columns after Name, in order, by id: "onDisk",
        /// "share", "size", "files", "folders", "modified", "type".
        std::vector<std::wstring> Columns = DefaultColumns();

        /// Files and Folders are there to add, not shown at first.
        static std::vector<std::wstring> DefaultColumns()
        {
            return { L"onDisk", L"share", L"size", L"modified" };
        }

        /// Widths the user dragged columns to, by id; the others keep
        /// their own.
        std::map<std::wstring, double> ColumnWidths;

        /// Every file under the open folder in one list, rather than the tree.
        bool FlatList{ false };

        WindowPlacement Window;

        /// The navigation pane's width, as the user dragged it.
        int PaneWidth{ 320 };

        /// The Selected side pane is out.
        bool SelectionOpen{ true };

        /// By drive root, "C:\".
        std::map<std::wstring, DriveState> Drives;

        /// No more expanded folders than this are kept per drive.
        static constexpr std::size_t ExpandedLimit = 300;

        static std::wstring DefaultDirectory();
        static std::wstring DefaultPath();

        /// Where saved scans go: %LOCALAPPDATA%\FileSize\Scans. Local, not
        /// roaming - they describe this PC's drives.
        static std::wstring ScanDirectory();

        static AppSettings Load(std::optional<std::wstring> const& path = std::nullopt);
        bool Save(std::optional<std::wstring> const& path = std::nullopt) const;

        static AppSettings FromJson(Json::Value const& root);
        Json::Value ToJson() const;
    };
}
