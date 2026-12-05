#include "pch.h"
#include "DirTree.h"

#include <compressapi.h>
#pragma comment(lib, "Cabinet.lib")

namespace FileSize::Core
{
    Totals& Totals::operator+=(Totals const& other)
    {
        Size += other.Size;
        OnDisk += other.OnDisk;
        Files += other.Files;
        Folders += other.Folders;
        return *this;
    }

    Totals& Totals::operator-=(Totals const& other)
    {
        auto minus = [](std::uint64_t a, std::uint64_t b) { return a > b ? a - b : 0; };
        Size = minus(Size, other.Size);
        OnDisk = minus(OnDisk, other.OnDisk);
        Files = minus(Files, other.Files);
        Folders = minus(Folders, other.Folders);
        return *this;
    }

    bool SameName(std::wstring_view a, std::wstring_view b)
    {
        return a.size() == b.size() &&
               CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
                   CSTR_EQUAL;
    }

    std::wstring ExtensionOf(std::wstring_view name)
    {
        auto dot = name.find_last_of(L'.');
        if (dot == std::wstring_view::npos || dot + 1 == name.size()) return {};

        std::wstring ext(name.substr(dot));
        CharLowerBuffW(ext.data(), static_cast<DWORD>(ext.size()));
        return ext;
    }

    std::wstring JoinPath(std::wstring_view folder, std::wstring_view name)
    {
        std::wstring path(folder);
        if (!path.empty() && path.back() != L'\\') path += L'\\';
        path += name;
        return path;
    }

    std::wstring ParentPath(std::wstring_view path)
    {
        while (path.size() > 3 && path.back() == L'\\') path.remove_suffix(1);
        auto slash = path.find_last_of(L'\\');
        if (slash == std::wstring_view::npos) return {};

        // "C:\x" -> "C:\", keeping the root's backslash; a UNC share's root
        // has no parent worth walking to.
        if (slash == 2 && path[1] == L':') return std::wstring(path.substr(0, 3));
        return std::wstring(path.substr(0, slash));
    }

    DirTree::DirTree(std::wstring rootPath) : m_rootPath(std::move(rootPath))
    {
        if (m_rootPath.size() > 3 && m_rootPath.back() == L'\\') m_rootPath.pop_back();
        m_nodes.emplace_back();
    }

    std::wstring_view DirTree::Name(NodeId id) const
    {
        if (id == 0) return m_rootPath;
        auto const& node = m_nodes[id];
        return { m_names.data() + node.NameOffset, node.NameLength };
    }

    std::wstring DirTree::PathOf(NodeId id) const
    {
        std::vector<std::wstring_view> parts;
        for (NodeId at = id; at != 0 && at != NoNode; at = m_nodes[at].Parent)
            parts.push_back(Name(at));

        std::wstring path = m_rootPath;
        for (auto it = parts.rbegin(); it != parts.rend(); ++it)
            path = JoinPath(path, *it);
        return path;
    }

    NodeId DirTree::FindChild(NodeId parent, std::wstring_view name) const
    {
        for (NodeId child = m_nodes[parent].FirstChild; child != NoNode; child = m_nodes[child].NextSibling)
            if (SameName(Name(child), name))
                return child;
        return NoNode;
    }

    NodeId DirTree::Find(std::wstring_view path) const
    {
        while (path.size() > 3 && path.back() == L'\\') path.remove_suffix(1);

        // "C:" is the drive, as "C:\" is.
        std::wstring_view root = m_rootPath;
        if (path.size() == 2 && path[1] == L':' && root.size() == 3 && SameName(path, root.substr(0, 2))) return 0;

        if (path.size() < root.size() || !SameName(path.substr(0, root.size()), root)) return NoNode;

        auto rest = path.substr(root.size());
        if (!rest.empty() && rest.front() == L'\\') rest.remove_prefix(1);
        else if (!rest.empty() && root.back() != L'\\') return NoNode;   // "C:\Foo" is not "C:\Foobar"

        NodeId at = 0;
        while (!rest.empty() && at != NoNode)
        {
            auto slash = rest.find(L'\\');
            auto part = rest.substr(0, slash);
            at = FindChild(at, part);
            rest = slash == std::wstring_view::npos ? std::wstring_view{} : rest.substr(slash + 1);
        }
        return at;
    }

    std::vector<NodeId> DirTree::Children(NodeId id) const
    {
        std::vector<NodeId> children;
        for (NodeId child = m_nodes[id].FirstChild; child != NoNode; child = m_nodes[child].NextSibling)
            children.push_back(child);
        return children;
    }

