#include "Test.h"
#include "TempFolder.h"
#include "DirTree.h"

using namespace FileSize::Core;

namespace
{
    Totals Files(std::uint64_t count, std::uint64_t size, std::uint64_t onDisk)
    {
        Totals t;
        t.Files = count;
        t.Size = size;
        t.OnDisk = onDisk;
        return t;
    }

    /// C:\  (1 file, 100)
    ///   a  (2 files, 1000)
    ///     b  (1 file, 50)
    ///   c  (empty)
    struct Sample
    {
        DirTree Tree{ L"C:\\" };
        NodeId A{}, B{}, C{};

        Sample()
        {
            Tree.SetOwn(0, Files(1, 100, 4096));

            A = Tree.AddFolder(0, L"a", FILE_ATTRIBUTE_DIRECTORY, 0, 0);
            Tree.SetOwn(A, Files(2, 1000, 8192));

            B = Tree.AddFolder(A, L"b", FILE_ATTRIBUTE_DIRECTORY, 0, 0);
            Tree.SetOwn(B, Files(1, 50, 4096));

            C = Tree.AddFolder(0, L"c", FILE_ATTRIBUTE_DIRECTORY, 0, 0);
            Tree.SetOwn(C, {});

            Tree.SumTotals();
        }
    };
}

TEST(SumsRunUpToTheRoot)
{
    Sample s;
    CHECK_EQ(1150ull, s.Tree[0].Total.Size);
    CHECK_EQ(4ull, s.Tree[0].Total.Files);
    CHECK_EQ(3ull, s.Tree[0].Total.Folders);
    CHECK_EQ(1050ull, s.Tree[s.A].Total.Size);
    CHECK_EQ(1ull, s.Tree[s.A].Total.Folders);
    CHECK_EQ(0ull, s.Tree[s.C].Total.Size);
}

TEST(PathsAndFind)
{
    Sample s;
    CHECK_EQ(std::wstring(L"C:\\a\\b"), s.Tree.PathOf(s.B));
    CHECK_EQ(std::wstring(L"C:\\"), s.Tree.PathOf(0));
    CHECK_EQ(s.B, s.Tree.Find(L"C:\\a\\b"));
    CHECK_EQ(s.B, s.Tree.Find(L"c:\\A\\B\\"));
    CHECK_EQ(0u, s.Tree.Find(L"C:\\"));
    CHECK_EQ(0u, s.Tree.Find(L"C:"));
    CHECK_EQ(NoNode, s.Tree.Find(L"C:\\a\\x"));
    CHECK_EQ(NoNode, s.Tree.Find(L"D:\\a"));
}

TEST(FindDoesNotMatchAPrefixOfAName)
{
    DirTree tree{ L"C:\\Foo" };
    tree.SumTotals();
    CHECK_EQ(0u, tree.Find(L"C:\\Foo"));
    CHECK_EQ(NoNode, tree.Find(L"C:\\Foobar"));
}

TEST(RemoveTakesTheFolderOutOfEverySumAbove)
{
    Sample s;
    s.Tree.Remove(s.B);
    CHECK_EQ(1000ull, s.Tree[s.A].Total.Size);
    CHECK_EQ(0ull, s.Tree[s.A].Total.Folders);
    CHECK_EQ(1100ull, s.Tree[0].Total.Size);
    CHECK_EQ(2ull, s.Tree[0].Total.Folders);
    CHECK_EQ(NoNode, s.Tree.Find(L"C:\\a\\b"));
    CHECK(!s.Tree.IsLive(s.B));
    CHECK_EQ(size_t{ 0 }, s.Tree.Children(s.A).size());
}

TEST(ReplaceOwnCarriesTheDifferenceUp)
{
    Sample s;
    s.Tree.ReplaceOwn(s.B, Files(3, 550, 12288));
    CHECK_EQ(1550ull, s.Tree[s.A].Total.Size);
    CHECK_EQ(1650ull, s.Tree[0].Total.Size);
    CHECK_EQ(6ull, s.Tree[0].Total.Files);
}

TEST(GraftCopiesASubtreeIn)
{
    Sample s;

    DirTree sub{ L"C:\\c\\new" };
    sub.SetOwn(0, Files(1, 5000, 8192));
    NodeId inner = sub.AddFolder(0, L"inner", FILE_ATTRIBUTE_DIRECTORY, 0, 0);
    sub.SetOwn(inner, Files(2, 10, 0));
    sub.SumTotals();
    sub.OfferTopFiles({ TopFile{ 0, L"big.zip", 5000, 8192, 0 } });

    NodeId grafted = s.Tree.Graft(s.C, sub, L"new", FILE_ATTRIBUTE_DIRECTORY, 0);
    CHECK_EQ(std::wstring(L"C:\\c\\new"), s.Tree.PathOf(grafted));
    CHECK_EQ(5010ull, s.Tree[s.C].Total.Size);
    CHECK_EQ(2ull, s.Tree[s.C].Total.Folders);
    CHECK_EQ(6160ull, s.Tree[0].Total.Size);
    CHECK_EQ(5ull, s.Tree[0].Total.Folders);
    CHECK(s.Tree.Find(L"C:\\c\\new\\inner") != NoNode);

    auto const& top = s.Tree.TopFiles();
    CHECK_EQ(size_t{ 1 }, top.size());
    CHECK_EQ(grafted, top[0].Folder);

}

