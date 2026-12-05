#include "Test.h"
#include "TempFolder.h"
#include "DriveModel.h"

#include <filesystem>

using namespace FileSize::Core;

namespace
{
    /// Polls until the condition holds, for at most ten seconds.
    template <typename F>
    bool WaitFor(F&& condition)
    {
        for (int i = 0; i < 200; ++i)
        {
            if (condition()) return true;
            Sleep(50);
        }
        return condition();
    }

    std::uint64_t RootSize(DriveModel const& model)
    {
        return model.Read([](DirTree const* tree) { return tree ? (*tree)[0].Total.Size : ~0ull; });
    }
}

TEST(TheModelScansAndFollowsChanges)
{
    TempFolder temp;
    temp.MakeFolder(L"data\\inner");
    temp.WriteFile(L"data\\a.bin", 1000);

    TempFolder cache;
    DriveModel model(temp / L"data", cache / L"scan.bin", true);

    std::atomic<int> changes{ 0 };
    model.Changed = [&](DriveChange const&) { ++changes; };
    model.Start(true);

    CHECK(WaitFor([&] { return model.Status().HasTree && !model.Status().Scanning; }));
    CHECK_EQ(1000ull, RootSize(model));
    CHECK(model.Status().Watching);

    // A new file, and a new folder with a file in it.
    temp.WriteFile(L"data\\inner\\b.bin", 500);
    temp.MakeFolder(L"data\\fresh\\deeper");
    temp.WriteFile(L"data\\fresh\\deeper\\c.bin", 250);
    CHECK(WaitFor([&] { return RootSize(model) == 1750; }));

    auto folders = model.Read([](DirTree const* tree) { return (*tree)[0].Total.Folders; });
    CHECK_EQ(3ull, folders);

    // And gone again.
    std::filesystem::remove_all(temp / L"data\\fresh");
    CHECK(WaitFor([&] { return RootSize(model) == 1500; }));
    CHECK(changes > 0);
}

TEST(TheModelStartsFromItsSavedScan)
{
    TempFolder temp;
    temp.MakeFolder(L"data");
    temp.WriteFile(L"data\\a.bin", 4000);
    TempFolder cache;

    {
        DriveModel first(temp / L"data", cache / L"scan.bin", false);
        first.Start(true);
        CHECK(WaitFor([&] { return first.Status().HasTree && !first.Status().Scanning; }));
    }

    // Changed while File Size was closed: the saved scan does not know yet.
    temp.WriteFile(L"data\\b.bin", 10);

    DriveModel second(temp / L"data", cache / L"scan.bin", false);
    second.Start(false);
    CHECK(WaitFor([&] { return second.Status().HasTree; }));
    CHECK_EQ(4000ull, RootSize(second));
    CHECK(second.Status().Saved);

    second.Rescan();
    CHECK(WaitFor([&] { return RootSize(second) == 4010; }));
    CHECK(!second.Status().Saved);
}

TEST(RefreshReadsAFolderAgain)
{
    TempFolder temp;
    temp.MakeFolder(L"data\\sub");
    temp.WriteFile(L"data\\sub\\a.bin", 100);
    TempFolder cache;

    DriveModel model(temp / L"data", cache / L"scan.bin", false);
    model.Start(true);
    CHECK(WaitFor([&] { return model.Status().HasTree && !model.Status().Scanning; }));

    DeleteFileW((temp / L"data\\sub\\a.bin").c_str());
    model.Refresh({ temp / L"data\\sub" }, true);
    CHECK(WaitFor([&] { return RootSize(model) == 0; }));
}
