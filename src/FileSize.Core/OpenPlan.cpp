#include "pch.h"
#include "OpenPlan.h"

namespace FileSize::Core
{
    namespace
    {
        /// path is under folder, not folder itself.
        bool Inside(std::wstring const& path, std::wstring const& folder)
        {
            if (folder.empty() || path.size() <= folder.size()) return false;
            if (!SameName(std::wstring_view(path).substr(0, folder.size()), folder)) return false;
            return folder.back() == L'\\' || path[folder.size()] == L'\\';
        }

        bool Contains(std::vector<std::wstring> const& list, std::wstring const& path)
        {
            return std::any_of(list.begin(), list.end(), [&](std::wstring const& p) { return SameName(p, path); });
        }
    }

    OpenPlan PlanOpen(DirTree const* tree, std::wstring const& root, std::vector<std::wstring> const& paths,
                      std::size_t openLimit, std::size_t showAllUpTo)
    {
        OpenPlan plan;

        // Spelled as the scan has them, which is how the table asks.
        auto canonical = [&](std::wstring const& path)
        {
            if (!tree) return path;
            auto id = tree->Find(path);
            return id == NoNode ? path : tree->PathOf(id);
        };

        // The folder they all share: the first one's, walked up until it
        // holds every one - the root at most.
        std::wstring base;
        for (auto const& path : paths)
        {
            if (base.empty()) base = ParentPath(path);
            while (!Inside(path, base))
            {
                auto up = ParentPath(base);
                if (SameName(base, root) || up.empty() || up.size() >= base.size())
                {
                    base = root;
                    break;
                }
                base = up;
            }
        }
        if (base.empty() || (!SameName(base, root) && !Inside(base, root))) base = root;
        plan.ViewRoot = canonical(base);

        for (auto const& path : paths)
        {
            // Each folder from the item's own up to, not including, the top.
            for (std::wstring at = ParentPath(path); Inside(at, base) && plan.Expand.size() < openLimit;)
            {
                auto spelled = canonical(at);
                if (!Contains(plan.Expand, spelled)) plan.Expand.push_back(spelled);
                auto up = ParentPath(at);
                if (up.size() >= at.size()) break;
                at = up;
            }

            // Its folder whole, when that is not too much to list.
            if (!tree) continue;
            auto parent = tree->Find(ParentPath(path));
            if (parent == NoNode) continue;
            if ((*tree)[parent].Own.Files + tree->Children(parent).size() <= showAllUpTo)
            {
                auto spelled = tree->PathOf(parent);
                if (!Contains(plan.ShowAll, spelled)) plan.ShowAll.push_back(spelled);
            }
        }
        return plan;
    }
}
