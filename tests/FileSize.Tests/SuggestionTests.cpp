#include "Test.h"
#include "TempFolder.h"
#include "Scanner.h"
#include "Suggestions.h"

#include <algorithm>
#include <atomic>
#include <stdexcept>

using namespace FileSize::Core;

// The pane's fixed lists: what comes back by itself, copies and disk images,
// and large files left alone for years. Each test makes a small "PC" in a
// folder - a profile with AppData, Temp and Downloads - and scans it.

namespace
{
    std::int64_t Now()
    {
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        return static_cast<std::int64_t>((static_cast<std::uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime);
    }

    /// A file of this size without writing it all: zeros.
    void Sized(std::wstring const& path, std::uint64_t bytes, char first = 0)
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("cannot create test file");
        if (first)
        {
            DWORD written = 0;
            WriteFile(file, &first, 1, &written, nullptr);
        }
        LARGE_INTEGER size{};
        size.QuadPart = static_cast<LONGLONG>(bytes);
        SetFilePointerEx(file, size, nullptr, FILE_BEGIN);
        SetEndOfFile(file);
        CloseHandle(file);
    }

    /// Sets when a file or folder last changed: days ago, or ahead if negative.
    void Age(std::wstring const& path, int days)
    {
        HANDLE handle = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("cannot open to age");
        auto when = static_cast<std::uint64_t>(Now() - days * Day);
        FILETIME time{ static_cast<DWORD>(when), static_cast<DWORD>(when >> 32) };
        SetFileTime(handle, nullptr, nullptr, &time);
        CloseHandle(handle);
    }

    struct Pc
    {
        TempFolder Temp;
        SuggestionPlaces Places;

        Pc()
        {
            for (auto folder : { L"User\\AppData\\Local\\Temp", L"User\\AppData\\Roaming", L"User\\Downloads",
                                 L"Windows" })
                Temp.MakeFolder(folder);
            Places.Profile = Temp / L"User";
            Places.LocalAppData = Temp / L"User\\AppData\\Local";
            Places.RoamingAppData = Temp / L"User\\AppData\\Roaming";
            Places.Temp = Temp / L"User\\AppData\\Local\\Temp";
            Places.Downloads = Temp / L"User\\Downloads";
            Places.System = { Temp / L"Windows" };
        }

        std::wstring operator/(std::wstring const& relative) const { return Temp / relative; }

        /// Every folder left alone for a year, so only what a test makes
        /// recent counts as recent.
        void AgeAll(int days = 365)
        {
            std::vector<std::wstring> folders;
            std::function<void(std::wstring const&)> walk = [&](std::wstring const& folder)
            {
                folders.push_back(folder);
                WIN32_FIND_DATAW data{};
                HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &data);
                if (find == INVALID_HANDLE_VALUE) return;
                do
                {
                    std::wstring name = data.cFileName;
                    if (name == L"." || name == L"..") continue;
                    auto path = folder + L"\\" + name;
                    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) walk(path);
                    else Age(path, days);
                } while (FindNextFileW(find, &data));
                FindClose(find);
            };
            walk(Temp.Path);
            // Deepest first: aging a folder's contents does not touch it,
            // but be sure.
            for (auto it = folders.rbegin(); it != folders.rend(); ++it) Age(*it, days);
        }

        std::vector<Suggestion> Run(SuggestionKind kind)
        {
            std::atomic<bool> cancel{ false };
            auto tree = Scan(Temp.Path, cancel);
            return Suggest(kind, *tree, Places, Now());
        }
    };

    Suggestion const* Find(std::vector<Suggestion> const& list, std::wstring const& path)
    {
        auto it = std::find_if(list.begin(), list.end(), [&](Suggestion const& s) { return SameName(s.Item.Path, path); });
        return it == list.end() ? nullptr : &*it;
    }

    constexpr std::uint64_t MB = 1ull << 20;
}

