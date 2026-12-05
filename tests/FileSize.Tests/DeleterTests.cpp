#include "Test.h"
#include "TempFolder.h"
#include "Deleter.h"

#include <filesystem>

using namespace FileSize::Core;

namespace
{
    bool Exists(std::wstring const& path)
    {
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }
}

TEST(PermanentDeleteRemovesFilesAndFolders)
{
    TempFolder temp;
    temp.WriteFile(L"one.bin", 100);
    temp.MakeFolder(L"folder\\inner");
    temp.WriteFile(L"folder\\inner\\two.bin", 200);
    temp.WriteFile(L"keep.bin", 10);

    auto result = DeleteItems({ temp / L"one.bin", temp / L"folder" }, DeleteMode::Permanent, nullptr, true);
    CHECK(result.Remaining.empty());
    CHECK(!result.Aborted);
    CHECK(!Exists(temp / L"one.bin"));
    CHECK(!Exists(temp / L"folder"));
    CHECK(Exists(temp / L"keep.bin"));
}

TEST(ReadOnlyFilesAreDeletedToo)
{
    TempFolder temp;
    temp.WriteFile(L"locked.bin", 50);
    SetFileAttributesW((temp / L"locked.bin").c_str(), FILE_ATTRIBUTE_READONLY);

    auto result = DeleteItems({ temp / L"locked.bin" }, DeleteMode::Permanent, nullptr, true);
    CHECK(result.Remaining.empty());
    CHECK(!Exists(temp / L"locked.bin"));
}

TEST(AFileInUseIsLeftAndReported)
{
    TempFolder temp;
    temp.WriteFile(L"open.bin", 50);
    // Open with no sharing at all: nothing else may delete it while open.
    HANDLE file = CreateFileW((temp / L"open.bin").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);

    auto result = DeleteItems({ temp / L"open.bin" }, DeleteMode::Permanent, nullptr, true);
    CloseHandle(file);

    CHECK_EQ(size_t{ 1 }, result.Remaining.size());
    CHECK(Exists(temp / L"open.bin"));
}

TEST(SomethingAlreadyGoneIsNoProblem)
{
    TempFolder temp;
    temp.WriteFile(L"here.bin", 5);

    auto result = DeleteItems({ temp / L"gone.bin", temp / L"here.bin" }, DeleteMode::Permanent, nullptr, true);
    CHECK(result.Remaining.empty());
    CHECK(!Exists(temp / L"here.bin"));
}

// ---- for good, quickly

TEST(DeleteForGoodRemovesAWholeTree)
{
    TempFolder temp;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 4; ++b)
        {
            auto folder = L"tree\\a" + std::to_wstring(a) + L"\\b" + std::to_wstring(b);
            temp.MakeFolder(folder);
            for (int f = 0; f < 10; ++f) temp.WriteFile(folder + L"\\f" + std::to_wstring(f) + L".bin", 10);
        }
    temp.WriteFile(L"tree\\top.bin", 10);
    temp.WriteFile(L"tree\\a1\\locked.bin", 10);
    SetFileAttributesW((temp / L"tree\\a1\\locked.bin").c_str(), FILE_ATTRIBUTE_READONLY);
    temp.WriteFile(L"one.bin", 10);
    temp.WriteFile(L"keep.bin", 10);

    auto result = DeleteForGood({ temp / L"tree", temp / L"one.bin" });
    CHECK(result.Remaining.empty());
    CHECK_EQ(std::uint64_t{ 3 * 4 * 10 + 3 }, result.Deleted);
    CHECK(!Exists(temp / L"tree"));
    CHECK(!Exists(temp / L"one.bin"));
    CHECK(Exists(temp / L"keep.bin"));
}

TEST(DeleteForGoodRemovesALinkNotWhatItPointsTo)
{
    TempFolder temp;
    temp.MakeFolder(L"elsewhere");
    temp.WriteFile(L"elsewhere\\precious.bin", 10);
    temp.MakeFolder(L"doomed");
    // A junction, as mklink makes one: no rights needed.
    auto command = L"mklink /J \"" + (temp / L"doomed\\link") + L"\" \"" + (temp / L"elsewhere") + L"\" >nul";
    CHECK_EQ(0, _wsystem(command.c_str()));
    CHECK(Exists(temp / L"doomed\\link\\precious.bin"));

    auto result = DeleteForGood({ temp / L"doomed" });
    CHECK(result.Remaining.empty());
    CHECK(!Exists(temp / L"doomed"));
    CHECK(Exists(temp / L"elsewhere\\precious.bin"));
}

TEST(DeleteForGoodLeavesAFileInUseAndTheFoldersAboveIt)
{
    TempFolder temp;
    temp.MakeFolder(L"folder\\inner");
    temp.WriteFile(L"folder\\inner\\open.bin", 10);
    temp.WriteFile(L"folder\\inner\\other.bin", 10);
    temp.WriteFile(L"folder\\loose.bin", 10);
    HANDLE file = CreateFileW((temp / L"folder\\inner\\open.bin").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);

    auto result = DeleteForGood({ temp / L"folder" });
    CloseHandle(file);

    CHECK_EQ(size_t{ 1 }, result.Remaining.size());
    CHECK(Exists(temp / L"folder\\inner\\open.bin"));
    CHECK(!Exists(temp / L"folder\\inner\\other.bin"));
    CHECK(!Exists(temp / L"folder\\loose.bin"));
}

TEST(DeleteForGoodRemovesAFileOpenWithSharing)
{
    TempFolder temp;
    temp.MakeFolder(L"folder");
    temp.WriteFile(L"folder\\shared.bin", 10);
    // Open the way most programs that only read leave it: deletable.
    HANDLE file = CreateFileW((temp / L"folder\\shared.bin").c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);

    auto result = DeleteForGood({ temp / L"folder" });
    CloseHandle(file);

    CHECK(result.Remaining.empty());
    CHECK(!Exists(temp / L"folder"));
}

TEST(DeleteForGoodNeverTakesADrive)
{
    auto result = DeleteForGood({ L"C:\\", L"C:" });
    // Still there, so not deleted.
    CHECK_EQ(size_t{ 2 }, result.Remaining.size());
    CHECK_EQ(std::uint64_t{ 0 }, result.Deleted);
    CHECK(Exists(L"C:\\Windows"));
}
