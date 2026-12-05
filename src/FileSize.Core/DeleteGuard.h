#pragma once

#include <string>
#include <string_view>
#include <vector>

/// What File Size will delete, and what it asks twice about.
namespace FileSize::Core
{
    enum class DeleteRisk
    {
        /// An ordinary file or folder.
        Fine,
        /// Belongs to installed programs or app data: deleting it can break
        /// something, so the confirmation says so.
        Caution,
        /// Windows itself, a drive, or a folder Windows needs, such as Users
        /// or Program Files. Not offered at all.
        Refused,
    };

    struct ProtectedFolders
    {
        /// Refused, with everything inside them.
        std::vector<std::wstring> Sealed;
        /// Refused themselves, but what is inside is the user's to remove.
        std::vector<std::wstring> Kept;
        /// What is inside them is Caution.
        std::vector<std::wstring> Careful;

        /// What is in them is the user's to remove, though they are inside
        /// a sealed folder: what Windows leaves and fills again by itself -
        /// its updates' downloads, temporary files, crash dumps.
        std::vector<std::wstring> Leftovers;
        /// Single files of the same kind: Windows' MEMORY.DMP.
        std::vector<std::wstring> LeftoverFiles;

        /// This PC's: the Windows folder, Program Files, ProgramData, Users,
        /// the user's profile and AppData, and the drives' system folders.
        static ProtectedFolders ForThisPc();
    };

    DeleteRisk AssessDelete(std::wstring_view path, ProtectedFolders const& folders);
}