TEST(SuggestCleanupListsWhatIsInTempButNotTempItself)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\AppData\\Local\\Temp\\setup123");
    Sized(pc / L"User\\AppData\\Local\\Temp\\setup123\\big.cab", 2 * MB);
    Sized(pc / L"User\\AppData\\Local\\Temp\\old.log", 3 * MB);
    pc.AgeAll();
    // In use today: left alone.
    Sized(pc / L"User\\AppData\\Local\\Temp\\fresh.tmp", 3 * MB);

    auto list = pc.Run(SuggestionKind::Cleanup);
    CHECK(Find(list, pc / L"User\\AppData\\Local\\Temp\\setup123") != nullptr);
    CHECK(Find(list, pc / L"User\\AppData\\Local\\Temp\\old.log") != nullptr);
    CHECK(Find(list, pc / L"User\\AppData\\Local\\Temp\\fresh.tmp") == nullptr);
    CHECK(Find(list, pc / L"User\\AppData\\Local\\Temp") == nullptr);
    CHECK_EQ(SuggestionReason::Temp, Find(list, pc / L"User\\AppData\\Local\\Temp\\old.log")->Reason);
}

TEST(SuggestCleanupNamesWhoseCacheItIs)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\AppData\\Local\\Google\\Chrome\\User Data\\Default\\Cache");
    Sized(pc / L"User\\AppData\\Local\\Google\\Chrome\\User Data\\Default\\Cache\\data_1", 2 * MB);
    pc.Temp.MakeFolder(L"User\\AppData\\Local\\npm-cache");
    Sized(pc / L"User\\AppData\\Local\\npm-cache\\index", 2 * MB);
    // Too small to be worth a line.
    pc.Temp.MakeFolder(L"User\\AppData\\Local\\pip\\Cache");
    Sized(pc / L"User\\AppData\\Local\\pip\\Cache\\x", 1000);

    auto list = pc.Run(SuggestionKind::Cleanup);
    auto chrome = Find(list, pc / L"User\\AppData\\Local\\Google\\Chrome\\User Data\\Default\\Cache");
    CHECK(chrome != nullptr);
    CHECK_EQ(SuggestionReason::Cache, chrome->Reason);
    CHECK_EQ(std::wstring(L"Chrome"), chrome->Detail);
    CHECK_EQ(std::wstring(L"npm"), Find(list, pc / L"User\\AppData\\Local\\npm-cache")->Detail);
    CHECK(Find(list, pc / L"User\\AppData\\Local\\pip\\Cache") == nullptr);
}

TEST(SuggestCleanupTakesBuildOutputOnlyOfProjectsLeftAlone)
{
    Pc pc;
    // Left alone: listed, once - not the node_modules inside it.
    pc.Temp.MakeFolder(L"Code\\old\\node_modules\\lib\\node_modules\\dep");
    Sized(pc / L"Code\\old\\package.json", 100);
    Sized(pc / L"Code\\old\\node_modules\\lib\\node_modules\\dep\\index.js", 2 * MB);
    // Worked on lately.
    pc.Temp.MakeFolder(L"Code\\busy\\node_modules\\lib");
    Sized(pc / L"Code\\busy\\package.json", 100);
    Sized(pc / L"Code\\busy\\node_modules\\lib\\index.js", 2 * MB);
    // Not a project: no package.json beside it.
    pc.Temp.MakeFolder(L"Code\\loose\\node_modules");
    Sized(pc / L"Code\\loose\\node_modules\\x.js", 2 * MB);
    // .NET output, with its project file.
    pc.Temp.MakeFolder(L"Code\\app\\bin\\Debug");
    Sized(pc / L"Code\\app\\app.csproj", 100);
    Sized(pc / L"Code\\app\\bin\\Debug\\app.dll", 2 * MB);
    pc.AgeAll();
    pc.Temp.MakeFolder(L"Code\\busy\\src");

    auto list = pc.Run(SuggestionKind::Cleanup);
    auto old = Find(list, pc / L"Code\\old\\node_modules");
    CHECK(old != nullptr);
    CHECK_EQ(SuggestionReason::BuildOutput, old->Reason);
    CHECK_EQ(pc / L"Code\\old", old->Detail);
    CHECK(Find(list, pc / L"Code\\old\\node_modules\\lib\\node_modules") == nullptr);
    CHECK(Find(list, pc / L"Code\\busy\\node_modules") == nullptr);
    CHECK(Find(list, pc / L"Code\\loose\\node_modules") == nullptr);
    CHECK(Find(list, pc / L"Code\\app\\bin") != nullptr);
}

