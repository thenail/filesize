#include "pch.h"
#include "Watcher.h"
#include "DirTree.h"

namespace FileSize::Core
{
    Watcher::Watcher(std::wstring root, Callback callback) : m_root(std::move(root)), m_callback(std::move(callback))
    {
        m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_folder = CreateFileW(m_root.c_str(), FILE_LIST_DIRECTORY,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (m_folder == INVALID_HANDLE_VALUE || !m_stop) return;

        m_watching = true;
        m_thread = std::thread([this] { Run(); });
    }

    Watcher::~Watcher()
    {
        if (m_stop) SetEvent(m_stop);
        if (m_thread.joinable()) m_thread.join();
        if (m_folder != INVALID_HANDLE_VALUE) CloseHandle(m_folder);
        if (m_stop) CloseHandle(m_stop);
    }

    void Watcher::Run()
    {
        // 64 KB is the most a network share will take, and plenty locally:
        // the thread reads again as soon as a batch is handed over.
        std::vector<std::uint64_t> buffer(64 * 1024 / sizeof(std::uint64_t));
        auto bytes = static_cast<DWORD>(buffer.size() * sizeof(std::uint64_t));

        OVERLAPPED overlapped{};
        overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

        constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE;

        while (m_watching)
        {
            ResetEvent(overlapped.hEvent);
            if (!ReadDirectoryChangesW(m_folder, buffer.data(), bytes, TRUE, filter, nullptr, &overlapped, nullptr))
                break;

            HANDLE handles[] = { m_stop, overlapped.hEvent };
            DWORD woke = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (woke != WAIT_OBJECT_0 + 1)
            {
                CancelIoEx(m_folder, &overlapped);
                DWORD ignored = 0;
                GetOverlappedResult(m_folder, &overlapped, &ignored, TRUE);
                break;
            }

            DWORD returned = 0;
            if (!GetOverlappedResult(m_folder, &overlapped, &returned, FALSE))
                break;   // the folder is gone, or the drive with it

            if (returned == 0)
            {
                m_callback({}, true);
                continue;
            }

            // The folder each change happened in. A folder that was itself
            // added, removed or renamed shows up in its parent's listing.
            std::vector<std::wstring> folders;
            auto at = reinterpret_cast<std::byte const*>(buffer.data());
            for (;;)
            {
                auto info = reinterpret_cast<FILE_NOTIFY_INFORMATION const*>(at);
                std::wstring_view name{ info->FileName, info->FileNameLength / sizeof(wchar_t) };
                folders.push_back(ParentPath(JoinPath(m_root, name)));

                if (info->NextEntryOffset == 0) break;
                at += info->NextEntryOffset;
            }

            std::sort(folders.begin(), folders.end());
            folders.erase(std::unique(folders.begin(), folders.end()), folders.end());
            m_callback(folders, false);
        }

        m_watching = false;
        CloseHandle(overlapped.hEvent);
    }
}
