#include "pch.h"
#include "Deleter.h"

#include <shellapi.h>
#include <ShlObj.h>
#include <shobjidl.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace FileSize::Core
{
    namespace
    {
        bool Exists(std::wstring const& path)
        {
            return GetFileAttributesW((LR"(\\?\)" + path).c_str()) != INVALID_FILE_ATTRIBUTES ||
                   GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
        }

        template <typename T>
        struct Com
        {
            T* Pointer{};
            ~Com() { if (Pointer) Pointer->Release(); }
            T** operator&() { return &Pointer; }
            T* operator->() const { return Pointer; }
            explicit operator bool() const { return Pointer != nullptr; }
        };
    }

    DeleteResult DeleteItems(std::vector<std::wstring> const& paths, DeleteMode mode, HWND owner, bool quiet)
    {
        DeleteResult result;
        bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));

        {
            Com<IFileOperation> operation;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation))))
            {
                // Confirmed already, by the app.
                DWORD flags = FOF_NOCONFIRMATION;
                if (quiet) flags |= FOF_SILENT | FOF_NOERRORUI;
                else flags |= FOFX_SHOWELEVATIONPROMPT;
                if (mode == DeleteMode::Recycle)
                    flags |= FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | (quiet ? 0 : FOF_WANTNUKEWARNING);
                operation->SetOperationFlags(flags);
                if (owner) operation->SetOwnerWindow(owner);

                for (auto const& path : paths)
                {
                    Com<IShellItem> item;
                    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
                        operation->DeleteItem(item.Pointer, nullptr);
                }

                operation->PerformOperations();
                BOOL aborted = FALSE;
                operation->GetAnyOperationsAborted(&aborted);
                result.Aborted = aborted != FALSE;
            }
        }

        if (initialized) CoUninitialize();

        for (auto const& path : paths)
            if (Exists(path)) result.Remaining.push_back(path);
        return result;
    }

    // ---- for good, quickly

    namespace
    {
        /// The form every call below takes: no length limit, no name
        /// rewritten - a trailing dot or space is the file's own.
        std::wstring Extended(std::wstring const& path)
        {
            if (path.starts_with(LR"(\\?\)")) return path;
            if (path.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + path.substr(2);
            return LR"(\\?\)" + path;
        }

        /// Marks one file, empty folder or link for deleting, through a
        /// handle to it, not what it points to. With POSIX semantics, where
        /// the drive has them, its name goes at once, even while someone
        /// still has it open with sharing allowed - so its folder can go
        /// straight after.
        DWORD RemoveOne(std::wstring const& path)
        {
            HANDLE handle = CreateFileW(path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
                                        nullptr);
            if (handle == INVALID_HANDLE_VALUE) return GetLastError();

            FILE_DISPOSITION_INFO_EX ex{ FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                                         FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE };
            DWORD error = ERROR_SUCCESS;
            if (!SetFileInformationByHandle(handle, FileDispositionInfoEx, &ex, sizeof ex))
            {
                error = GetLastError();
                // FAT and older Windows know only the plain kind, which
                // takes the name when the last handle closes.
                if (error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED ||
                    error == ERROR_INVALID_FUNCTION)
                {
                    FILE_DISPOSITION_INFO plain{ TRUE };
                    error = SetFileInformationByHandle(handle, FileDispositionInfo, &plain, sizeof plain)
                                ? ERROR_SUCCESS : GetLastError();
                }
            }
            CloseHandle(handle);
            return error;
        }

        /// RemoveOne, again a few times while the answer may change: a
        /// virus scanner or the indexer has it for a moment, or a folder's
        /// last file is still going. Read-only, where the drive will not
        /// ignore it, is taken off once.
        bool Remove(std::wstring const& path)
        {
            bool cleared = false;
            for (int attempt = 0;; ++attempt)
            {
                DWORD error = RemoveOne(path);
                if (error == ERROR_SUCCESS || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return true;

                if (error == ERROR_ACCESS_DENIED && !cleared)
                {
                    cleared = true;
                    DWORD attributes = GetFileAttributesW(path.c_str());
                    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
                    {
                        SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
                        continue;
                    }
                }
                bool passing = error == ERROR_SHARING_VIOLATION || error == ERROR_DIR_NOT_EMPTY ||
                               error == ERROR_LOCK_VIOLATION || (error == ERROR_ACCESS_DENIED && attempt == 0);
                if (!passing || attempt >= 4) return false;
                static constexpr DWORD Waits[] = { 5, 20, 50, 100 };
                Sleep(Waits[attempt]);
            }
        }

        /// The walk, shared by the threads: folders still to read, and every
        /// folder met, to remove once they are empty.
        struct Walk
        {
            std::mutex Lock;
            std::condition_variable Changed;
            std::vector<std::wstring> Waiting;
            std::size_t Busy{};
            std::vector<std::wstring> Folders;
            std::atomic<std::uint64_t> Files{};
            bool Done{};
        };

        /// One folder's entries: files and links go now, folders are queued.
        void Empty(Walk& walk, std::wstring const& folder)
        {
            WIN32_FIND_DATAW data{};
            HANDLE find = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch,
                                           nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (find == INVALID_HANDLE_VALUE) return;

            std::vector<std::wstring> inner;
            do
            {
                std::wstring_view name = data.cFileName;
                if (name == L"." || name == L"..") continue;
                auto path = folder + L"\\" + data.cFileName;
                bool isFolder = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
                bool link = data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT;
                if (isFolder && !link)
                {
                    inner.push_back(std::move(path));
                }
                else if (Remove(path) && !isFolder)
                {
                    walk.Files.fetch_add(1, std::memory_order_relaxed);
                }
            } while (FindNextFileW(find, &data));
            FindClose(find);

            if (inner.empty()) return;
            std::lock_guard guard(walk.Lock);
            walk.Folders.insert(walk.Folders.end(), inner.begin(), inner.end());
            walk.Waiting.insert(walk.Waiting.end(), std::make_move_iterator(inner.begin()),
                                std::make_move_iterator(inner.end()));
            walk.Changed.notify_all();
        }

        void Work(Walk& walk)
        {
            for (;;)
            {
                std::wstring folder;
                {
                    std::unique_lock lock(walk.Lock);
                    walk.Changed.wait(lock, [&] { return walk.Done || !walk.Waiting.empty(); });
                    if (walk.Waiting.empty()) return;
                    folder = std::move(walk.Waiting.back());
                    walk.Waiting.pop_back();
                    ++walk.Busy;
                }
                Empty(walk, folder);
                std::lock_guard guard(walk.Lock);
                // The last folder read, and nothing more to read: done.
                if (--walk.Busy == 0 && walk.Waiting.empty())
                {
                    walk.Done = true;
                    walk.Changed.notify_all();
                }
            }
        }
    }

    DeleteResult DeleteForGood(std::vector<std::wstring> const& paths, DeleteProgress const& progress)
    {
        Walk walk;
        std::vector<std::wstring> top;
        for (auto const& path : paths)
        {
            // Never a drive, whatever the caller says.
            if (path.size() <= 3) continue;
            auto extended = Extended(path);
            DWORD attributes = GetFileAttributesW(extended.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) continue;
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            {
                walk.Folders.push_back(extended);
                walk.Waiting.push_back(std::move(extended));
            }
            else if (Remove(extended) && !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                walk.Files.fetch_add(1, std::memory_order_relaxed);
            }
        }

        if (!walk.Waiting.empty())
        {
            // A few at once: a solid-state drive answers many requests
            // together; more than eight gains nothing.
            unsigned count = std::clamp(std::thread::hardware_concurrency(), 2u, 8u);
            std::vector<std::thread> threads;
            for (unsigned i = 0; i < count; ++i) threads.emplace_back([&walk] { Work(walk); });

            // Here, how it goes, until the walk is done.
            {
                std::unique_lock lock(walk.Lock);
                while (!walk.Changed.wait_for(lock, std::chrono::milliseconds(100), [&] { return walk.Done; }))
                {
                    if (!progress) continue;
                    lock.unlock();
                    progress(walk.Files.load(std::memory_order_relaxed));
                    lock.lock();
                }
            }
            for (auto& thread : threads) thread.join();

            // Now empty, the deepest first, each before the one it is in.
            std::sort(walk.Folders.begin(), walk.Folders.end(), [](auto const& a, auto const& b)
            {
                return std::count(a.begin(), a.end(), L'\\') > std::count(b.begin(), b.end(), L'\\');
            });
            for (auto const& folder : walk.Folders) Remove(folder);
        }
        if (progress) progress(walk.Files.load());

        DeleteResult result;
        result.Deleted = walk.Files.load();
        for (auto const& path : paths)
            if (Exists(path)) result.Remaining.push_back(path);
        return result;
    }
}