TEST(SuggestCleanupDoesNotLookInsideAUnityLibrary)
{
    Pc pc;
    // Worked on lately, so its Library stays - and so does the Gradle build
    // Unity keeps inside it.
    pc.Temp.MakeFolder(L"Code\\game\\Assets");
    pc.Temp.MakeFolder(L"Code\\game\\ProjectSettings");
    pc.Temp.MakeFolder(L"Code\\game\\Library\\Bee\\Gradle\\unityLibrary\\build");
    Sized(pc / L"Code\\game\\Library\\Bee\\Gradle\\unityLibrary\\build.gradle", 100);
    Sized(pc / L"Code\\game\\Library\\Bee\\Gradle\\unityLibrary\\build\\out.so", 2 * MB);
    pc.AgeAll();
    pc.Temp.MakeFolder(L"Code\\game\\Assets\\New");

    auto list = pc.Run(SuggestionKind::Cleanup);
    CHECK(list.empty());
}

TEST(SuggestCleanupListsALeftAloneUnityLibrary)
{
    Pc pc;
    pc.Temp.MakeFolder(L"Code\\game\\Assets");
    pc.Temp.MakeFolder(L"Code\\game\\ProjectSettings");
    pc.Temp.MakeFolder(L"Code\\game\\Library\\Artifacts");
    Sized(pc / L"Code\\game\\Library\\Artifacts\\a", 2 * MB);
    pc.AgeAll();

    auto list = pc.Run(SuggestionKind::Cleanup);
    CHECK_EQ(std::size_t{ 1 }, list.size());
    CHECK_EQ(pc / L"Code\\game\\Library", list.front().Item.Path);
}

TEST(SuggestDuplicatesLeavesBuildOutputAlone)
{
    Pc pc;
    // A build's output and its intermediate copy: the same bytes, and
    // nobody's to delete one of.
    pc.Temp.MakeFolder(L"Code\\app\\obj\\Debug");
    pc.Temp.MakeFolder(L"Code\\app\\bin\\Debug");
    Sized(pc / L"Code\\app\\obj\\Debug\\app.dll", 11 * MB);
    Sized(pc / L"Code\\app\\bin\\Debug\\app.dll", 11 * MB);

    CHECK(pc.Run(SuggestionKind::Duplicates).empty());
}

TEST(SuggestCleanupNeverLooksInsideWindows)
{
    Pc pc;
    pc.Temp.MakeFolder(L"Windows\\proj\\node_modules");
    Sized(pc / L"Windows\\proj\\package.json", 100);
    Sized(pc / L"Windows\\proj\\node_modules\\x.js", 2 * MB);
    pc.AgeAll();

    auto list = pc.Run(SuggestionKind::Cleanup);
    CHECK(Find(list, pc / L"Windows\\proj\\node_modules") == nullptr);
}

TEST(SuggestCleanupTakesOldInstallersFromDownloads)
{
    Pc pc;
    Sized(pc / L"User\\Downloads\\setup.exe", 2 * MB);
    Sized(pc / L"User\\Downloads\\tool.msi", 2 * MB);
    Sized(pc / L"User\\Downloads\\report.pdf", 2 * MB);
    pc.AgeAll();
    Sized(pc / L"User\\Downloads\\new.exe", 2 * MB);

    auto list = pc.Run(SuggestionKind::Cleanup);
    CHECK(Find(list, pc / L"User\\Downloads\\setup.exe") != nullptr);
    CHECK(Find(list, pc / L"User\\Downloads\\tool.msi") != nullptr);
    CHECK(Find(list, pc / L"User\\Downloads\\report.pdf") == nullptr);
    CHECK(Find(list, pc / L"User\\Downloads\\new.exe") == nullptr);
    CHECK_EQ(SuggestionReason::Installer, Find(list, pc / L"User\\Downloads\\setup.exe")->Reason);
}

