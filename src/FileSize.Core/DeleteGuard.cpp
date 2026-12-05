#include "pch.h"
#include "DeleteGuard.h"
#include "DirTree.h"

#include <ShlObj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace FileSize::Core
{
    namespace
    {
        std::wstring Trimmed(std::wstring_view path)
        {
            while (path.size() > 3 && path.back() == L'\\') path.remove_suffix(1);
            return std::wstring(path);
        }

        /// path is folder or inside it.
        bool IsWithin(std::wstring_view path, std::wstring_view folder)
        {
            if (folder.empty() || path.size() < folder.size()) return false;
            if (!SameName(path.substr(0, folder.size()), folder)) return false;
            return path.size() == folder.size() || folder.back() == L'\\' || path[folder.size()] == L'\\';
        }

        std::wstring Known(KNOWNFOLDERID const& id)
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path)) && path)
                result = path;
            CoTaskMemFree(path);
            return result;
        }

        bool IsDriveRoot(std::wstring_view path)
        {
            if (path.size() == 2 && path[1] == L':') return true;
            if (path.size() == 3 && path[1] == L':' && path[2] == L'\\') return true;

            // "\\server\share" and nothing below it.
            if (path.starts_with(LR"(\\)"))
            {
                auto rest = path.substr(2);
                auto slash = rest.find(L'\\');
                return slash == std::wstring_view::npos || rest.find(L'\\', slash + 1) == std::wstring_view::npos;
            }
            return false;
        }

        /// What every drive keeps at its root for Windows, whichever drive.
        bool IsSystemEntryAtRoot(std::wstring_view path)
        {
            if (path.size() < 4 || path[1] != L':' || path[2] != L'\\') return false;
            auto rest = path.substr(3);
            auto slash = rest.find(L'\\');
            auto top = rest.substr(0, slash);

            // Everything inside these is Windows' too.
            for (auto name : { L"System Volume Information", L"$Recycle.Bin", L"Recovery", L"$WinREAgent",
                               L"Boot", L"EFI", L"Config.Msi" })
                if (SameName(top, name)) return true;

            if (slash != std::wstring_view::npos) return false;
            for (auto name : { L"pagefile.sys", L"hiberfil.sys", L"swapfile.sys", L"bootmgr", L"BOOTNXT",
                               L"DumpStack.log.tmp", L"DumpStack.log" })
                if (SameName(top, name)) return true;
            return false;
        }
    }

    ProtectedFolders ProtectedFolders::ForThisPc()
    {
        ProtectedFolders folders;
        auto add = [](std::vector<std::wstring>& list, std::wstring path)
        {
            if (!path.empty()) list.push_back(Trimmed(path));
        };

        add(folders.Sealed, Known(FOLDERID_Windows));
        if (auto windows = Trimmed(Known(FOLDERID_Windows)); !windows.empty())
        {
            for (auto leftover : { L"SoftwareDistribution\\Download", L"Temp", L"Minidump", L"LiveKernelReports",
                                   L"ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization\\Cache" })
                folders.Leftovers.push_back(windows + L"\\" + leftover);
            folders.LeftoverFiles.push_back(windows + L"\\MEMORY.DMP");
        }

        add(folders.Kept, Known(FOLDERID_ProgramFiles));
        add(folders.Kept, Known(FOLDERID_ProgramFilesX86));
        add(folders.Kept, Known(FOLDERID_ProgramData));
        add(folders.Kept, Known(FOLDERID_UserProfiles));
        add(folders.Kept, Known(FOLDERID_Profile));
        add(folders.Kept, Known(FOLDERID_Public));
        add(folders.Kept, Known(FOLDERID_RoamingAppData));
        add(folders.Kept, Known(FOLDERID_LocalAppData));
        add(folders.Kept, Known(FOLDERID_LocalAppDataLow));
        add(folders.Kept, Known(FOLDERID_Desktop));
        add(folders.Kept, Known(FOLDERID_Documents));
        add(folders.Kept, Known(FOLDERID_Downloads));
        add(folders.Kept, Known(FOLDERID_Pictures));
        add(folders.Kept, Known(FOLDERID_Music));
        add(folders.Kept, Known(FOLDERID_Videos));

        add(folders.Careful, Known(FOLDERID_ProgramFiles));
        add(folders.Careful, Known(FOLDERID_ProgramFilesX86));
        add(folders.Careful, Known(FOLDERID_ProgramData));
        add(folders.Careful, Known(FOLDERID_RoamingAppData));
        add(folders.Careful, Known(FOLDERID_LocalAppData));
        add(folders.Careful, Known(FOLDERID_LocalAppDataLow));
        return folders;
    }

    DeleteRisk AssessDelete(std::wstring_view raw, ProtectedFolders const& folders)
    {
        auto path = Trimmed(raw);
        if (path.empty() || IsDriveRoot(path) || IsSystemEntryAtRoot(path)) return DeleteRisk::Refused;

        // What Windows leaves behind, though inside Windows: not the folders
        // themselves, what is in them.
        for (auto const& leftover : folders.Leftovers)
            if (path.size() > leftover.size() && IsWithin(path, leftover)) return DeleteRisk::Fine;
        for (auto const& file : folders.LeftoverFiles)
            if (SameName(path, file)) return DeleteRisk::Fine;

        for (auto const& sealed : folders.Sealed)
            if (IsWithin(path, sealed)) return DeleteRisk::Refused;

        // A folder that holds one Windows needs, or is one: deleting
        // C:\Users takes every profile with it.
        for (auto const* list : { &folders.Sealed, &folders.Kept })
            for (auto const& folder : *list)
                if (IsWithin(folder, path)) return DeleteRisk::Refused;

        for (auto const& careful : folders.Careful)
            if (IsWithin(path, careful)) return DeleteRisk::Caution;

        return DeleteRisk::Fine;
    }
}
