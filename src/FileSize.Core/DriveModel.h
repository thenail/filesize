#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "DirTree.h"
#include "Scanner.h"

namespace FileSize::Core
{
    class Watcher;

    struct DriveStatus
    {
        /// Reading the saved scan.
        bool Loading{};
        bool HasTree{};
        bool Scanning{};
        /// The tree shown is the scan still running, growing as it goes.
        bool Live{};
        /// Following changes as they happen.
        bool Watching{};
        /// The tree is the saved scan, not yet scanned again this session.
        bool Saved{};
        /// When the tree's scan finished, as FILETIME; 0 for none.
        std::int64_t ScanTime{};
        /// How far the running scan has got.
        std::uint64_t Folders{};
        std::uint64_t Files{};
        std::uint64_t OnDisk{};
    };

    struct DriveChange
    {
        /// A new tree: anything may have changed.
        bool Everything{};
        /// Folders whose own contents changed.
        std::vector<std::wstring> Folders;
    };

    /// One drive's (or folder's) scan, kept current.
    ///
    /// Everything slow happens on the model's own thread, one thing at a
    /// time: reading the saved scan, scanning, and reading again the folders
    /// the watcher says have changed. That thread is the only one that
    /// changes the tree, and it does so under the lock that Read takes, so
    /// the UI always sees a whole tree.
    class DriveModel
    {
    public:
        /// cacheFile: where the scan is kept between sessions. watch: follow
        /// changes - not for removable drives, where a watch would stop
        /// Windows from ejecting them.
        DriveModel(std::wstring root, std::wstring cacheFile, bool watch);

        /// Stops, and saves the tree if it changed since it was saved.
        ~DriveModel();

        DriveModel(DriveModel const&) = delete;
        DriveModel& operator=(DriveModel const&) = delete;

        std::wstring const& Root() const { return m_root; }

        /// f(DirTree const*) with the lock held. The tree is null until
        /// there is one.
        template <typename F>
        decltype(auto) Read(F&& f) const
        {
            std::scoped_lock lock{ m_lock };
            return f(static_cast<DirTree const*>(m_live ? m_live : m_tree.get()));
        }

        DriveStatus Status() const;

        /// Reads the saved scan, then scans afresh if asked to.
        void Start(bool scan);

        /// Live: show the tree as it is scanned rather than the old one
        /// until it is done. A drive with no tree yet is always live.
        void Rescan(bool live = false);
        void CancelScan();

        /// Folders to read again, e.g. after deleting from them. Soon skips
        /// the pause that lets a burst of changes settle.
        void Refresh(std::vector<std::wstring> const& folders, bool soon);

        /// Both run on the model's thread, outside the lock.
        std::function<void(DriveChange const&)> Changed;
        std::function<void()> StatusChanged;

    private:
        void Run();
        void Load();
        void FullScan(bool live);
        void ProcessRefreshes(std::vector<std::wstring> folders);
        void Notify(DriveChange const& change);
        void NotifyStatus();

        std::wstring m_root;
        std::wstring m_cacheFile;
        std::uint32_t m_serial{};

        mutable std::mutex m_lock;   // the tree, for readers
        std::unique_ptr<DirTree> m_tree;
        DirTree* m_live{};

        std::mutex m_queueLock;      // everything below, up to the thread
        std::condition_variable m_wake;
        bool m_stop{};
        bool m_loadWanted{};
        bool m_scanWanted{};
        bool m_liveWanted{};
        std::chrono::steady_clock::time_point m_rescanAt{};
        std::set<std::wstring> m_pending;
        std::chrono::steady_clock::time_point m_firstPending{};
        std::chrono::steady_clock::time_point m_lastPending{};
        bool m_soon{};

        std::atomic<bool> m_cancel{};
        std::atomic<bool> m_loading{};
        std::atomic<bool> m_scanning{};
        std::atomic<bool> m_saved{};
        bool m_dirty{};
        ScanProgress m_progress;

        std::unique_ptr<Watcher> m_watcher;
        std::thread m_thread;
    };
}