TEST(SuggestDuplicatesKeepsOneCopyOutsideDownloads)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\Videos");
    Sized(pc / L"User\\Videos\\film.mp4", 11 * MB);
    Sized(pc / L"User\\Downloads\\film.mp4", 11 * MB);
    // Same size, other bytes.
    Sized(pc / L"User\\Videos\\other.mp4", 11 * MB, 'y');

    auto list = pc.Run(SuggestionKind::Duplicates);
    auto copy = Find(list, pc / L"User\\Downloads\\film.mp4");
    CHECK(copy != nullptr);
    CHECK_EQ(SuggestionReason::Duplicate, copy->Reason);
    CHECK_EQ(pc / L"User\\Videos\\film.mp4", copy->Detail);
    CHECK(Find(list, pc / L"User\\Videos\\film.mp4") == nullptr);
    CHECK(Find(list, pc / L"User\\Videos\\other.mp4") == nullptr);
}

TEST(SuggestDuplicatesReadsPastAlikeEnds)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\Videos");
    Sized(pc / L"User\\Videos\\a.mp4", 11 * MB);
    Sized(pc / L"User\\Videos\\b.mp4", 11 * MB);
    // The same first and last bytes, one other in the middle: not a copy.
    HANDLE file = CreateFileW((pc / L"User\\Videos\\b.mp4").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER middle{};
    middle.QuadPart = 5 * MB;
    SetFilePointerEx(file, middle, nullptr, FILE_BEGIN);
    char byte = 'x';
    DWORD written = 0;
    WriteFile(file, &byte, 1, &written, nullptr);
    CloseHandle(file);

    // Alike where it looks first, so told of as likely; read through, not
    // a copy, so not in the answer.
    std::atomic<bool> cancel{ false };
    auto tree = Scan(pc.Temp.Path, cancel);
    std::size_t told = 0;
    auto list = FinishSuggestions(DraftSuggestions(SuggestionKind::Duplicates, *tree, pc.Places, Now()), pc.Places, Now(),
                                  cancel, [&](std::vector<Suggestion> const& part) { told += part.size(); });
    CHECK_EQ(size_t{ 1 }, told);
    CHECK(list.empty());
}

TEST(SuggestDuplicatesTellsOfCopiesAsTheyTurnUp)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\Videos");
    Sized(pc / L"User\\Videos\\one.mp4", 11 * MB);
    Sized(pc / L"User\\Downloads\\one.mp4", 11 * MB);
    Sized(pc / L"User\\Videos\\two.mp4", 12 * MB, 'z');
    Sized(pc / L"User\\Downloads\\two.mp4", 12 * MB, 'z');

    std::atomic<bool> cancel{ false };
    auto tree = Scan(pc.Temp.Path, cancel);
    std::vector<Suggestion> told;
    auto list = FinishSuggestions(DraftSuggestions(SuggestionKind::Duplicates, *tree, pc.Places, Now()), pc.Places, Now(),
                                  cancel, [&](std::vector<Suggestion> const& part) { told.insert(told.end(), part.begin(), part.end()); });
    CHECK_EQ(size_t{ 2 }, list.size());
    CHECK_EQ(list.size(), told.size());
    // The whole answer: the most space first.
    CHECK_EQ(pc / L"User\\Downloads\\two.mp4", list.front().Item.Path);
}

TEST(SuggestDuplicatesLeavesAppDataAlone)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\AppData\\Local\\App1");
    pc.Temp.MakeFolder(L"User\\AppData\\Local\\App2");
    Sized(pc / L"User\\AppData\\Local\\App1\\engine.dll", 11 * MB);
    Sized(pc / L"User\\AppData\\Local\\App2\\engine.dll", 11 * MB);

    CHECK(pc.Run(SuggestionKind::Duplicates).empty());
}

TEST(SuggestDuplicatesListsDiskImagesNotUsedForMonths)
{
    Pc pc;
    Sized(pc / L"User\\Downloads\\windows.iso", 101 * MB, 'a');
    Sized(pc / L"User\\Downloads\\ubuntu.iso", 101 * MB, 'b');
    pc.AgeAll();
    Age(pc / L"User\\Downloads\\ubuntu.iso", 10);

    auto list = pc.Run(SuggestionKind::Duplicates);
    auto image = Find(list, pc / L"User\\Downloads\\windows.iso");
    CHECK(image != nullptr);
    CHECK_EQ(SuggestionReason::DiskImage, image->Reason);
    CHECK(Find(list, pc / L"User\\Downloads\\ubuntu.iso") == nullptr);
}

