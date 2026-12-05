#include "Test.h"
#include "TempFolder.h"
#include "SelectionStore.h"

using namespace FileSize::Core;

namespace
{
    SelectedItem Item(std::wstring path, bool folder, std::uint64_t onDisk, std::wstring note = {})
    {
        SelectedItem item;
        item.Path = std::move(path);
        item.IsFolder = folder;
        item.Size = onDisk;
        item.OnDisk = onDisk;
        item.Modified = 133000000000000000;
        item.Note = std::move(note);
        return item;
    }
}

TEST(SelectionSurvivesTheRoundTrip)
{
    TempFolder temp;
    auto file = temp / L"selection.json";
    auto picked = Item(L"C:\\Old", true, 4096, L"Not used since 2019");
    picked.Source = L"list:2";
    CHECK(SaveSelection(file, { picked, Item(L"C:\\a.iso", false, 7000) }));

    auto items = LoadSelection(file);
    CHECK_EQ(size_t{ 2 }, items.size());
    CHECK(items[0].IsFolder);
    CHECK_EQ(std::wstring(L"Not used since 2019"), items[0].Note);
    CHECK_EQ(std::wstring(L"list:2"), items[0].Source);
    CHECK(items[1].Source.empty());
    CHECK_EQ(std::uint64_t{ 7000 }, items[1].OnDisk);

    // No file: nothing, and no error.
    CHECK(LoadSelection(temp / L"none.json").empty());
}

TEST(SelectionCountsWhatIsInsideAFolderOnce)
{
    auto total = SelectionOnDisk({ Item(L"C:\\Cache", true, 10000), Item(L"C:\\Cache\\big.bin", false, 6000),
                                   Item(L"C:\\Cachet.bin", false, 5) });
    CHECK_EQ(std::uint64_t{ 10005 }, total);
}

