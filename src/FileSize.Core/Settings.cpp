#include "pch.h"
#include "Settings.h"

#include <ShlObj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace FileSize::Core
{
    namespace
    {
        std::wstring Known(KNOWNFOLDERID const& id)
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) && path)
                result = path;
            CoTaskMemFree(path);
            return result;
        }

        std::optional<std::string> ReadAllBytes(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return std::nullopt;

            LARGE_INTEGER size{};
            std::optional<std::string> result;
            if (GetFileSizeEx(file, &size) && size.QuadPart < 1024 * 1024)
            {
                std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
                DWORD read = 0;
                if (::ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr))
                {
                    bytes.resize(read);
                    result = std::move(bytes);
                }
            }
            CloseHandle(file);
            return result;
        }

        constexpr std::pair<SortColumn, wchar_t const*> SortNames[] = {
            { SortColumn::Name, L"name" },       { SortColumn::OnDisk, L"onDisk" },
            { SortColumn::Size, L"size" },       { SortColumn::Files, L"files" },
            { SortColumn::Folders, L"folders" }, { SortColumn::Modified, L"modified" },
            { SortColumn::Type, L"type" },
        };
    }

    std::wstring AppSettings::DefaultDirectory()
    {
        return Known(FOLDERID_RoamingAppData) + L"\\FileSize";
    }

    std::wstring AppSettings::DefaultPath()
    {
        return DefaultDirectory() + L"\\settings.json";
    }

    std::wstring AppSettings::ScanDirectory()
    {
        return Known(FOLDERID_LocalAppData) + L"\\FileSize\\Scans";
    }

    AppSettings AppSettings::Load(std::optional<std::wstring> const& path)
    {
        auto bytes = ReadAllBytes(path.value_or(DefaultPath()));
        if (!bytes) return {};

        auto root = Json::Parse(Json::FromUtf8(*bytes));
        if (!root) return {};
        return FromJson(*root);
    }

    bool AppSettings::Save(std::optional<std::wstring> const& path) const
    {
        auto target = path.value_or(DefaultPath());
        auto folder = target.substr(0, target.find_last_of(L'\\'));
        CreateDirectoryW(folder.c_str(), nullptr);

        auto utf8 = Json::ToUtf8(Json::Write(ToJson()));
        auto temp = target + L".tmp";
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;

        DWORD written = 0;
        bool ok = WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) &&
                  written == utf8.size();
        CloseHandle(file);

        if (!ok || !MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
        {
            DeleteFileW(temp.c_str());
            return false;
        }
        return true;
    }

    AppSettings AppSettings::FromJson(Json::Value const& root)
    {
        AppSettings settings;

        if (auto value = root.Find(L"otherDrives"); value && value->AsBool())
            settings.OtherDrives = *value->AsBool();

        if (auto value = root.Find(L"sort"); value && value->AsString())
            for (auto const& [column, name] : SortNames)
                if (*value->AsString() == name) settings.Sort = column;

        if (auto value = root.Find(L"descending"); value && value->AsBool())
            settings.Descending = *value->AsBool();

        if (auto value = root.Find(L"lastDrive"); value && value->AsString())
            settings.LastDrive = *value->AsString();

        if (auto value = root.Find(L"paneWidth"); value && value->AsInt())
            settings.PaneWidth = std::clamp(*value->AsInt(), 220, 520);

        if (auto value = root.Find(L"selectionOpen"); value && value->AsBool())
            settings.SelectionOpen = *value->AsBool();

        if (auto value = root.Find(L"flatList"); value && value->AsBool())
            settings.FlatList = *value->AsBool();

        if (auto window = root.Find(L"window"))
        {
            auto number = [&](wchar_t const* name) { auto v = window->Find(name); return v && v->AsInt() ? *v->AsInt() : 0; };
            settings.Window.X = number(L"x");
            settings.Window.Y = number(L"y");
            settings.Window.Width = number(L"width");
            settings.Window.Height = number(L"height");
            if (auto v = window->Find(L"maximized"); v && v->AsBool()) settings.Window.Maximized = *v->AsBool();
            settings.Window.Known = settings.Window.Width > 0 && settings.Window.Height > 0;
        }

        if (auto drives = root.Find(L"drives"); drives && drives->GetKind() == Json::Value::Kind::Object)
        {
            for (auto const& [name, value] : drives->Members())
            {
                DriveState state;
                if (auto v = value.Find(L"view"); v && v->AsString()) state.ViewRoot = *v->AsString();
                if (auto v = value.Find(L"expanded"); v && v->GetKind() == Json::Value::Kind::Array)
                    for (auto const& item : v->Items())
                        if (auto path = item.AsString(); path && state.Expanded.size() < ExpandedLimit)
                            state.Expanded.push_back(*path);
                settings.Drives[name] = std::move(state);
            }
        }

        if (auto value = root.Find(L"columns"); value && value->GetKind() == Json::Value::Kind::Array)
        {
            settings.Columns.clear();
            for (auto const& item : value->Items())
                if (auto id = item.AsString()) settings.Columns.push_back(*id);
        }

        if (auto widths = root.Find(L"columnWidths"); widths && widths->GetKind() == Json::Value::Kind::Object)
            for (auto const& [id, value] : widths->Members())
                if (auto width = value.AsNumber(); width && *width >= 1 && *width <= 4000)
                    settings.ColumnWidths[id] = *width;

        return settings;
    }

    Json::Value AppSettings::ToJson() const
    {
        auto root = Json::Value::MakeObject();
        root.Set(L"otherDrives", OtherDrives);
        for (auto const& [column, name] : SortNames)
            if (column == Sort) root.Set(L"sort", name);
        root.Set(L"descending", Descending);
        root.Set(L"lastDrive", LastDrive);

        auto columns = Json::Value::MakeArray();
        for (auto const& id : Columns)
            columns.Append(Json::Value(id));
        root.Set(L"columns", std::move(columns));
        auto widths = Json::Value::MakeObject();
        for (auto const& [id, width] : ColumnWidths)
            widths.Set(id, Json::Value(width));
        root.Set(L"columnWidths", std::move(widths));
        root.Set(L"flatList", FlatList);
        root.Set(L"paneWidth", PaneWidth);
        root.Set(L"selectionOpen", SelectionOpen);

        if (Window.Known)
        {
            auto window = Json::Value::MakeObject();
            window.Set(L"x", Window.X);
            window.Set(L"y", Window.Y);
            window.Set(L"width", Window.Width);
            window.Set(L"height", Window.Height);
            window.Set(L"maximized", Window.Maximized);
            root.Set(L"window", std::move(window));
        }

        auto drives = Json::Value::MakeObject();
        for (auto const& [name, state] : Drives)
        {
            auto drive = Json::Value::MakeObject();
            drive.Set(L"view", state.ViewRoot);
            auto expanded = Json::Value::MakeArray();
            std::size_t count = 0;
            for (auto const& path : state.Expanded)
                if (count++ < ExpandedLimit) expanded.Append(Json::Value(path));
            drive.Set(L"expanded", std::move(expanded));
            drives.Set(name, std::move(drive));
        }
        root.Set(L"drives", std::move(drives));
        return root;
    }
}