TEST(SuggestOldListsLargeFilesUnchangedForYears)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\Videos");
    Sized(pc / L"User\\Videos\\wedding.mov", 101 * MB, 'a');
    Sized(pc / L"User\\Videos\\recent.mov", 101 * MB, 'b');
    Sized(pc / L"User\\Videos\\small.mov", 50 * MB, 'c');
    Age(pc / L"User\\Videos\\wedding.mov", 1000);
    Age(pc / L"User\\Videos\\recent.mov", 100);
    Age(pc / L"User\\Videos\\small.mov", 1000);

    auto list = pc.Run(SuggestionKind::Old);
    CHECK_EQ(std::size_t{ 1 }, list.size());
    CHECK_EQ(pc / L"User\\Videos\\wedding.mov", list.front().Item.Path);
    CHECK_EQ(SuggestionReason::Unchanged, list.front().Reason);
}

TEST(SameContentComparesBytesNotSizes)
{
    TempFolder temp;
    Sized(temp / L"a", 3 * MB + 5);
    Sized(temp / L"b", 3 * MB + 5);
    Sized(temp / L"c", 3 * MB + 5, 'z');
    std::atomic<bool> cancel{ false };
    CHECK(SameContent(temp / L"a", temp / L"b", cancel));
    CHECK(!SameContent(temp / L"a", temp / L"c", cancel));
}

TEST(SuggestDownloadsListsWhatHasSatThereForMonths)
{
    Pc pc;
    pc.Temp.MakeFolder(L"User\\Downloads\\old project");
    Sized(pc / L"User\\Downloads\\old project\\data.bin", 2 * MB);
    Sized(pc / L"User\\Downloads\\report.pdf", 2 * MB);
    Sized(pc / L"User\\Downloads\\tiny.txt", 100);
    pc.AgeAll(200);
    Sized(pc / L"User\\Downloads\\new.pdf", 2 * MB);

    auto list = pc.Run(SuggestionKind::Downloads);
    CHECK(Find(list, pc / L"User\\Downloads\\old project") != nullptr);
    CHECK(Find(list, pc / L"User\\Downloads\\report.pdf") != nullptr);
    CHECK(Find(list, pc / L"User\\Downloads\\tiny.txt") == nullptr);
    CHECK(Find(list, pc / L"User\\Downloads\\new.pdf") == nullptr);
    CHECK_EQ(SuggestionReason::OldDownload, Find(list, pc / L"User\\Downloads\\report.pdf")->Reason);
}

TEST(SuggestVersionsKeepsTheNewestOfEach)
{
    Pc pc;
    for (auto folder : { L"Rider2023.3", L"Rider2024.2", L"PyCharm2024.1", L"Toolbox" })
    {
        pc.Temp.MakeFolder(std::wstring(L"User\\AppData\\Local\\JetBrains\\") + folder);
        Sized(pc / (std::wstring(L"User\\AppData\\Local\\JetBrains\\") + folder + L"\\caches.bin"), 2 * MB);
    }

    auto list = pc.Run(SuggestionKind::Versions);
    CHECK_EQ(std::size_t{ 1 }, list.size());
    auto old = Find(list, pc / L"User\\AppData\\Local\\JetBrains\\Rider2023.3");
    CHECK(old != nullptr);
    CHECK_EQ(SuggestionReason::OlderVersion, old->Reason);
    CHECK_EQ(std::wstring(L"Rider2024.2"), old->Detail);
}

