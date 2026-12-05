#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/// What a scan found: every folder under a root, each with the files directly
/// in it summed up, and the sums for everything below it.
///
/// Files are not kept one by one. A drive holds ten times as many files as
/// folders, and the table lists a folder's files from the disk when it is
/// opened. What the folders cannot answer on their own is kept beside them:
/// the largest files.
namespace FileSize::Core
{
    using NodeId = std::uint32_t;
    inline constexpr NodeId NoNode = 0xFFFFFFFFu;

    struct Totals
    {
        /// The bytes in the files: what Explorer calls "Size".
        std::uint64_t Size{};
        /// The bytes they take on the drive: less for compressed and sparse
        /// files and cloud files that are online only, and nothing for small
        /// files that live inside the drive's file table.
        std::uint64_t OnDisk{};
        std::uint64_t Files{};
        std::uint64_t Folders{};

        Totals& operator+=(Totals const& other);

        /// Never below zero: a sum that would go negative has drifted, and
        /// zero is closer to the truth than 18 exabytes.
        Totals& operator-=(Totals const& other);

        bool operator==(Totals const&) const = default;
    };

    enum NodeFlags : std::uint32_t
    {
        /// The folder could not be listed: it is in the tree, but empty.
        NoAccess = 1,
        /// A junction, symbolic link or mount point. Not followed, so nothing
        /// is counted twice and no loop is walked forever.
        Link = 2,
        Removed = 4,
    };

    struct Node
    {
        NodeId Parent{ NoNode };
        NodeId FirstChild{ NoNode };
        NodeId NextSibling{ NoNode };
        std::uint32_t NameOffset{};
        std::uint32_t NameLength{};
        std::uint32_t Attributes{};
        std::uint32_t Flags{};
        /// FILETIME, as a number.
        std::int64_t Modified{};

        /// The files directly in this folder.
        Totals Own;

        /// This folder's files and everything under it. Folders counts the
        /// folders below it, not this one.
        Totals Total;
    };

    struct TopFile
    {
        NodeId Folder{ NoNode };
        std::wstring Name;
        std::uint64_t Size{};
        std::uint64_t OnDisk{};
        std::int64_t Modified{};
    };

    class DirTree
    {
    public:
        /// How many of the largest files are kept: enough for a list of
        /// the largest under any big folder.
        static constexpr std::size_t TopFileLimit = 5000;

        /// A folder path: "C:\" for a drive, or a folder without a trailing
        /// backslash.
        explicit DirTree(std::wstring rootPath);

        NodeId Root() const { return 0; }
        std::wstring const& RootPath() const { return m_rootPath; }

        Node const& operator[](NodeId id) const { return m_nodes[id]; }
        std::size_t NodeCount() const { return m_nodes.size(); }

        /// The folder's own name; the whole root path for the root.
        std::wstring_view Name(NodeId id) const;
        std::wstring PathOf(NodeId id) const;

        /// Names compare as Windows compares them: ignoring case.
        NodeId FindChild(NodeId parent, std::wstring_view name) const;

        /// The folder at a full path under the root, or NoNode.
        NodeId Find(std::wstring_view path) const;

        std::vector<NodeId> Children(NodeId id) const;

        /// Neither it nor any folder above it has been removed.
        bool IsLive(NodeId id) const;

        // ---- building, during a scan: nothing is summed until SumTotals

        NodeId AddFolder(NodeId parent, std::wstring_view name, std::uint32_t attributes, std::int64_t modified,
                         std::uint32_t flags);
        void SetOwn(NodeId id, Totals const& own);
        void SetFlags(NodeId id, std::uint32_t flags) { m_nodes[id].Flags = flags; }
        void SumTotals();

        /// Adds to a folder's sums and every folder's above it, so a tree
        /// still being scanned shows what has been found so far.
        void Accumulate(NodeId from, Totals const& delta) { Propagate(from, delta, true); }

        // ---- changes after the scan, each carried up to the root

        void ReplaceOwn(NodeId id, Totals const& own);
        void UpdateFolder(NodeId id, std::uint32_t attributes, std::int64_t modified, std::uint32_t flags);
        void Remove(NodeId id);

        /// Copies another tree in under parent, as a folder called name, and
        /// returns the new folder.
        NodeId Graft(NodeId parent, DirTree const& other, std::wstring_view name, std::uint32_t attributes,
                     std::int64_t modified);

        // ---- what the folders cannot say on their own

        /// The largest files on disk, largest first.
        std::vector<TopFile> const& TopFiles() const { return m_top; }
        void OfferTopFiles(std::vector<TopFile> files);
        void DropTopFilesIn(NodeId folder);

        /// The smallest a file must be to make the list, once it is full.
        std::uint64_t TopFileThreshold() const;

        /// Files with more than one name (hard links), by file ID, and the
        /// folder whose total counts them. The others leave them out.
        std::unordered_map<std::uint64_t, NodeId> const& HardLinks() const { return m_hardLinks; }
        void AddHardLink(std::uint64_t fileId, NodeId owner) { m_hardLinks.emplace(fileId, owner); }

        /// When the scan finished, as FILETIME.
        std::int64_t ScanTime{};
        /// The drive it was made of, to know a saved scan is still about it.
        std::uint32_t VolumeSerial{};

        /// Writes only what is still live, so removed folders do not pile up
        /// in the file. Compact - numbers in as few bytes as they need, names
        /// in UTF-8 - and then compressed: a drive's scan is a few MB.
        /// Through a temporary file: a crash cannot leave half.
        bool Save(std::wstring const& path) const;
        static std::unique_ptr<DirTree> Load(std::wstring const& path);

    private:
        void Propagate(NodeId from, Totals const& delta, bool add);
        void Unlink(NodeId id);
    public:
        bool IsUnder(NodeId id, NodeId ancestor) const;

    private:

        std::wstring m_rootPath;
        std::vector<Node> m_nodes;
        std::vector<wchar_t> m_names;
        std::vector<TopFile> m_top;
        std::unordered_map<std::uint64_t, NodeId> m_hardLinks;
    };

    /// Windows' comparison for file names: ordinal, ignoring case.
    bool SameName(std::wstring_view a, std::wstring_view b);

    /// The extension as DirTree keeps it: lower case with its dot, ".tar"
    /// for "x.tar", the whole name for ".gitignore", empty for "README".
    std::wstring ExtensionOf(std::wstring_view name);

    /// "C:\" stays as it is; anything else loses a trailing backslash.
    std::wstring JoinPath(std::wstring_view folder, std::wstring_view name);
    std::wstring ParentPath(std::wstring_view path);
}
