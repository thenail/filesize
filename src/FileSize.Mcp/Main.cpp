// filesize-mcp.exe: File Size's MCP server, for AI apps on this PC.
//
//   filesize-mcp              Speaks MCP on stdin and stdout, one JSON message a line.
//   filesize-mcp --manifest   Writes the MCP bundle manifest the Store package carries.
//   filesize-mcp --version    Writes the version.
//
// Everything it knows and does is in the Core (McpServer.cpp); this is the
// pipe. Anything it has to say to a person goes to stderr, which MCP clients
// show in their logs: stdout is the protocol's alone.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "McpServer.h"
#include "SelectionStore.h"
#include "Settings.h"

#pragma comment(lib, "version.lib")

namespace
{
    namespace Core = FileSize::Core;

    std::wstring ExecutablePath()
    {
        std::wstring path(MAX_PATH, L'\0');
        for (;;)
        {
            DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            if (length < path.size())
            {
                path.resize(length);
                return path;
            }
            path.resize(path.size() * 2);
        }
    }

    /// The version of the app beside the server - one number for both,
    /// kept in FileSize.rc. "1.0.0".
    std::wstring VersionOf(std::wstring const& file)
    {
        DWORD size = GetFileVersionInfoSizeW(file.c_str(), nullptr);
        if (size == 0) return L"1.0.0";
        std::vector<BYTE> data(size);
        VS_FIXEDFILEINFO* info{};
        UINT length{};
        if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data()) ||
            !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info)
            return L"1.0.0";
        return std::to_wstring(HIWORD(info->dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(info->dwFileVersionMS)) +
               L"." + std::to_wstring(HIWORD(info->dwFileVersionLS));
    }

    /// A running File Size reads the selection again:
    /// its window, marked with this property (MainWindow.xaml.cpp), gets a
    /// WM_COPYDATA with the tag.
    void TellTheApp(std::uintptr_t tag)
    {
        EnumWindows([](HWND window, LPARAM tag) -> BOOL
        {
            if (!GetPropW(window, L"FileSize.MainWindow")) return TRUE;
            COPYDATASTRUCT data{};
            data.dwData = static_cast<ULONG_PTR>(tag);
            DWORD_PTR result = 0;
            SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 2000, &result);
            return FALSE;
        }, static_cast<LPARAM>(tag));
    }

    void WriteLine(std::wstring const& text)
    {
        auto utf8 = Core::Json::ToUtf8(text);
        utf8 += '\n';
        fwrite(utf8.data(), 1, utf8.size(), stdout);
        fflush(stdout);
    }
}

int wmain(int argc, wchar_t** argv)
{
    // Bytes in, bytes out: no CR added to a line, nothing translated.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    auto exe = ExecutablePath();
    auto folder = exe.substr(0, exe.find_last_of(L'\\'));
    auto app = folder + L"\\FileSize.exe";

    Core::Mcp::Context context;
    context.ScanDirectory = Core::AppSettings::ScanDirectory();
    context.AppPath = GetFileAttributesW(app.c_str()) != INVALID_FILE_ATTRIBUTES ? app : std::wstring();
    context.Version = VersionOf(context.AppPath.empty() ? exe : app);
    context.SelectionFile = Core::SelectionPath();
    context.SelectionChanged = [] { TellTheApp(Core::SelectionChangedMessage); };

    Core::Mcp::Server server(context);

    std::wstring option = argc > 1 ? argv[1] : L"";
    if (option == L"--manifest")
    {
        WriteLine(Core::Json::Write(server.Manifest()));
        return 0;
    }
    if (option == L"--version")
    {
        WriteLine(context.Version);
        return 0;
    }

    std::string line;
    while (std::getline(std::cin, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find_first_not_of(" \t") == std::string::npos) continue;

        auto message = Core::Json::Parse(Core::Json::FromUtf8(line));
        if (!message || message->GetKind() != Core::Json::Value::Kind::Object)
        {
            WriteLine(LR"({"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"Parse error"}})");
            continue;
        }

        if (auto reply = server.Handle(*message))
            WriteLine(Core::Json::WriteCompact(*reply));
    }
    return 0;
}