    bool DirTree::IsLive(NodeId id) const
    {
        for (NodeId at = id; at != NoNode; at = m_nodes[at].Parent)
            if (m_nodes[at].Flags & NodeFlags::Removed)
                return false;
        return id < m_nodes.size();
    }

    bool DirTree::IsUnder(NodeId id, NodeId ancestor) const
    {
        for (NodeId at = id; at != NoNode; at = m_nodes[at].Parent)
            if (at == ancestor)
                return true;
        return false;
    }

    NodeId DirTree::AddFolder(NodeId parent, std::wstring_view name, std::uint32_t attributes, std::int64_t modified,
                              std::uint32_t flags)
    {
        NodeId id = static_cast<NodeId>(m_nodes.size());
        Node& node = m_nodes.emplace_back();
        node.Parent = parent;
        node.NameOffset = static_cast<std::uint32_t>(m_names.size());
        node.NameLength = static_cast<std::uint32_t>(name.size());
        node.Attributes = attributes;
        node.Modified = modified;
        node.Flags = flags;
        m_names.insert(m_names.end(), name.begin(), name.end());

        node.NextSibling = m_nodes[parent].FirstChild;
        m_nodes[parent].FirstChild = id;
        return id;
    }

    void DirTree::SetOwn(NodeId id, Totals const& own)
    {
        auto& node = m_nodes[id];
        node.Own = own;
        node.Own.Folders = 0;
    }

    void DirTree::SumTotals()
    {
        for (auto& node : m_nodes)
            node.Total = node.Own;

        // A folder's id is always above its parent's, so walking down the
        // ids finishes every folder before its parent takes its sum.
        for (NodeId id = static_cast<NodeId>(m_nodes.size()); id-- > 1;)
        {
            auto const& node = m_nodes[id];
            if (node.Flags & NodeFlags::Removed) continue;
            auto& parent = m_nodes[node.Parent].Total;
            parent += node.Total;
            parent.Folders += 1;
        }
    }

    void DirTree::Propagate(NodeId from, Totals const& delta, bool add)
    {
        for (NodeId at = from; at != NoNode; at = m_nodes[at].Parent)
        {
            if (add) m_nodes[at].Total += delta;
            else m_nodes[at].Total -= delta;
        }
    }

    void DirTree::ReplaceOwn(NodeId id, Totals const& own)
    {
        Totals old = m_nodes[id].Own;
        Propagate(id, old, false);
        SetOwn(id, own);
        Propagate(id, m_nodes[id].Own, true);
    }

    void DirTree::UpdateFolder(NodeId id, std::uint32_t attributes, std::int64_t modified, std::uint32_t flags)
    {
        auto& node = m_nodes[id];
        node.Attributes = attributes;
        node.Modified = modified;
        node.Flags = (node.Flags & NodeFlags::Removed) | flags;
    }

    void DirTree::Unlink(NodeId id)
    {
        auto& parent = m_nodes[m_nodes[id].Parent];
        if (parent.FirstChild == id)
        {
            parent.FirstChild = m_nodes[id].NextSibling;
            return;
        }
        for (NodeId at = parent.FirstChild; at != NoNode; at = m_nodes[at].NextSibling)
        {
            if (m_nodes[at].NextSibling == id)
            {
                m_nodes[at].NextSibling = m_nodes[id].NextSibling;
                return;
            }
        }
    }

    void DirTree::Remove(NodeId id)
    {
        if (id == 0 || id >= m_nodes.size() || (m_nodes[id].Flags & NodeFlags::Removed)) return;

        Totals gone = m_nodes[id].Total;
        gone.Folders += 1;
        Propagate(m_nodes[id].Parent, gone, false);

        Unlink(id);
        m_nodes[id].Flags |= NodeFlags::Removed;

        std::erase_if(m_top, [&](TopFile const& file) { return IsUnder(file.Folder, id); });
    }

