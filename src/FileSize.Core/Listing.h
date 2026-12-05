#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "DirTree.h"

/// Reading one folder from the disk.
namespace FileSize::Core
{
    struct Entry
    {
        std::wstring_view Name;
        std::uint32_t Attributes{};
        std::uint64_t Size{};
        std::uint64_t OnDisk{};
        std::int64_t Modified{};
        /// Zero where the file system has no stable IDs.
        std::uint64_t FileId{};
        std::uint32_t ReparseTag{};

        bool IsFolder() const { return (Attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }

        /// A junction, symbolic link or mount point: somewhere else, under
        /// this name. OneDrive's folders are reparse points too, but not
        /// stand-ins for another place, and are walked into.
        bool IsLink() const;
    };

    /// Calls visit for each entry in the folder, "." and ".." aside. Returns
    /// 0, or the Windows error that stopped the listing: ERROR_ACCESS_DENIED
    /// for a folder this user may not open. Long paths are fine.
    ///
    /// Reads the folder's entries the way Explorer does, so no file is
    /// opened and nothing in OneDrive is downloaded.
    DWORD EnumerateFolder(std::wstring const& path, std::function<void(Entry const&)> const& visit);

    /// A folder's direct contents, summed as the tree keeps them.
    struct FolderListing
    {
        struct Folder
        {
            std::wstring Name;
            std::uint32_t Attributes{};
            std::int64_t Modified{};
            std::uint32_t Flags{};
        };

        DWORD Error{};
        std::vector<Folder> Folders;
        Totals Own;

        /// Files at least as large as the threshold given. Folder unset.
        std::vector<TopFile> Top;
    };

    /// Whether a file, by ID, is counted in another folder - a hard link -
    /// and so left out of this one. Empty counts everything.
    using SkipFile = std::function<bool(std::uint64_t fileId)>;

    FolderListing ListFolder(std::wstring const& path, std::uint64_t topThreshold, SkipFile const& skip = {});
}
