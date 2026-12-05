#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "DirTree.h"
#include "Json.h"
#include "SelectionStore.h"

/// File Size's MCP server: what takes the space on this PC, for AI apps -
/// Claude, VS Code, Windows' own agents - over the Model Context Protocol.
///
/// The protocol and the tools live here, in the Core, so the tests can talk
/// to it directly; FileSize.Mcp is only the pipe (stdin and stdout, one JSON
/// message a line).
namespace FileSize::Core::Mcp
{
    /// The protocol version answered when the client asks for one this
    /// server does not know.
    inline constexpr wchar_t ProtocolVersion[] = L"2025-11-25";

    struct Context
    {
        /// Where the app keeps its saved scans (AppSettings::ScanDirectory).
        std::wstring ScanDirectory;
        /// FileSize.exe, for open_in_file_size. Empty: the tool says so.
        std::wstring AppPath;
        /// "1.0.0"
        std::wstring Version;
        /// The selection both the app and the server keep (SelectionPath).
        std::wstring SelectionFile;
        /// Tells a running File Size the selection changed. Empty: nothing.
        std::function<void()> SelectionChanged;
    };

    class Server
    {
    public:
        explicit Server(Context context);
        ~Server();

        /// One JSON-RPC message in, the answer out; nothing for a
        /// notification, which has no answer.
        std::optional<Json::Value> Handle(Json::Value const& message);

        /// What initialize answers, and tools/list: also written into the
        /// package's manifest, so Windows can show the server unstarted.
        Json::Value InitializeResult(std::wstring const& requested = {}) const;
        Json::Value ToolsList() const;

        /// The MCP bundle manifest (MCPB 0.3) that the Store package carries
        /// as mcp\manifest.json, with the two answers above in it.
        Json::Value Manifest() const;

        /// A tool by name, with its arguments: the result as tools/call
        /// answers it, content and structuredContent.
        Json::Value CallTool(std::wstring const& name, Json::Value const& arguments);

    private:
        struct Saved
        {
            std::unique_ptr<DirTree> Tree;
            std::int64_t FileTime{};
        };

        /// The drive's saved scan, read again when the app has written a
        /// newer one. Null when there is none.
        DirTree const* SavedScan(std::wstring const& root);

        Json::Value ListDrives();
        Json::Value GetFolder(Json::Value const& arguments);
        Json::Value FindLargestFiles(Json::Value const& arguments);
        Json::Value OpenInFileSize(Json::Value const& arguments);
        Json::Value SelectForDeletion(Json::Value const& arguments);
        Json::Value GetSelection();
        Json::Value Unselect(Json::Value const& arguments);

        /// An item for a list, from {path, reason}: its sizes from the saved
        /// scan or a scan now. Nothing, and why in refused or missing, for
        /// one that cannot be selected.
        std::optional<SelectedItem> ItemFor(Json::Value const& value, Json::Value& refused, Json::Value& missing);

        Context m_context;
        std::map<std::wstring, Saved> m_saved;
    };

    /// A tool's failure, said to the AI rather than thrown at the protocol.
    struct ToolError
    {
        std::wstring Message;
    };
}
