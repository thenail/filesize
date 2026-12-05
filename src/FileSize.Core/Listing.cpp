#include "pch.h"
#include "Listing.h"

namespace FileSize::Core
{
    namespace
    {
        /// "\\?\" in front, so paths past MAX_PATH open too.
        std::wstring Extended(std::wstring const& path)
        {
            if (path.starts_with(LR"(\\?\)")) return path;
            if (path.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + path.substr(2);

            std::wstring extended = LR"(\\?\)" + path;
            // "\\?\C:" is the volume, not its root folder.
            if (extended.size() == 6 && extended.back() == L':') extended += L'\\';
            return extended;
        }

        std::uint64_t IdOf(FILE_ID_128 const& id)
        {
            std::uint64_t low = 0, high = 0;
            std::memcpy(&low, id.Identifier, 8);
            std::memcpy(&high, id.Identifier + 8, 8);
            // NTFS fits in 64 bits; ReFS's 128 are folded, where a clash
            // between two files' IDs is not a practical worry.
            std::uint64_t folded = low ^ (high * 0x9E3779B97F4A7C15ull);
            return folded == 0 ? 1 : folded;
        }

        bool IsDots(wchar_t const* name, std::size_t length)
        {
            return (length == 1 && name[0] == L'.') || (length == 2 && name[0] == L'.' && name[1] == L'.');
        }

        /// Whether the file system answers FileIdExtdDirectoryInfo. Most do;
        /// FAT and some network shares do not, and get the older class.
        std::atomic<bool> g_fullInfoOnly{ false };
    }

    bool Entry::IsLink() const
    {
        return (Attributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(ReparseTag);
    }

    DWORD EnumerateFolder(std::wstring const& path, std::function<void(Entry const&)> const& visit)
    {
        HANDLE folder = CreateFileW(Extended(path).c_str(), FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (folder == INVALID_HANDLE_VALUE) return GetLastError();

        // 64 KB: big enough for a few hundred entries a call, and the most a
        // network share will take.
        std::vector<std::uint64_t> buffer(64 * 1024 / sizeof(std::uint64_t));
        auto bytes = static_cast<DWORD>(buffer.size() * sizeof(std::uint64_t));

        bool extended = !g_fullInfoOnly.load(std::memory_order_relaxed);
        DWORD error = 0;

        for (;;)
        {
            BOOL ok = GetFileInformationByHandleEx(folder, extended ? FileIdExtdDirectoryInfo : FileFullDirectoryInfo,
                                                   buffer.data(), bytes);
            if (!ok)
            {
                DWORD last = GetLastError();
                if (last == ERROR_NO_MORE_FILES) break;
                if (extended && (last == ERROR_INVALID_PARAMETER || last == ERROR_NOT_SUPPORTED ||
                                 last == ERROR_INVALID_FUNCTION))
                {
                    g_fullInfoOnly = true;
                    extended = false;
                    continue;
                }
                error = last;
                break;
            }

            auto at = reinterpret_cast<std::byte const*>(buffer.data());
            for (;;)
            {
                Entry entry;
                DWORD next = 0;
                if (extended)
                {
                    auto info = reinterpret_cast<FILE_ID_EXTD_DIR_INFO const*>(at);
                    next = info->NextEntryOffset;
                    std::size_t length = info->FileNameLength / sizeof(wchar_t);
                    if (!IsDots(info->FileName, length))
                    {
                        entry.Name = { info->FileName, length };
                        entry.Attributes = info->FileAttributes;
                        entry.Size = static_cast<std::uint64_t>(info->EndOfFile.QuadPart);
                        entry.OnDisk = static_cast<std::uint64_t>(info->AllocationSize.QuadPart);
                        entry.Modified = info->LastWriteTime.QuadPart;
                        entry.FileId = IdOf(info->FileId);
                        entry.ReparseTag = info->ReparsePointTag;
                        visit(entry);
                    }
                }
                else
                {
                    auto info = reinterpret_cast<FILE_FULL_DIR_INFO const*>(at);
                    next = info->NextEntryOffset;
                    std::size_t length = info->FileNameLength / sizeof(wchar_t);
                    if (!IsDots(info->FileName, length))
                    {
                        entry.Name = { info->FileName, length };
                        entry.Attributes = info->FileAttributes;
                        entry.Size = static_cast<std::uint64_t>(info->EndOfFile.QuadPart);
                        entry.OnDisk = static_cast<std::uint64_t>(info->AllocationSize.QuadPart);
                        entry.Modified = info->LastWriteTime.QuadPart;
                        // For a reparse point, the EA size field holds its tag.
                        if (info->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) entry.ReparseTag = info->EaSize;
                        visit(entry);
                    }
                }

                if (next == 0) break;
                at += next;
            }
        }

        CloseHandle(folder);
        return error;
    }

    FolderListing ListFolder(std::wstring const& path, std::uint64_t topThreshold, SkipFile const& skip)
    {
        FolderListing listing;

        listing.Error = EnumerateFolder(path, [&](Entry const& entry)
        {
            if (entry.IsFolder())
            {
                listing.Folders.push_back({ std::wstring(entry.Name), entry.Attributes, entry.Modified,
                                            entry.IsLink() ? NodeFlags::Link : 0u });
                return;
            }

            if (skip && entry.FileId != 0 && skip(entry.FileId)) return;

            listing.Own.Files += 1;
            listing.Own.Size += entry.Size;
            listing.Own.OnDisk += entry.OnDisk;

            if (entry.OnDisk > 0 && entry.OnDisk >= topThreshold)
                listing.Top.push_back({ NoNode, std::wstring(entry.Name), entry.Size, entry.OnDisk, entry.Modified });
        });

        return listing;
    }
}
