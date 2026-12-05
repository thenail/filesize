#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// What is selected for deleting - by the user ticking rows, or by an AI app
/// through the MCP server - kept in one file both read and write, so it
/// survives a restart and the two always show the same list.
namespace FileSize::Core
{
    struct SelectedItem
    {
        std::wstring Path;
        bool IsFolder{};
        std::uint64_t Size{};
        std::uint64_t OnDisk{};
        std::int64_t Modified{};
        /// Why it is worth deleting, when an AI app suggested it.
        std::wstring Note;
        /// Where it was picked: "list:0" for one of the app's lists, "ai"
        /// for an AI app, or nothing for its drive's table. The Selected pane
        /// groups by it.
        std::wstring Source;
    };

    /// %LOCALAPPDATA%\FileSize\selection.json
    std::wstring SelectionPath();

    /// What is in the file; nothing when there is no file or it cannot be read.
    std::vector<SelectedItem> LoadSelection(std::wstring const& path);

    /// Through a temporary file, so a reader never sees half a list.
    bool SaveSelection(std::wstring const& path, std::vector<SelectedItem> const& items);

    /// The space the items take together, a file inside a selected folder
    /// counted once - with the folder.
    std::uint64_t SelectionOnDisk(std::vector<SelectedItem> const& items);

    /// The window message that tells a running File Size the file changed:
    /// WM_COPYDATA with this tag, "FSSL".
    inline constexpr std::uintptr_t SelectionChangedMessage = 0x4C535346;

}
