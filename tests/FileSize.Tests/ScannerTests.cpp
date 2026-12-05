#include "Test.h"
#include "TempFolder.h"
#include "Listing.h"
#include "Scanner.h"

using namespace FileSize::Core;

TEST(ScanCountsEveryFileAndFolder)
{
    TempFolder temp;
    temp.WriteFile(L"top.txt", 1000);
    temp.MakeFolder(L"a\\b\\c");
    temp.WriteFile(L"a\\one.bin", 70000);
    temp.WriteFile(L"a\\b\\two.bin", 300);
    temp.WriteFile(L"a\\b\\c\\three.TXT", 5);
    temp.MakeFolder(L"empty");

    std::atomic<bool> cancel{ false };
    ScanProgress progress;
    auto tree = Scan(temp.Path, cancel, &progress);
    CHECK(tree != nullptr);

    auto const& root = (*tree)[0].Total;
    CHECK_EQ(71305ull, root.Size);
    CHECK_EQ(4ull, root.Files);
    CHECK_EQ(4ull, root.Folders);
    CHECK(root.OnDisk >= 70000);
    CHECK_EQ(5ull, progress.Folders.load());
    CHECK_EQ(4ull, progress.Files.load());

    NodeId b = tree->Find(temp / L"a\\b");
    CHECK(b != NoNode);
    CHECK_EQ(305ull, (*tree)[b].Total.Size);
    CHECK_EQ(300ull, (*tree)[b].Own.Size);

    CHECK(!tree->TopFiles().empty());
    CHECK_EQ(std::wstring(L"one.bin"), tree->TopFiles().front().Name);
    CHECK_EQ(temp / L"a", tree->PathOf(tree->TopFiles().front().Folder));
    CHECK(tree->ScanTime != 0);
}

TEST(HardLinksAreCountedOnce)
{
    TempFolder temp;
    temp.MakeFolder(L"x");
    temp.MakeFolder(L"y");
    temp.WriteFile(L"x\\original.bin", 50000);
    CHECK(CreateHardLinkW((temp / L"y\\link.bin").c_str(), (temp / L"x\\original.bin").c_str(), nullptr));

    std::atomic<bool> cancel{ false };
    auto tree = Scan(temp.Path, cancel);
    CHECK(tree != nullptr);
    CHECK_EQ(50000ull, (*tree)[0].Total.Size);
    CHECK_EQ(1ull, (*tree)[0].Total.Files);
    CHECK_EQ(size_t{ 1 }, tree->HardLinks().size());
}

TEST(AFolderThatIsGoneGivesAnError)
{
    TempFolder temp;
    std::atomic<bool> cancel{ false };
    auto tree = Scan(temp / L"nope", cancel);
    CHECK(tree != nullptr);
    CHECK((*tree)[0].Flags & NodeFlags::NoAccess);

    auto listing = ListFolder(temp / L"nope", 0);
    CHECK_EQ(static_cast<DWORD>(ERROR_FILE_NOT_FOUND), listing.Error);
}

TEST(ACancelledScanGivesNothing)
{
    TempFolder temp;
    temp.MakeFolder(L"a");
    std::atomic<bool> cancel{ true };
    CHECK(Scan(temp.Path, cancel) == nullptr);
}

TEST(EnumerateSkipsTheDots)
{
    TempFolder temp;
    temp.WriteFile(L"f", 1);
    temp.MakeFolder(L"d");

    int files = 0, folders = 0;
    CHECK_EQ(0ul, EnumerateFolder(temp.Path, [&](Entry const& e) { (e.IsFolder() ? folders : files)++; }));
    CHECK_EQ(1, files);
    CHECK_EQ(1, folders);
}

TEST(ALiveScanShowsItsTreeAsItGrows)
{
    TempFolder temp;
    temp.MakeFolder(L"a\\b");
    temp.WriteFile(L"a\\b\\x.bin", 3000);
    temp.WriteFile(L"top.bin", 100);

    std::mutex lock;
    DirTree* published = nullptr;
    int calls = 0;
    std::atomic<bool> cancel{ false };
    auto tree = Scan(temp.Path, cancel, nullptr, 2, &lock, [&](DirTree* t) { published = t; ++calls; });

    CHECK(tree != nullptr);
    CHECK_EQ(1, calls);
    CHECK(published == tree.get());
    // The sums kept along the way agree with the sums made at the end.
    CHECK_EQ(3100ull, (*tree)[0].Total.Size);
    CHECK_EQ(2ull, (*tree)[0].Total.Folders);
}

TEST(ACancelledLiveScanTakesItsTreeBack)
{
    TempFolder temp;
    std::mutex lock;
    DirTree* published = reinterpret_cast<DirTree*>(1);
    std::atomic<bool> cancel{ true };
    CHECK(Scan(temp.Path, cancel, nullptr, 2, &lock, [&](DirTree* t) { published = t; }) == nullptr);
    CHECK(published == nullptr);
}
