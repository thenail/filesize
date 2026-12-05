#include "Test.h"
#include "TempFolder.h"
#include "McpServer.h"
#include "SelectionStore.h"

#include <algorithm>

using namespace FileSize::Core;
using Json::Value;

namespace
{
    /// A server with no saved scans, so every answer comes from a new scan.
    struct Fixture
    {
        TempFolder Scans;
        int Told = 0;
        Mcp::Server Server{ Mcp::Context{ Scans.Path, L"", L"1.2.3", Scans / L"selection.json", [this] { ++Told; } } };

        Value Request(wchar_t const* method, Value params = Value::MakeObject())
        {
            auto message = Value::MakeObject();
            message.Set(L"jsonrpc", L"2.0");
            message.Set(L"id", 7);
            message.Set(L"method", method);
            message.Set(L"params", std::move(params));
            auto reply = Server.Handle(message);
            if (!reply) throw std::runtime_error("no reply");
            return *reply;
        }

        Value Call(wchar_t const* tool, Value arguments)
        {
            auto params = Value::MakeObject();
            params.Set(L"name", tool);
            params.Set(L"arguments", std::move(arguments));
            return *Request(L"tools/call", std::move(params)).Find(L"result");
        }
    };

    Value Arguments(std::initializer_list<std::pair<wchar_t const*, Value>> members)
    {
        auto object = Value::MakeObject();
        for (auto const& [name, value] : members) object.Set(name, value);
        return object;
    }
}

TEST(McpInitializeAnswersWithTheClientsVersion)
{
    Fixture f;
    auto reply = f.Request(L"initialize", Arguments({ { L"protocolVersion", Value(L"2025-06-18") } }));
    CHECK_EQ(7, *reply.Find(L"id")->AsInt());
    auto const& result = *reply.Find(L"result");
    CHECK_EQ(std::wstring(L"2025-06-18"), *result.Find(L"protocolVersion")->AsString());
    CHECK_EQ(std::wstring(L"filesize"), *result.Find(L"serverInfo")->Find(L"name")->AsString());
    CHECK_EQ(std::wstring(L"1.2.3"), *result.Find(L"serverInfo")->Find(L"version")->AsString());

    // One it does not know gets the newest it does.
    auto other = f.Request(L"initialize", Arguments({ { L"protocolVersion", Value(L"1999-01-01") } }));
    CHECK_EQ(std::wstring(Mcp::ProtocolVersion), *other.Find(L"result")->Find(L"protocolVersion")->AsString());
}

TEST(McpListsItsTools)
{
    Fixture f;
    auto tools = f.Request(L"tools/list").Find(L"result")->Find(L"tools")->Items();
    CHECK_EQ(size_t{ 7 }, tools.size());
    for (auto const& tool : tools)
    {
        CHECK(tool.Find(L"name") && tool.Find(L"description") && tool.Find(L"inputSchema"));
        // Nothing it can do deletes: the user deletes, in the app.
        CHECK(!*tool.Find(L"annotations")->Find(L"destructiveHint")->AsBool());
    }
    auto deleting = f.Call(L"move_to_recycle_bin", Value::MakeObject());
    CHECK(*deleting.Find(L"isError")->AsBool());
}

TEST(McpNotificationsGetNoAnswerAndUnknownMethodsAnError)
{
    Fixture f;
    auto notification = Value::MakeObject();
    notification.Set(L"jsonrpc", L"2.0");
    notification.Set(L"method", L"notifications/initialized");
    CHECK(!f.Server.Handle(notification));

    auto reply = f.Request(L"resources/list");
    CHECK_EQ(-32601, *reply.Find(L"error")->Find(L"code")->AsInt());
}

TEST(McpTheManifestCarriesTheServersOwnAnswers)
{
    Fixture f;
    auto manifest = f.Server.Manifest();
    CHECK_EQ(std::wstring(L"0.3"), *manifest.Find(L"manifest_version")->AsString());
    auto const& responses = *manifest.Find(L"_meta")->Find(L"com.microsoft.windows")->Find(L"static_responses");
    CHECK(Json::Write(*responses.Find(L"tools/list")) == Json::Write(f.Server.ToolsList()));
    CHECK(Json::Write(*responses.Find(L"initialize")) == Json::Write(f.Server.InitializeResult()));
    CHECK_EQ(size_t{ 7 }, manifest.Find(L"tools")->Items().size());
}

TEST(McpGetFolderListsWhatIsInIt)
{
    Fixture f;
    TempFolder temp;
    temp.MakeFolder(L"big");
    temp.WriteFile(L"big\\a.bin", 20000);
    temp.WriteFile(L"small.txt", 10);

    auto result = f.Call(L"get_folder", Arguments({ { L"path", Value(temp.Path) } }));
    CHECK(!*result.Find(L"isError")->AsBool());
    auto const& folder = *result.Find(L"structuredContent");
    CHECK_EQ(std::wstring(L"new scan"), *folder.Find(L"source")->AsString());
    CHECK_EQ(20010.0, *folder.Find(L"size")->AsNumber());

    auto const& items = folder.Find(L"items")->Items();
    CHECK_EQ(size_t{ 2 }, items.size());
    CHECK_EQ(std::wstring(L"big"), *items[0].Find(L"name")->AsString());
    CHECK_EQ(std::wstring(L"folder"), *items[0].Find(L"kind")->AsString());
    CHECK_EQ(std::wstring(L"file"), *items[1].Find(L"kind")->AsString());

    // The same as text, for clients that read only that.
    auto text = *result.Find(L"content")->Items()[0].Find(L"text")->AsString();
    CHECK(text.find(L"\"small.txt\"") != std::wstring::npos);
}