TEST(SuggestVersionsListsUnityEditorsNoProjectUses)
{
    Pc pc;
    pc.Places.UnityEditors = { pc / L"Editors" };
    for (auto version : { L"2021.3.1f1", L"2022.3.10f1", L"6000.0.1f1" })
    {
        pc.Temp.MakeFolder(std::wstring(L"Editors\\") + version);
        Sized(pc / (std::wstring(L"Editors\\") + version + L"\\Unity.exe"), 2 * MB);
    }
    pc.Temp.MakeFolder(L"Code\\game\\Assets");
    pc.Temp.MakeFolder(L"Code\\game\\ProjectSettings");
    {
        HANDLE file = CreateFileW((pc / L"Code\\game\\ProjectSettings\\ProjectVersion.txt").c_str(), GENERIC_WRITE, 0,
                                  nullptr, CREATE_ALWAYS, 0, nullptr);
        char text[] = "m_EditorVersion: 2021.3.1f1\r\nm_EditorVersionWithRevision: 2021.3.1f1 (abc)\r\n";
        DWORD written = 0;
        WriteFile(file, text, static_cast<DWORD>(sizeof(text) - 1), &written, nullptr);
        CloseHandle(file);
    }

    // 2021 is used; 6000 is the newest, kept for the next project.
    auto list = pc.Run(SuggestionKind::Versions);
    CHECK_EQ(std::size_t{ 1 }, list.size());
    CHECK_EQ(pc / L"Editors\\2022.3.10f1", list.front().Item.Path);
    CHECK_EQ(SuggestionReason::UnusedEditor, list.front().Reason);
}

TEST(SuggestWindowsListsLeftoversButNotWindows)
{
    Pc pc;
    pc.Places.Windows = pc / L"Windows";
    pc.Places.SystemDrive = pc.Temp.Path;
    pc.Temp.MakeFolder(L"Windows.old\\Windows");
    Sized(pc / L"Windows.old\\Windows\\big.dll", 2 * MB);
    pc.Temp.MakeFolder(L"Windows\\SoftwareDistribution\\Download\\abc123");
    Sized(pc / L"Windows\\SoftwareDistribution\\Download\\abc123\\update.cab", 2 * MB);
    pc.Temp.MakeFolder(L"Windows\\System32");
    Sized(pc / L"Windows\\System32\\kernel.dll", 2 * MB);

    auto list = pc.Run(SuggestionKind::Windows);
    CHECK_EQ(SuggestionReason::WindowsOld, Find(list, pc / L"Windows.old")->Reason);
    CHECK_EQ(SuggestionReason::UpdateCache, Find(list, pc / L"Windows\\SoftwareDistribution\\Download\\abc123")->Reason);
    // The folder itself stays: Windows Update needs it.
    CHECK(Find(list, pc / L"Windows\\SoftwareDistribution\\Download") == nullptr);
    CHECK(Find(list, pc / L"Windows\\System32") == nullptr);
}

TEST(RecycledInReadsWhatWindowsKeepsBesideEachItem)
{
    TempFolder bin;
    Sized(bin / L"$RAB12CD.mp4", 3 * MB);
    {
        std::wstring original = L"C:\\Users\\me\\Videos\\holiday.mp4";
        std::vector<unsigned char> bytes(28 + 2 * (original.size() + 1));
        std::int64_t version = 2, size = 3 * MB, when = Now() - 5 * Day;
        std::uint32_t length = static_cast<std::uint32_t>(original.size() + 1);
        std::memcpy(bytes.data(), &version, 8);
        std::memcpy(bytes.data() + 8, &size, 8);
        std::memcpy(bytes.data() + 16, &when, 8);
        std::memcpy(bytes.data() + 24, &length, 4);
        std::memcpy(bytes.data() + 28, original.c_str(), 2 * original.size());
        HANDLE file = CreateFileW((bin / L"$IAB12CD.mp4").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD written = 0;
        WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
        CloseHandle(file);
    }
    // An $I with its $R gone: emptied meanwhile, not listed.
    Sized(bin / L"$IZZZZZZ.txt", 40);

    auto list = RecycledIn(bin.Path);
    CHECK_EQ(std::size_t{ 1 }, list.size());
    CHECK_EQ(std::wstring(L"holiday.mp4"), list.front().Name);
    CHECK_EQ(std::wstring(L"C:\\Users\\me\\Videos"), list.front().Detail);
    CHECK_EQ(bin / L"$RAB12CD.mp4", list.front().Item.Path);
    CHECK_EQ(std::uint64_t{ 3 * MB }, list.front().Item.Size);
}