    NodeId DirTree::Graft(NodeId parent, DirTree const& other, std::wstring_view name, std::uint32_t attributes,
                          std::int64_t modified)
    {
        std::vector<NodeId> map(other.m_nodes.size(), NoNode);

        auto copyOwn = [&](NodeId from, NodeId to) { SetOwn(to, other.m_nodes[from].Own); };

        NodeId top = AddFolder(parent, name, attributes, modified, other.m_nodes[0].Flags & ~NodeFlags::Removed);
        map[0] = top;
        copyOwn(0, top);

        // Parents before children, as AddFolder needs, by walking the live
        // tree rather than the array: removed folders stay behind.
        std::vector<NodeId> stack{ 0 };
        while (!stack.empty())
        {
            NodeId from = stack.back();
            stack.pop_back();
            for (NodeId child = other.m_nodes[from].FirstChild; child != NoNode; child = other.m_nodes[child].NextSibling)
            {
                auto const& node = other.m_nodes[child];
                NodeId to = AddFolder(map[from], other.Name(child), node.Attributes, node.Modified, node.Flags);
                map[child] = to;
                copyOwn(child, to);
                stack.push_back(child);
            }
        }

        // The new folders' sums, from the bottom up, then once into the
        // folders above.
        for (NodeId from = static_cast<NodeId>(map.size()); from-- > 0;)
            if (map[from] != NoNode)
                m_nodes[map[from]].Total = other.m_nodes[from].Total;

        Totals added = m_nodes[top].Total;
        added.Folders += 1;
        Propagate(parent, added, true);

        std::vector<TopFile> files;
        for (auto const& file : other.m_top)
        {
            if (file.Folder >= map.size() || map[file.Folder] == NoNode) continue;
            auto copy = file;
            copy.Folder = map[file.Folder];
            files.push_back(std::move(copy));
        }
        OfferTopFiles(std::move(files));

        for (auto const& [fileId, owner] : other.m_hardLinks)
            if (owner < map.size() && map[owner] != NoNode)
                m_hardLinks.emplace(fileId, map[owner]);

        return top;
    }

    void DirTree::OfferTopFiles(std::vector<TopFile> files)
    {
        if (files.empty()) return;

        m_top.insert(m_top.end(), std::make_move_iterator(files.begin()), std::make_move_iterator(files.end()));
        std::stable_sort(m_top.begin(), m_top.end(), [](TopFile const& a, TopFile const& b)
        {
            return a.OnDisk != b.OnDisk ? a.OnDisk > b.OnDisk : a.Size > b.Size;
        });
        if (m_top.size() > TopFileLimit) m_top.resize(TopFileLimit);
    }

    void DirTree::DropTopFilesIn(NodeId folder)
    {
        std::erase_if(m_top, [&](TopFile const& file) { return file.Folder == folder; });
    }

    std::uint64_t DirTree::TopFileThreshold() const
    {
        return m_top.size() < TopFileLimit ? 0 : m_top.back().OnDisk;
    }

    // ---- the file

    namespace
    {
        constexpr std::uint32_t Magic = 0x545A5346;   // "FSZT"
        /// 2: no file types; numbers as varints, names as UTF-8, compressed.
        constexpr std::uint32_t Version = 2;

        /// FILETIME ticks to the second: all a table shows, in fewer bytes.
        constexpr std::int64_t TicksPerSecond = 10'000'000;

        struct Writer
        {
            std::vector<char> Bytes;

            template <typename T>
            void Fixed(T value)
            {
                static_assert(std::is_trivially_copyable_v<T>);
                auto p = reinterpret_cast<char const*>(&value);
                Bytes.insert(Bytes.end(), p, p + sizeof(T));
            }

            /// Seven bits a byte, low first: a folder's size is mostly small.
            void Number(std::uint64_t value)
            {
                while (value >= 0x80)
                {
                    Bytes.push_back(static_cast<char>((value & 0x7F) | 0x80));
                    value >>= 7;
                }
                Bytes.push_back(static_cast<char>(value));
            }