TEST(McpFindLargestFilesFiltersByExtension)
{
    Fixture f;
    TempFolder temp;
    temp.MakeFolder(L"deep\\er");
    temp.WriteFile(L"deep\\er\\movie.MP4", 9000);
    temp.WriteFile(L"deep\\notes.txt", 50000);

    auto result = f.Call(L"find_largest_files", Arguments({ { L"path", Value(temp.Path) }, { L"extension", Value(L"mp4") } }));
    auto const& files = result.Find(L"structuredContent")->Find(L"files")->Items();
    CHECK_EQ(size_t{ 1 }, files.size());
    CHECK_EQ(temp / L"deep\\er\\movie.MP4", *files[0].Find(L"path")->AsString());
}

TEST(McpRefusesWindowsAndReportsWhatIsMissing)
{
    Fixture f;
    TempFolder temp;
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, MAX_PATH);

    auto item = [](std::wstring const& path)
    {
        auto value = Value::MakeObject();
        value.Set(L"path", path);
        return value;
    };
    auto items = Value::MakeArray();
    items.Append(item(windows));
    items.Append(item(temp / L"not-there.bin"));
    auto result = f.Call(L"select_for_deletion", Arguments({ { L"items", items } }));

    auto const& outcome = *result.Find(L"structuredContent");
    CHECK_EQ(size_t{ 1 }, outcome.Find(L"refused")->Items().size());
    CHECK_EQ(size_t{ 1 }, outcome.Find(L"not_found")->Items().size());
    CHECK(outcome.Find(L"selected")->Items().empty());
    CHECK_EQ(0, f.Told);
}

TEST(McpToolMistakesAreToldToTheAi)
{
    Fixture f;
    auto relative = f.Call(L"get_folder", Arguments({ { L"path", Value(L"Downloads") } }));
    CHECK(*relative.Find(L"isError")->AsBool());

    auto unknown = f.Call(L"format_drive", Value::MakeObject());
    CHECK(*unknown.Find(L"isError")->AsBool());
}

TEST(McpSelectsForDeletionAndKeepsTheReason)
{
    Fixture f;
    TempFolder temp;
    temp.MakeFolder(L"old\\cache");
    temp.WriteFile(L"old\\cache\\blob.bin", 30000);
    temp.WriteFile(L"old\\setup.exe", 5000);

    auto item = [](std::wstring const& path, wchar_t const* reason)
    {
        auto value = Value::MakeObject();
        value.Set(L"path", path);
        value.Set(L"reason", reason);
        return value;
    };
    auto items = Value::MakeArray();
    items.Append(item(temp / L"old\\cache", L"Cache, rebuilt when needed"));
    items.Append(item(temp / L"old\\cache\\blob.bin", L"Inside the cache"));
    items.Append(item(temp / L"old\\setup.exe", L"Installer already run"));

    auto result = f.Call(L"select_for_deletion", Arguments({ { L"items", items } }));
    CHECK(!*result.Find(L"isError")->AsBool());
    auto const& outcome = *result.Find(L"structuredContent");
    CHECK_EQ(size_t{ 3 }, outcome.Find(L"selected")->Items().size());
    CHECK_EQ(1, f.Told);

    // The file inside the folder is counted once, with the folder.
    CHECK_EQ(35000.0 <= *outcome.Find(L"selection_on_disk")->AsNumber(), true);
    CHECK(*outcome.Find(L"selection_on_disk")->AsNumber() < 60000.0);

    // Kept on disk, where the app reads it.
    auto saved = LoadSelection(f.Scans / L"selection.json");
    CHECK_EQ(size_t{ 3 }, saved.size());
    CHECK(saved[0].IsFolder);
    CHECK_EQ(std::wstring(L"Installer already run"), saved[2].Note);

    auto listed = f.Call(L"get_selection", Value::MakeObject());
    CHECK_EQ(size_t{ 3 }, listed.Find(L"structuredContent")->Find(L"items")->Items().size());

    auto paths = Value::MakeArray();
    paths.Append(Value(temp / L"old\\setup.exe"));
    f.Call(L"unselect", Arguments({ { L"paths", paths } }));
    CHECK_EQ(size_t{ 2 }, LoadSelection(f.Scans / L"selection.json").size());

    f.Call(L"unselect", Arguments({ { L"all", Value(true) } }));
    CHECK(LoadSelection(f.Scans / L"selection.json").empty());

    // Nothing was deleted along the way.
    CHECK(GetFileAttributesW((temp / L"old\\setup.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
}

TEST(McpWillNotSelectWindows)
{
    Fixture f;
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, MAX_PATH);
    auto value = Value::MakeObject();
    value.Set(L"path", std::wstring(windows));
    auto items = Value::MakeArray();
    items.Append(value);

    auto result = f.Call(L"select_for_deletion", Arguments({ { L"items", items } }));
    CHECK_EQ(size_t{ 1 }, result.Find(L"structuredContent")->Find(L"refused")->Items().size());
    CHECK_EQ(0, f.Told);
}

