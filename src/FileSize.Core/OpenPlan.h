#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "DirTree.h"

/// How the folder table shows a saved selection among everything else on
/// its drive: which folder it opens at, which folders it opens in place so
/// every item is in view, and which show all they hold rather than stop at
/// a "more" line.
namespace FileSize::Core
{
    struct OpenPlan
    {
        /// The folder the items share - the table's top.
        std::wstring ViewRoot;
        /// The folders between that and each item, opened: an item's own
        /// folder is among them, so its neighbours show with it.
        std::vector<std::wstring> Expand;
        /// The items' folders small enough to show whole.
        std::vector<std::wstring> ShowAll;
    };

    /// For items on one drive (root: "C:\", or a tree's own root). Paths are
    /// spelled as the scan has them where it has them; without a tree - the
    /// scan not read yet - as given.
    OpenPlan PlanOpen(DirTree const* tree, std::wstring const& root, std::vector<std::wstring> const& paths,
                      std::size_t openLimit = 300, std::size_t showAllUpTo = 2000);
}
