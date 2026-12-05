#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace FileSize::Core
{
    /// Tells of changes anywhere under a folder, as Windows reports them,
    /// for as long as it exists.
    ///
    /// The callback runs on the watcher's own thread with the folders whose
    /// contents changed. Windows drops the details when changes come faster
    /// than they can be read; then the callback gets overflow and no folders,
    /// and only a new scan can tell what happened.
    class Watcher
    {
    public:
        using Callback = std::function<void(std::vector<std::wstring> const& folders, bool overflow)>;

        Watcher(std::wstring root, Callback callback);
        ~Watcher();

        Watcher(Watcher const&) = delete;
        Watcher& operator=(Watcher const&) = delete;

        /// False once the folder has gone - a drive pulled out - or could
        /// not be watched at all.
        bool IsWatching() const { return m_watching; }

    private:
        void Run();

        std::wstring m_root;
        Callback m_callback;
        HANDLE m_stop{};
        HANDLE m_folder{ INVALID_HANDLE_VALUE };
        std::atomic<bool> m_watching{ false };
        std::thread m_thread;
    };
}
