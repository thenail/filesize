#include "Test.h"
#include "TempFolder.h"
#include "OpenPlan.h"
#include "Scanner.h"

#include <algorithm>
#include <atomic>

using namespace FileSize::Core;

// How a saved selection opens in its drive's table: at the folder its items
// share, with every folder between that and each item opened - so each item
// shows among everything else in its folder, not on its own.

namespace
{
    /// A small drive of its own:
    ///   Photos\   a.jpg  b.jpg  c.jpg
    ///   Photos\2024\Summer\   beach.jpg  sea.jpg
    ///   Photos\2024\Winter\   snow.jpg
    ///   Videos\   clip.mp4  film.mp4
    struct Drive
    {
        TempFolder Temp;
        std::unique_ptr<DirTree> Tree;

        Drive()
        {
            Temp.MakeFolder(L"Photos\\2024\\Summer");
            Temp.MakeFolder(L"Photos\\2024\\Winter");
            Temp.MakeFolder(L"Videos");
            for (auto name : { L"Photos\\a.jpg", L"Photos\\b.jpg", L"Photos\\c.jpg", L"Photos\\2024\\Summer\\beach.jpg",
                               L"Photos\\2024\\Summer\\sea.jpg", L"Photos\\2024\\Winter\\snow.jpg", L"Videos\\clip.mp4",
                               L"Videos\\film.mp4" })
                Temp.WriteFile(name, 1000);
            std::atomic<bool> cancel{ false };
            Tree = Scan(Temp.Path, cancel);
        }

        std::wstring operator/(std::wstring const& relative) const { return Temp / relative; }

        OpenPlan Plan(std::vector<std::wstring> const& relative, std::size_t showAllUpTo = 2000) const
        {
            std::vector<std::wstring> paths;
            for (auto const& r : relative) paths.push_back(Temp / r);
            return PlanOpen(Tree.get(), Temp.Path, paths, 300, showAllUpTo);
        }
    };

    bool Has(std::vector<std::wstring> const& list, std::wstring const& path)
    {
        return std::find(list.begin(), list.end(), path) != list.end();
    }
}

TEST(OpenPlanOneFileOpensItsFolderWithEverythingInIt)
{
    Drive d;
    auto plan = d.Plan({ L"Photos\\b.jpg" });

    // The table's top is the file's folder, so a.jpg and c.jpg show beside it.
    CHECK_EQ(d / L"Photos", plan.ViewRoot);
    CHECK(plan.Expand.empty());
    CHECK(Has(plan.ShowAll, d / L"Photos"));
}

TEST(OpenPlanOpensEveryFolderDownToEachItem)
{
    Drive d;
    auto plan = d.Plan({ L"Photos\\a.jpg", L"Photos\\2024\\Summer\\sea.jpg" });

    CHECK_EQ(d / L"Photos", plan.ViewRoot);
    // 2024 and Summer opened: sea.jpg shows, and beach.jpg beside it.
    CHECK_EQ(size_t{ 2 }, plan.Expand.size());
    CHECK(Has(plan.Expand, d / L"Photos\\2024"));
    CHECK(Has(plan.Expand, d / L"Photos\\2024\\Summer"));
    // Winter is not on the way to anything.
    CHECK(!Has(plan.Expand, d / L"Photos\\2024\\Winter"));
    CHECK(Has(plan.ShowAll, d / L"Photos\\2024\\Summer"));
}

TEST(OpenPlanAcrossFoldersOpensAtTheOneTheyShare)
{
    Drive d;
    auto plan = d.Plan({ L"Photos\\2024\\Winter\\snow.jpg", L"Videos\\clip.mp4" });

    CHECK_EQ(d.Temp.Path, plan.ViewRoot);
    CHECK(Has(plan.Expand, d / L"Photos"));
    CHECK(Has(plan.Expand, d / L"Photos\\2024"));
    CHECK(Has(plan.Expand, d / L"Photos\\2024\\Winter"));
    CHECK(Has(plan.Expand, d / L"Videos"));
}

TEST(OpenPlanShowsAFolderAmongItsNeighboursWithoutOpeningIt)
{
    Drive d;
    auto plan = d.Plan({ L"Photos\\2024\\Summer", L"Photos\\c.jpg" });

    CHECK_EQ(d / L"Photos", plan.ViewRoot);
    // Summer shows ticked in 2024, which is opened; Summer itself is not.
    CHECK(Has(plan.Expand, d / L"Photos\\2024"));
    CHECK(!Has(plan.Expand, d / L"Photos\\2024\\Summer"));
}

TEST(OpenPlanSpellsPathsAsTheScanHasThem)
{
    Drive d;
    // Saved by an AI app, in other capitals.
    auto plan = PlanOpen(d.Tree.get(), d.Temp.Path, { d / L"PHOTOS\\2024\\summer\\SEA.JPG" });

    CHECK_EQ(d / L"Photos\\2024\\Summer", plan.ViewRoot);
    CHECK(Has(plan.ShowAll, d / L"Photos\\2024\\Summer"));
}

TEST(OpenPlanLeavesABigFolderToItsMoreLine)
{
    Drive d;
    // Photos holds 3 files and 1 folder: over a limit of 3, it is not
    // listed whole; Summer (2 files) is.
    auto plan = d.Plan({ L"Photos\\a.jpg", L"Photos\\2024\\Summer\\sea.jpg" }, 3);
    CHECK(!Has(plan.ShowAll, d / L"Photos"));
    CHECK(Has(plan.ShowAll, d / L"Photos\\2024\\Summer"));
}

TEST(OpenPlanWithoutAScanStillOpensTheWayDown)
{
    Drive d;
    // The drive's scan not read yet: paths as given, nothing shown whole.
    auto plan = PlanOpen(nullptr, d.Temp.Path, { d / L"Photos\\2024\\Summer\\sea.jpg", d / L"Videos\\clip.mp4" });

    CHECK_EQ(d.Temp.Path, plan.ViewRoot);
    CHECK(Has(plan.Expand, d / L"Photos\\2024\\Summer"));
    CHECK(Has(plan.Expand, d / L"Videos"));
    CHECK(plan.ShowAll.empty());
}

TEST(OpenPlanOnADriveRootOpensAtTheRoot)
{
    // Items straight on a drive: the root, and nothing to open.
    auto plan = PlanOpen(nullptr, L"C:\\", { L"C:\\a.txt", L"C:\\b.txt" });
    CHECK_EQ(std::wstring(L"C:\\"), plan.ViewRoot);
    CHECK(plan.Expand.empty());

    // On different branches: the root, and each branch opened.
    plan = PlanOpen(nullptr, L"C:\\", { L"C:\\Users\\me\\x.txt", L"C:\\Temp\\y.txt" });
    CHECK_EQ(std::wstring(L"C:\\"), plan.ViewRoot);
    CHECK(Has(plan.Expand, L"C:\\Users"));
    CHECK(Has(plan.Expand, L"C:\\Users\\me"));
    CHECK(Has(plan.Expand, L"C:\\Temp"));
}