            void Text(std::wstring_view text)
            {
                int length = text.empty() ? 0
                    : WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
                Number(static_cast<std::uint64_t>(length));
                if (length == 0) return;
                auto at = Bytes.size();
                Bytes.resize(at + static_cast<std::size_t>(length));
                WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), Bytes.data() + at, length,
                                    nullptr, nullptr);
            }
        };

        struct Reader
        {
            std::string_view Bytes;
            bool Ok{ true };

            template <typename T>
            T Fixed()
            {
                T value{};
                if (Bytes.size() < sizeof(T)) { Ok = false; return value; }
                std::memcpy(&value, Bytes.data(), sizeof(T));
                Bytes.remove_prefix(sizeof(T));
                return value;
            }

            std::uint64_t Number()
            {
                std::uint64_t value = 0;
                for (int shift = 0; shift < 64; shift += 7)
                {
                    if (Bytes.empty()) break;
                    auto byte = static_cast<unsigned char>(Bytes.front());
                    Bytes.remove_prefix(1);
                    value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
                    if (!(byte & 0x80)) return value;
                }
                Ok = false;
                return 0;
            }

            std::wstring Text()
            {
                auto length = Number();
                if (!Ok || length > Bytes.size()) { Ok = false; return {}; }
                std::wstring text;
                if (length > 0)
                {
                    int wide = MultiByteToWideChar(CP_UTF8, 0, Bytes.data(), static_cast<int>(length), nullptr, 0);
                    text.resize(static_cast<std::size_t>(wide));
                    MultiByteToWideChar(CP_UTF8, 0, Bytes.data(), static_cast<int>(length), text.data(), wide);
                }
                Bytes.remove_prefix(static_cast<std::size_t>(length));
                return text;
            }
        };

        bool WriteAll(std::wstring const& path, std::vector<char> const& bytes)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return false;

            bool written = true;
            std::size_t at = 0;
            while (written && at < bytes.size())
            {
                DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - at, 64 << 20));
                DWORD done = 0;
                written = WriteFile(file, bytes.data() + at, chunk, &done, nullptr) && done == chunk;
                at += done;
            }
            CloseHandle(file);
            return written;
        }

        std::optional<std::string> ReadAll(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (file == INVALID_HANDLE_VALUE) return std::nullopt;

            LARGE_INTEGER size{};
            std::string bytes;
            bool read = GetFileSizeEx(file, &size) && size.QuadPart < (1ll << 32);
            if (read)
            {
                bytes.resize(static_cast<std::size_t>(size.QuadPart));
                std::size_t at = 0;
                while (read && at < bytes.size())
                {
                    DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - at, 64 << 20));
                    DWORD done = 0;
                    read = ReadFile(file, bytes.data() + at, chunk, &done, nullptr) && done == chunk;
                    at += done;
                }
            }
            CloseHandle(file);
            if (!read) return std::nullopt;
            return bytes;
        }
    }

    bool DirTree::Save(std::wstring const& path) const
    {
        // New ids for the live folders, parents first.
        std::vector<NodeId> map(m_nodes.size(), NoNode);
        std::vector<NodeId> order;
        order.reserve(m_nodes.size());
        std::vector<NodeId> stack{ 0 };
        while (!stack.empty())
        {
            NodeId id = stack.back();
            stack.pop_back();
            map[id] = static_cast<NodeId>(order.size());
            order.push_back(id);
            for (NodeId child = m_nodes[id].FirstChild; child != NoNode; child = m_nodes[child].NextSibling)
                stack.push_back(child);
        }

        Writer out;
        out.Text(m_rootPath);
        out.Fixed(ScanTime);
        out.Fixed(VolumeSerial);

        out.Number(order.size());
        for (std::size_t index = 0; index < order.size(); ++index)
        {
            NodeId id = order[index];
            auto const& node = m_nodes[id];
            // How far back the parent is: in this order, usually close by.
            out.Number(id == 0 ? 0 : index - map[node.Parent]);
            out.Text(id == 0 ? std::wstring_view{} : Name(id));
            out.Number(node.Attributes);
            out.Number(node.Flags & ~NodeFlags::Removed);
            out.Number(static_cast<std::uint64_t>(std::max<std::int64_t>(node.Modified, 0) / TicksPerSecond));
            out.Number(node.Own.Size);
            out.Number(node.Own.OnDisk);
            out.Number(node.Own.Files);
        }

        std::vector<TopFile const*> top;
        for (auto const& file : m_top)
            if (map[file.Folder] != NoNode) top.push_back(&file);
        out.Number(top.size());
        for (auto const* file : top)
        {
            out.Number(map[file->Folder]);
            out.Text(file->Name);
            out.Number(file->Size);
            out.Number(file->OnDisk);
            out.Number(static_cast<std::uint64_t>(std::max<std::int64_t>(file->Modified, 0) / TicksPerSecond));
        }

        std::size_t links = 0;
        for (auto const& [fileId, owner] : m_hardLinks)
            if (map[owner] != NoNode) ++links;
        out.Number(links);
        for (auto const& [fileId, owner] : m_hardLinks)
        {
            if (map[owner] == NoNode) continue;
            out.Fixed(fileId);
            out.Number(map[owner]);
        }

        // Compressed with Windows' own XPRESS: names and numbers repeat a lot.
        COMPRESSOR_HANDLE compressor{};
        if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &compressor)) return false;
        SIZE_T needed = 0;
        Compress(compressor, out.Bytes.data(), out.Bytes.size(), nullptr, 0, &needed);
        std::vector<char> packed(16 + needed);
        SIZE_T size = 0;
        bool ok = Compress(compressor, out.Bytes.data(), out.Bytes.size(), packed.data() + 16, needed, &size);
        CloseCompressor(compressor);
        if (!ok) return false;

        std::uint64_t raw = out.Bytes.size();
        std::memcpy(packed.data(), &Magic, 4);
        std::memcpy(packed.data() + 4, &Version, 4);
        std::memcpy(packed.data() + 8, &raw, 8);
        packed.resize(16 + size);

        std::wstring temp = path + L".tmp";
        if (!WriteAll(temp, packed) || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
        {
            DeleteFileW(temp.c_str());
            return false;
        }
        return true;
    }

    std::unique_ptr<DirTree> DirTree::Load(std::wstring const& path)
    {
        auto packed = ReadAll(path);
        if (!packed || packed->size() < 16) return nullptr;

        std::uint32_t magic = 0, version = 0;
        std::uint64_t raw = 0;
        std::memcpy(&magic, packed->data(), 4);
        std::memcpy(&version, packed->data() + 4, 4);
        std::memcpy(&raw, packed->data() + 8, 8);
        // An older format is simply scanned again.
        if (magic != Magic || version != Version || raw > (1ull << 32)) return nullptr;

        std::string bytes(static_cast<std::size_t>(raw), '\0');
        DECOMPRESSOR_HANDLE decompressor{};
        if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &decompressor)) return nullptr;
        SIZE_T size = 0;
        bool ok = Decompress(decompressor, packed->data() + 16, packed->size() - 16, bytes.data(), bytes.size(), &size);
        CloseDecompressor(decompressor);
        if (!ok || size != raw) return nullptr;

        Reader in{ bytes };
        auto tree = std::make_unique<DirTree>(in.Text());
        tree->ScanTime = in.Fixed<std::int64_t>();
        tree->VolumeSerial = in.Fixed<std::uint32_t>();

        auto nodeCount = in.Number();
        if (!in.Ok || nodeCount == 0 || nodeCount > bytes.size()) return nullptr;
        tree->m_nodes.reserve(static_cast<std::size_t>(nodeCount));

        for (std::uint64_t i = 0; in.Ok && i < nodeCount; ++i)
        {
            auto back = in.Number();
            auto name = in.Text();
            auto attributes = static_cast<std::uint32_t>(in.Number());
            auto flags = static_cast<std::uint32_t>(in.Number());
            auto modified = static_cast<std::int64_t>(in.Number()) * TicksPerSecond;
            Totals own;
            own.Size = in.Number();
            own.OnDisk = in.Number();
            own.Files = in.Number();
            if (!in.Ok) return nullptr;

            NodeId id = 0;
            if (i == 0)
            {
                tree->m_nodes[0].Attributes = attributes;
                tree->m_nodes[0].Flags = flags;
                tree->m_nodes[0].Modified = modified;
            }
            else
            {
                // Parents come first: anything else is a damaged file.
                if (back == 0 || back > i) return nullptr;
                id = tree->AddFolder(static_cast<NodeId>(i - back), name, attributes, modified, flags);
            }
            tree->SetOwn(id, own);
        }

        auto topCount = in.Number();
        std::vector<TopFile> top;
        for (std::uint64_t i = 0; in.Ok && i < topCount; ++i)
        {
            TopFile entry;
            entry.Folder = static_cast<NodeId>(in.Number());
            entry.Name = in.Text();
            entry.Size = in.Number();
            entry.OnDisk = in.Number();
            entry.Modified = static_cast<std::int64_t>(in.Number()) * TicksPerSecond;
            if (entry.Folder >= nodeCount) return nullptr;
            top.push_back(std::move(entry));
        }

        auto linkCount = in.Number();
        for (std::uint64_t i = 0; in.Ok && i < linkCount; ++i)
        {
            auto fileId = in.Fixed<std::uint64_t>();
            auto owner = in.Number();
            if (owner >= nodeCount) return nullptr;
            tree->m_hardLinks.emplace(fileId, static_cast<NodeId>(owner));
        }

        if (!in.Ok) return nullptr;

        tree->SumTotals();
        tree->OfferTopFiles(std::move(top));
        return tree;
    }
}
