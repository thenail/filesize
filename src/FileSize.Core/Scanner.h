#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "DirTree.h"

namespace FileSize::Core
{
    /// Counts as a scan goes, for showing it is getting somewhere.
    struct ScanProgress
    {
        std::atomic<std::uint64_t> Folders{};
        std::atomic<std::uint64_t> Files{};
        std::atomic<std::uint64_t> OnDisk{};

        void Reset()
        {
            Folders = 0;
            Files = 0;
            OnDisk = 0;
        }
    };

    /// Walks every folder under a root, several at a time: a solid-state
    /// drive answers many requests at once far faster than one after the
    /// other, and a spinning one is no slower for a handful.
    ///
    /// Files with more than one name (hard links; Windows itself is full of
    /// them) are counted once, in the first folder they are found in.
    ///
    /// Returns null when cancelled. A root that cannot be listed gives a
    /// tree of one empty folder flagged NoAccess.
    ///
    /// To watch the tree grow: pass the lock its readers take, and publish,
    /// which is given the tree before the scan starts - every folder's sums
    /// are then kept up to date as files are found, under that lock - and
    /// null before a cancelled scan's tree goes away.
    std::unique_ptr<DirTree> Scan(std::wstring const& root, std::atomic<bool> const& cancel,
                                  ScanProgress* progress = nullptr, unsigned threads = 0,
                                  std::mutex* treeLock = nullptr,
                                  std::function<void(DirTree*)> const& publish = {});
}
