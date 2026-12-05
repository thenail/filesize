#include "pch.h"
#include "DriveModel.h"
#include "Listing.h"
#include "Watcher.h"

namespace FileSize::Core
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        /// A burst of changes - an unzip, a build - settles before the
        /// folders are read, but never waits more than the longer pause.
        constexpr auto Quiet = std::chrono::milliseconds(800);
        constexpr auto Longest = std::chrono::seconds(3);

        /// After Windows dropped changes, the scan waits for a quiet moment.
        constexpr auto RescanDelay = std::chrono::seconds(10);

        bool IsGone(DWORD error)
        {
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY ||
                   error == ERROR_INVALID_NAME;
        }
    }

    DriveModel::DriveModel(std::wstring root, std::wstring cacheFile, bool watch)
        : m_root(std::move(root)), m_cacheFile(std::move(cacheFile))
    {
        if (m_root.size() > 3 && m_root.back() == L'\\') m_root.pop_back();

        DWORD serial = 0;
        if (GetVolumeInformationW(JoinPath(m_root, L"").c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0))
            m_serial = serial;

        if (watch)
        {
            m_watcher = std::make_unique<Watcher>(m_root, [this](std::vector<std::wstring> const& folders, bool overflow)
            {
                std::scoped_lock lock{ m_queueLock };
                if (overflow)
                {
                    m_rescanAt = Clock::now() + RescanDelay;
                }
                else
                {
                    auto now = Clock::now();
                    if (m_pending.empty()) m_firstPending = now;
                    m_lastPending = now;
                    m_pending.insert(folders.begin(), folders.end());
                }
                m_wake.notify_all();
            });
        }

        m_thread = std::thread([this] { Run(); });
    }

    DriveModel::~DriveModel()
    {
        // The watcher first: its callback feeds the thread.
        m_watcher.reset();

        {
            std::scoped_lock lock{ m_queueLock };
            m_stop = true;
            m_cancel = true;
        }
        m_wake.notify_all();
        m_thread.join();

        if (m_dirty && m_tree)
            m_tree->Save(m_cacheFile);
    }

    DriveStatus DriveModel::Status() const
    {
        DriveStatus status;
        status.Loading = m_loading;
        status.Scanning = m_scanning;
        status.Saved = m_saved;
        status.Watching = m_watcher && m_watcher->IsWatching();
        status.Folders = m_progress.Folders;
        status.Files = m_progress.Files;
        status.OnDisk = m_progress.OnDisk;

        std::scoped_lock lock{ m_lock };
        status.HasTree = m_tree != nullptr || m_live != nullptr;
        status.Live = m_live != nullptr;
        status.ScanTime = m_live ? 0 : m_tree ? m_tree->ScanTime : 0;
        return status;
    }

    void DriveModel::Start(bool scan)
    {
        {
            std::scoped_lock lock{ m_queueLock };
            m_loadWanted = true;
            m_scanWanted = m_scanWanted || scan;
        }
        m_wake.notify_all();
    }

    void DriveModel::Rescan(bool live)
    {
        {
            std::scoped_lock lock{ m_queueLock };
            m_scanWanted = true;
            m_liveWanted = m_liveWanted || live;
        }
        m_wake.notify_all();
    }

    void DriveModel::CancelScan()
    {
        std::scoped_lock lock{ m_queueLock };
        m_scanWanted = false;
        m_rescanAt = {};
        if (m_scanning) m_cancel = true;
    }

    void DriveModel::Refresh(std::vector<std::wstring> const& folders, bool soon)
    {
        {
            std::scoped_lock lock{ m_queueLock };
            auto now = Clock::now();
            if (m_pending.empty()) m_firstPending = now;
            m_lastPending = now;
            m_pending.insert(folders.begin(), folders.end());
            m_soon = m_soon || soon;
        }
        m_wake.notify_all();
    }

    void DriveModel::Notify(DriveChange const& change)
    {
        if (Changed) Changed(change);
    }

    void DriveModel::NotifyStatus()
    {
        if (StatusChanged) StatusChanged();
    }

    void DriveModel::Run()
    {
        std::unique_lock guard{ m_queueLock };
        while (!m_stop)
        {
            auto now = Clock::now();

            if (m_loadWanted)
            {
                m_loadWanted = false;
                guard.unlock();
                Load();
                guard.lock();
                continue;
            }

            if (m_rescanAt != Clock::time_point{} && now >= m_rescanAt)
            {
                m_rescanAt = {};
                m_scanWanted = true;
            }

            if (m_scanWanted)
            {
                m_scanWanted = false;
                m_cancel = false;
                bool live = m_liveWanted;
                m_liveWanted = false;
                guard.unlock();
                FullScan(live);
                guard.lock();
                continue;
            }

            if (!m_pending.empty() && (m_soon || now - m_lastPending >= Quiet || now - m_firstPending >= Longest))
            {
                std::vector<std::wstring> folders(m_pending.begin(), m_pending.end());
                m_pending.clear();
                m_soon = false;
                guard.unlock();
                ProcessRefreshes(std::move(folders));
                guard.lock();
                continue;
            }

            // Asleep until there is something to do, or the next change has
            // had its pause.
            auto until = Clock::time_point::max();
            if (!m_pending.empty()) until = std::min(m_lastPending + Quiet, m_firstPending + Longest);
            if (m_rescanAt != Clock::time_point{}) until = std::min(until, m_rescanAt);

            if (until == Clock::time_point::max())
                m_wake.wait(guard);
            else
                m_wake.wait_until(guard, until);
        }
    }

    void DriveModel::Load()
    {
        m_loading = true;
        NotifyStatus();

        auto tree = DirTree::Load(m_cacheFile);
        if (tree && (!SameName(tree->RootPath(), m_root) || (m_serial && tree->VolumeSerial != m_serial)))
            tree.reset();

        bool loaded = false;
        {
            std::scoped_lock lock{ m_lock };
            if (!m_tree && tree)
            {
                m_tree = std::move(tree);
                loaded = true;
            }
        }

        m_saved = loaded;
        m_loading = false;
        if (loaded) Notify({ true, {} });
        NotifyStatus();
    }

    void DriveModel::FullScan(bool live)
    {
        m_progress.Reset();
        m_scanning = true;
        NotifyStatus();

        // Shown as it grows: the first scan, or one asked for by hand. The
        // scan at startup leaves the saved one up until it has something
        // whole to replace it with.
        live = live || !m_tree;
        std::function<void(DirTree*)> publish;
        if (live)
        {
            publish = [this](DirTree* tree)
            {
                {
                    std::scoped_lock lock{ m_lock };
                    m_live = tree;
                }
                Notify({ true, {} });
            };
        }

        auto tree = Scan(m_root, m_cancel, &m_progress, 0, live ? &m_lock : nullptr, publish);
        bool replaced = tree != nullptr;
        if (replaced)
        {
            tree->VolumeSerial = m_serial;
            tree->Save(m_cacheFile);

            std::scoped_lock lock{ m_lock };
            m_tree = std::move(tree);
            m_live = nullptr;
            m_dirty = false;
        }

        m_scanning = false;
        m_cancel = false;
        if (replaced)
        {
            m_saved = false;
            Notify({ true, {} });
        }
        NotifyStatus();
    }

    void DriveModel::ProcessRefreshes(std::vector<std::wstring> folders)
    {
        // Only this thread changes the tree, so it reads it without the lock
        // and takes the lock only to write.
        DirTree* tree = m_tree.get();
        if (!tree) return;

        // Shallowest first: a folder read again with its new subfolders
        // scanned makes the deeper changes inside them current already.
        std::sort(folders.begin(), folders.end(),
                  [](std::wstring const& a, std::wstring const& b) { return a.size() < b.size(); });
        std::deque<std::wstring> queue(folders.begin(), folders.end());

        std::vector<std::wstring> done;
        auto seen = [&](std::wstring const& path)
        {
            return std::any_of(done.begin(), done.end(), [&](std::wstring const& d) { return SameName(d, path); });
        };

        auto upward = [&](std::wstring const& path)
        {
            auto parent = ParentPath(path);
            if (!parent.empty() && parent.size() < path.size() && parent.size() >= m_root.size())
                queue.push_back(parent);
        };

        DriveChange change;
        while (!queue.empty() && !m_stop)
        {
            std::wstring path = std::move(queue.front());
            queue.pop_front();
            if (seen(path)) continue;
            done.push_back(path);

            NodeId id = tree->Find(path);
            if (id == NoNode)
            {
                // New since the scan, or inside something new: the folder
                // above it will find it.
                upward(path);
                continue;
            }
            if ((*tree)[id].Flags & NodeFlags::Link) continue;

            auto const& links = tree->HardLinks();
            auto listing = ListFolder(path, tree->TopFileThreshold(), [&](std::uint64_t fileId)
            {
                auto it = links.find(fileId);
                return it != links.end() && it->second != id && tree->IsLive(it->second);
            });

            if (IsGone(listing.Error))
            {
                upward(path);
                continue;
            }

            // Subfolders that are new get a scan of their own, outside the
            // lock: an unzip can bring thousands of folders at once.
            struct Added
            {
                FolderListing::Folder Folder;
                std::unique_ptr<DirTree> Tree;
            };
            std::vector<Added> added;
            for (auto const& folder : listing.Folders)
            {
                if (tree->FindChild(id, folder.Name) != NoNode) continue;

                std::unique_ptr<DirTree> sub;
                if (folder.Flags & NodeFlags::Link)
                {
                    sub = std::make_unique<DirTree>(JoinPath(path, folder.Name));
                    sub->SetFlags(0, NodeFlags::Link);
                    sub->SumTotals();
                }
                else
                {
                    sub = Scan(JoinPath(path, folder.Name), m_cancel, nullptr, 2);
                    if (!sub) return;   // stopping
                }
                added.push_back({ folder, std::move(sub) });
            }

            {
                std::scoped_lock lock{ m_lock };

                auto flags = (*tree)[id].Flags & ~NodeFlags::NoAccess;
                if (listing.Error != 0) flags |= NodeFlags::NoAccess;
                tree->UpdateFolder(id, (*tree)[id].Attributes, (*tree)[id].Modified, flags);
                tree->ReplaceOwn(id, listing.Own);

                // A listing that failed says nothing about the subfolders.
                if (listing.Error == 0)
                {
                    for (NodeId child : tree->Children(id))
                    {
                        auto name = tree->Name(child);
                        auto it = std::find_if(listing.Folders.begin(), listing.Folders.end(),
                                               [&](FolderListing::Folder const& f) { return SameName(f.Name, name); });
                        if (it == listing.Folders.end())
                            tree->Remove(child);
                        else
                            tree->UpdateFolder(child, it->Attributes, it->Modified,
                                               ((*tree)[child].Flags & NodeFlags::NoAccess) | it->Flags);
                    }
                }

                for (auto& a : added)
                    tree->Graft(id, *a.Tree, a.Folder.Name, a.Folder.Attributes, a.Folder.Modified);

                tree->DropTopFilesIn(id);
                for (auto& file : listing.Top)
                    file.Folder = id;
                tree->OfferTopFiles(std::move(listing.Top));

                m_dirty = true;
            }

            change.Folders.push_back(path);
        }

        if (!change.Folders.empty()) Notify(change);
    }
}