TEST(TopFilesKeepOnlyTheLargest)
{
    DirTree tree{ L"C:\\" };
    std::vector<TopFile> files;
    for (std::uint64_t i = 1; i <= DirTree::TopFileLimit + 10; ++i)
        files.push_back({ 0, L"f" + std::to_wstring(i), i, i, 0 });
    tree.OfferTopFiles(files);

    CHECK_EQ(DirTree::TopFileLimit, tree.TopFiles().size());
    CHECK_EQ(DirTree::TopFileLimit + 10, tree.TopFiles().front().OnDisk);
    CHECK_EQ(11ull, tree.TopFileThreshold());
}

TEST(SaveAndLoadGiveTheSameTree)
{
    TempFolder temp;
    Sample s;
    s.Tree.ScanTime = 1234567;
    s.Tree.VolumeSerial = 42;
    s.Tree.OfferTopFiles({ TopFile{ s.B, L"movie.mp4", 50, 4096, 99 } });
    s.Tree.AddHardLink(777, s.A);
    s.Tree.Remove(s.C);   // left out of the file

    auto file = temp / L"scan.bin";
    CHECK(s.Tree.Save(file));

    auto loaded = DirTree::Load(file);
    CHECK(loaded != nullptr);
    CHECK_EQ(std::wstring(L"C:\\"), loaded->RootPath());
    CHECK_EQ(1234567ll, loaded->ScanTime);
    CHECK_EQ(std::wstring(L"a"), std::wstring(loaded->Name(loaded->Find(L"C:\\a"))));
    CHECK_EQ(42u, loaded->VolumeSerial);
    CHECK_EQ(size_t{ 3 }, loaded->NodeCount());
    CHECK_EQ(1150ull, (*loaded)[0].Total.Size);
    CHECK_EQ(2ull, (*loaded)[0].Total.Folders);

    NodeId b = loaded->Find(L"C:\\a\\b");
    CHECK(b != NoNode);
    CHECK_EQ(size_t{ 1 }, loaded->TopFiles().size());
    CHECK_EQ(b, loaded->TopFiles()[0].Folder);
    CHECK_EQ(std::wstring(L"movie.mp4"), loaded->TopFiles()[0].Name);

    NodeId a = loaded->Find(L"C:\\a");
    CHECK_EQ(a, loaded->HardLinks().at(777));
    CHECK_EQ(s.Tree[s.A].Own.Size, (*loaded)[a].Own.Size);
    CHECK_EQ(s.Tree[s.A].Modified, (*loaded)[a].Modified);
}

TEST(LoadRefusesDamagedFiles)
{
    TempFolder temp;
    Sample s;
    auto file = temp / L"scan.bin";
    CHECK(s.Tree.Save(file));

    // Cut short.
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER size{};
    GetFileSizeEx(handle, &size);
    LARGE_INTEGER half{};
    half.QuadPart = size.QuadPart / 2;
    SetFilePointerEx(handle, half, nullptr, FILE_BEGIN);
    SetEndOfFile(handle);
    CloseHandle(handle);

    CHECK(DirTree::Load(file) == nullptr);
    CHECK(DirTree::Load(temp / L"missing.bin") == nullptr);
}

TEST(Extensions)
{
    CHECK_EQ(std::wstring(L".txt"), ExtensionOf(L"Notes.TXT"));
    CHECK_EQ(std::wstring(L".gz"), ExtensionOf(L"backup.tar.gz"));
    CHECK_EQ(std::wstring(L".gitignore"), ExtensionOf(L".gitignore"));
    CHECK_EQ(std::wstring(), ExtensionOf(L"README"));
    CHECK_EQ(std::wstring(), ExtensionOf(L"odd."));
}

TEST(PathHelpers)
{
    CHECK_EQ(std::wstring(L"C:\\a"), JoinPath(L"C:\\", L"a"));
    CHECK_EQ(std::wstring(L"C:\\a\\b"), JoinPath(L"C:\\a", L"b"));
    CHECK_EQ(std::wstring(L"C:\\"), ParentPath(L"C:\\a"));
    CHECK_EQ(std::wstring(L"C:\\a"), ParentPath(L"C:\\a\\b"));
    CHECK_EQ(std::wstring(L"C:\\a"), ParentPath(L"C:\\a\\b\\"));
}

TEST(TheSavedFormKeepsUnicodeNamesAndBigNumbers)
{
    TempFolder temp;
    DirTree tree{ L"D:\\" };
    Totals huge;
    huge.Size = 0x0123456789ABCDEFull;
    huge.OnDisk = 0x0FEDCBA987654321ull;
    huge.Files = 4000000000ull;
    tree.SetOwn(0, huge);
    NodeId folder = tree.AddFolder(0, L"Bilder \u00E5\u00E4\u00F6 \u65E5\u672C \U0001F4C1", FILE_ATTRIBUTE_DIRECTORY,
                                   133000000000000000ll, NodeFlags::NoAccess);
    tree.SetOwn(folder, {});
    tree.SumTotals();

    auto file = temp / L"scan.bin";
    CHECK(tree.Save(file));
    auto loaded = DirTree::Load(file);
    CHECK(loaded != nullptr);
    CHECK_EQ(huge.Size, (*loaded)[0].Own.Size);
    CHECK_EQ(huge.OnDisk, (*loaded)[0].Own.OnDisk);
    CHECK_EQ(huge.Files, (*loaded)[0].Own.Files);
    NodeId back = loaded->FindChild(0, L"Bilder \u00E5\u00E4\u00F6 \u65E5\u672C \U0001F4C1");
    CHECK(back != NoNode);
    CHECK_EQ(133000000000000000ll, (*loaded)[back].Modified);
    CHECK((*loaded)[back].Flags & NodeFlags::NoAccess);
}
