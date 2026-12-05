#include "pch.h"
#include "SelectionStore.h"
#include "DirTree.h"
#include "Json.h"

#include <ShlObj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace FileSize::Core
{
    namespace
    {
        std::wstring LocalAppData()
        {
            PWSTR folder = nullptr;
            std::wstring path;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder)) && folder) path = folder;
            CoTaskMemFree(folder);
            return path;
        }

        std::optional<Json::Value> ReadJson(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return std::nullopt;

            LARGE_INTEGER size{};
            std::string bytes;
            if (GetFileSizeEx(file, &size) && size.QuadPart < 16 * 1024 * 1024)
            {
                bytes.resize(static_cast<std::size_t>(size.QuadPart));
                DWORD read = 0;
                if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) read = 0;
                bytes.resize(read);
            }
            CloseHandle(file);

            auto root = Json::Parse(Json::FromUtf8(bytes));
            if (!root || root->GetKind() != Json::Value::Kind::Object) return std::nullopt;
            return root;
        }

        /// Through a temporary file, so a reader never sees half of it.
        bool WriteJson(std::wstring const& path, Json::Value const& root)
        {
            auto folder = path.substr(0, path.find_last_of(L'\\'));
            SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);

            auto utf8 = Json::ToUtf8(Json::Write(root));
            auto temp = path + L".tmp";
            HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return false;
            DWORD written = 0;
            bool ok = WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) && written == utf8.size();
            CloseHandle(file);
            if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                DeleteFileW(temp.c_str());
                return false;
            }
            return true;
        }

        std::wstring Text(Json::Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value && value->AsString() ? *value->AsString() : std::wstring();
        }

        double Number(Json::Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value && value->AsNumber() ? *value->AsNumber() : 0.0;
        }

        std::vector<SelectedItem> ItemsOf(Json::Value const& root)
        {
            std::vector<SelectedItem> items;
            auto list = root.Find(L"items");
            if (!list || list->GetKind() != Json::Value::Kind::Array) return items;

            for (auto const& value : list->Items())
            {
                SelectedItem item;
                item.Path = Text(value, L"path");
                if (item.Path.empty()) continue;
                item.IsFolder = Text(value, L"kind") == L"folder";
                item.Size = static_cast<std::uint64_t>(Number(value, L"size"));
                item.OnDisk = static_cast<std::uint64_t>(Number(value, L"onDisk"));
                item.Modified = static_cast<std::int64_t>(Number(value, L"modified"));
                item.Note = Text(value, L"note");
                item.Source = Text(value, L"source");
                items.push_back(std::move(item));
            }
            return items;
        }

        Json::Value ItemsValue(std::vector<SelectedItem> const& items)
        {
            auto list = Json::Value::MakeArray();
            for (auto const& item : items)
            {
                auto value = Json::Value::MakeObject();
                value.Set(L"path", item.Path);
                value.Set(L"kind", item.IsFolder ? L"folder" : L"file");
                value.Set(L"size", static_cast<double>(item.Size));
                value.Set(L"onDisk", static_cast<double>(item.OnDisk));
                value.Set(L"modified", static_cast<double>(item.Modified));
                if (!item.Note.empty()) value.Set(L"note", item.Note);
                if (!item.Source.empty()) value.Set(L"source", item.Source);
                list.Append(std::move(value));
            }
            return list;
        }

    }

    std::wstring SelectionPath()
    {
        return LocalAppData() + L"\\FileSize\\selection.json";
    }

    std::vector<SelectedItem> LoadSelection(std::wstring const& path)
    {
        auto root = ReadJson(path);
        return root ? ItemsOf(*root) : std::vector<SelectedItem>{};
    }

    bool SaveSelection(std::wstring const& path, std::vector<SelectedItem> const& items)
    {
        auto root = Json::Value::MakeObject();
        root.Set(L"items", ItemsValue(items));
        return WriteJson(path, root);
    }

    std::uint64_t SelectionOnDisk(std::vector<SelectedItem> const& items)
    {
        auto inside = [](std::wstring const& path, std::wstring const& folder)
        {
            if (path.size() <= folder.size()) return false;
            if (!SameName(std::wstring_view(path).substr(0, folder.size()), folder)) return false;
            return folder.back() == L'\\' || path[folder.size()] == L'\\';
        };

        std::uint64_t total = 0;
        for (auto const& item : items)
        {
            bool counted = std::any_of(items.begin(), items.end(), [&](SelectedItem const& other)
            {
                return other.IsFolder && &other != &item && inside(item.Path, other.Path);
            });
            if (!counted) total += item.OnDisk;
        }
        return total;
    }

}
