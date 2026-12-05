#include "pch.h"
#include "Scanner.h"
#include "Listing.h"

namespace FileSize::Core
{
    namespace
    {
        /// File ID -> the folder that counts the file. Open addressing in
        /// shards, each with its own lock: a drive has a million files or
        /// more, and a node-based map would need several times the memory.
        class FileIdTable
        {
        public:
            /// The folder already counting the file, or NoNode if this is
            /// the first time it is seen (and folder now counts it).
            NodeId Claim(std::uint64_t id, NodeId folder)
            {
                auto& shard = m_shards[Mix(id) % ShardCount];
                std::scoped_lock lock{ shard.Lock };

                if ((shard.Used + 1) * 4 > shard.Slots.size() * 3) Grow(shard);

                std::size_t mask = shard.Slots.size() - 1;
                for (std::size_t at = (Mix(id) / ShardCount) & mask;; at = (at + 1) & mask)
                {
                    auto& slot = shard.Slots[at];
                    if (slot.Id == id) return slot.Folder;
                    if (slot.Id == 0)
                    {
                        slot = { id, folder };
                        ++shard.Used;
                        return NoNode;
                    }
                }
            }

        private:
            static constexpr std::size_t ShardCount = 64;

            struct Slot
            {
                std::uint64_t Id{};
                NodeId Folder{ NoNode };
            };

            struct Shard
            {
                std::mutex Lock;
                std::vector<Slot> Slots;
                std::size_t Used{};
            };

            static std::uint64_t Mix(std::uint64_t id)
            {
                id ^= id >> 33;
                id *= 0xff51afd7ed558ccdull;
                id ^= id >> 33;
                return id;
            }

            static void Grow(Shard& shard)
            {
                std::vector<Slot> old = std::move(shard.Slots);
                shard.Slots.assign(std::max<std::size_t>(1024, old.size() * 2), Slot{});
                std::size_t mask = shard.Slots.size() - 1;
                for (auto const& slot : old)
                {
                    if (slot.Id == 0) continue;
                    for (std::size_t at = (Mix(slot.Id) / ShardCount) & mask;; at = (at + 1) & mask)
                    {
                        if (shard.Slots[at].Id == 0)
                        {
                            shard.Slots[at] = slot;
                            break;
                        }
                    }
                }
            }

            Shard m_shards[ShardCount];
        };

        struct Work
        {
            NodeId Folder;
            std::wstring Path;
        };
    }

    std::unique_ptr<DirTree> Scan(std::wstring const& root, std::atomic<bool> const& cancel, ScanProgress* progress,
                                  unsigned threads, std::mutex* treeLock, std::function<void(DirTree*)> const& publish)
    {
        auto tree = std::make_unique<DirTree>(root);

        // One core left for the window, which reads the tree as it grows.
        if (threads == 0) threads = std::clamp(std::thread::hardware_concurrency() - 1, 2u, 8u);

        std::mutex ownLock;
        std::mutex& lock = treeLock ? *treeLock : ownLock;   // the tree, the queue and the counters below
        bool live = static_cast<bool>(publish);
        std::condition_variable wake;
        std::deque<Work> queue{ { 0, tree->RootPath() } };
        std::size_t busy = 0;
        std::atomic<std::uint64_t> topThreshold{ 0 };
        FileIdTable ids;

        auto worker = [&]
        {
            // Below the window: a scan is never in a hurry the way a click is.
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

            std::unique_lock guard{ lock };
            for (;;)
            {
                wake.wait(guard, [&] { return !queue.empty() || busy == 0 || cancel; });
                if (cancel || queue.empty()) break;

                Work work = std::move(queue.back());   // depth first: keeps the queue short
                queue.pop_back();
                ++busy;
                guard.unlock();

                std::vector<std::pair<std::uint64_t, NodeId>> links;
                auto listing = ListFolder(work.Path, topThreshold.load(std::memory_order_relaxed),
                                          [&](std::uint64_t id)
                                          {
                                              NodeId owner = ids.Claim(id, work.Folder);
                                              if (owner == NoNode || owner == work.Folder) return false;
                                              links.emplace_back(id, owner);
                                              return true;
                                          });

                if (progress)
                {
                    progress->Folders += 1;
                    progress->Files += listing.Own.Files;
                    progress->OnDisk += listing.Own.OnDisk;
                }

                guard.lock();

                if (listing.Error != 0)
                    tree->SetFlags(work.Folder, (*tree)[work.Folder].Flags | NodeFlags::NoAccess);

                tree->SetOwn(work.Folder, listing.Own);
                if (live)
                {
                    Totals own = listing.Own;
                    own.Folders = listing.Folders.size();
                    tree->Accumulate(work.Folder, own);
                }
                for (auto const& [id, owner] : links)
                    tree->AddHardLink(id, owner);

                for (auto& file : listing.Top)
                    file.Folder = work.Folder;
                tree->OfferTopFiles(std::move(listing.Top));
                topThreshold = tree->TopFileThreshold();

                for (auto const& folder : listing.Folders)
                {
                    NodeId child = tree->AddFolder(work.Folder, folder.Name, folder.Attributes, folder.Modified,
                                                   folder.Flags);
                    if (!(folder.Flags & NodeFlags::Link))
                        queue.push_back({ child, JoinPath(work.Path, folder.Name) });
                }

                --busy;
                wake.notify_all();
            }
            wake.notify_all();
        };

        if (live) publish(tree.get());

        std::vector<std::thread> pool;
        for (unsigned i = 0; i < threads; ++i)
            pool.emplace_back(worker);
        for (auto& thread : pool)
            thread.join();

        if (cancel)
        {
            if (live) publish(nullptr);
            return nullptr;
        }

        std::unique_lock finishing{ lock };
        tree->SumTotals();

        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        tree->ScanTime = static_cast<std::int64_t>((static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime);

        // The root's own entry, which nothing above it listed.
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (GetFileAttributesExW(tree->RootPath().c_str(), GetFileExInfoStandard, &data))
            tree->UpdateFolder(0, data.dwFileAttributes,
                               static_cast<std::int64_t>((static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                                                         data.ftLastWriteTime.dwLowDateTime),
                               (*tree)[0].Flags);

        return tree;
    }
}
