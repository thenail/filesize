#include "Test.h"
#include "TempFolder.h"
#include "Settings.h"

using namespace FileSize::Core;

TEST(SettingsRoundTrip)
{
    TempFolder temp;
    AppSettings settings;
    settings.OtherDrives = true;
    settings.Sort = SortColumn::Modified;
    settings.Descending = false;
    settings.LastDrive = L"D:\\";
    settings.Columns = { L"type", L"files", L"onDisk" };
    settings.ColumnWidths = { { L"size", 140 }, { L"type", 96.5 } };
    settings.FlatList = true;
    settings.Window = { true, -10, 20, 1300, 900, true };
    settings.Drives[L"C:\\"] = { L"C:\\Users", { L"C:\\Users\\kim", L"C:\\Users\\Public" } };

    auto path = temp / L"settings.json";
    CHECK(settings.Save(path));

    auto loaded = AppSettings::Load(path);
    CHECK(loaded.OtherDrives);
    CHECK_EQ(SortColumn::Modified, loaded.Sort);
    CHECK(!loaded.Descending);
    CHECK_EQ(std::wstring(L"D:\\"), loaded.LastDrive);
    CHECK(loaded.Columns == (std::vector<std::wstring>{ L"type", L"files", L"onDisk" }));
    CHECK(loaded.ColumnWidths == (std::map<std::wstring, double>{ { L"size", 140 }, { L"type", 96.5 } }));
    CHECK(loaded.FlatList);
    CHECK(loaded.Window.Known);
    CHECK_EQ(-10, loaded.Window.X);
    CHECK_EQ(1300, loaded.Window.Width);
    CHECK(loaded.Window.Maximized);
    CHECK_EQ(std::wstring(L"C:\\Users"), loaded.Drives[L"C:\\"].ViewRoot);
    CHECK_EQ(size_t{ 2 }, loaded.Drives[L"C:\\"].Expanded.size());
}

TEST(MissingOrBrokenSettingsGiveDefaults)
{
    TempFolder temp;
    auto missing = AppSettings::Load(temp / L"none.json");
    CHECK(!missing.OtherDrives);
    CHECK_EQ(SortColumn::OnDisk, missing.Sort);
    CHECK(missing.Columns == AppSettings::DefaultColumns());

    temp.WriteFile(L"broken.json", 10);   // "xxxxxxxxxx"
    auto broken = AppSettings::Load(temp / L"broken.json");
    CHECK(broken.Descending);
}
