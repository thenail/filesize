#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "DirTree.h"
#include "SelectionStore.h"

/// The pane's fixed lists of what is worth deleting, below the drives: one
/// that is safe (it comes back by itself), one to look over, and one only
/// the user can judge. Drawn from a drive's scan, with the disk read only
/// where the scan cannot answer: a project's marker file, the Downloads
/// folder's files, and the contents of files that may be copies.
namespace FileSize::Core
{
    enum class SuggestionKind
    {
        /// Temporary files, caches, crash reports, the build output of
        /// projects left alone for months, and old installers in Downloads:
        /// whatever needs them makes or fetches them again.
        Cleanup,
        /// Copies of the same large file - all but one - and disk images
        /// not used for months.
        Duplicates,
        /// Large files not changed for years.
        Old,
        /// What has sat in Downloads for months.
        Downloads,
        /// What Windows leaves behind: the previous Windows after an
        /// upgrade, installed updates' downloads, its temporary files and
        /// crash dumps.
        Windows,
        /// Versions side by side, all but the newest: SDKs, IDE data, phone
        /// backups, and Unity editors none of the projects found uses.
        Versions,
        /// What is in the Recycle Bin, which takes space until it is emptied.
        RecycleBin,
    };

    /// Why something is on a list. The app words it; Core stays free of
    /// language.
    enum class SuggestionReason
    {
        Temp,
        /// Detail: whose cache it is - "Chrome", "npm".
        Cache,
        CrashDumps,
        /// Detail: the project's folder. Since: when it last changed.
        BuildOutput,
        /// Since: when it was downloaded.
        Installer,
        /// Detail: the copy that is kept.
        Duplicate,
        /// Since: when it last changed.
        DiskImage,
        /// Since: when it last changed.
        Unchanged,
        /// In Downloads. Since: when it last changed.
        OldDownload,
        /// Windows.old: the Windows before an upgrade.
        WindowsOld,
        /// $Windows.~BT and the like: an upgrade's own files.
        UpgradeFiles,
        /// Windows Update's downloads, of updates already installed.
        UpdateCache,
        /// Delivery Optimization: updates kept to share with other PCs.
        DeliveryCache,
        /// A dump Windows wrote when it crashed.
        SystemDump,
        /// Detail: the newest version, which is kept.
        OlderVersion,
        /// A Unity editor no project found uses. Detail: its version.
        UnusedEditor,
        /// An older phone backup. Since: when it was made.
        PhoneBackup,
        /// In the Recycle Bin. Detail: where it was. Since: when deleted.
        Recycled,
    };

    struct Suggestion
    {
        SelectedItem Item;
        SuggestionReason Reason{};
        std::wstring Detail;
        std::int64_t Since{};
        /// What to call it, where its path does not say: a file in the
        /// Recycle Bin is kept under another name.
        std::wstring Name;
    };

    /// Where the rules look: this user's folders, and the ones no list
    /// reaches into. Tests point them at a folder of their own.
    struct SuggestionPlaces
    {
        std::wstring Profile;
        std::wstring LocalAppData;
        std::wstring RoamingAppData;
        std::wstring Temp;
        std::wstring Downloads;
        /// The Windows folder, and the drive it is on ("C:\").
        std::wstring Windows;
        std::wstring SystemDrive;
        /// Where Unity Hub puts editors: its own folder, and the one chosen
        /// in its settings.
        std::vector<std::wstring> UnityEditors;

        /// Windows, Program Files and ProgramData: never on a list, nor
        /// searched for projects.
        std::vector<std::wstring> System;

        static SuggestionPlaces ForThisUser();
    };

    /// How long things must have been left alone, as FILETIME spans.
    inline constexpr std::int64_t Day = 864'000'000'000;
    /// A project's build output: three months without a change.
    inline constexpr std::int64_t StaleProject = 90 * Day;
    /// An installer in Downloads: a month old.
    inline constexpr std::int64_t OldInstaller = 30 * Day;
    /// A disk image: six months without a change.
    inline constexpr std::int64_t UnusedImage = 182 * Day;
    /// The Old list: two years without a change.
    inline constexpr std::int64_t LongUnchanged = 730 * Day;
    /// The Downloads list: three months without a change.
    inline constexpr std::int64_t OldDownloadAge = 90 * Day;

    /// Too small to be worth a line.
    inline constexpr std::uint64_t MinCleanup = 1ull << 20;
    /// Files compared for copies: smaller ones free too little.
    inline constexpr std::uint64_t MinDuplicate = 10ull << 20;
    /// Disk images and the Old list.
    inline constexpr std::uint64_t MinLarge = 100ull << 20;

    /// What a list takes from the scan, copied out, so the slow part - the
    /// disk - runs without holding the drive's tree.
    struct SuggestionDraft
    {
        SuggestionKind Kind{};
        std::vector<Suggestion> Found;

        /// Build output whose project is confirmed by a file in its parent:
        /// Marker is a pattern there, e.g. "package.json" or "*.csproj".
        struct Candidate
        {
            Suggestion Found;
            std::wstring Marker;
        };
        std::vector<Candidate> Unconfirmed;

        /// Folders whose files are listed from the disk: Temp's, and
        /// Downloads' for installers.
        bool ListTemp{};
        bool ListDownloads{};
        /// Downloads' files, for the Downloads list.
        bool ListOldDownloads{};
        /// Windows' folders whose files are listed from the disk: its
        /// temporary files and crash dumps.
        std::vector<std::pair<std::wstring, SuggestionReason>> ListWindows;

        /// Unity editors, and the projects whose ProjectVersion.txt says
        /// which they use.
        std::vector<SelectedItem> Editors;
        std::vector<std::wstring> UnityProjects;

        /// The drive's largest files, for copies.
        std::vector<SelectedItem> Large;
    };

    /// The first part, with the tree held: quick, no disk.
    SuggestionDraft DraftSuggestions(SuggestionKind kind, DirTree const& tree, SuggestionPlaces const& places,
                                     std::int64_t now);

    /// Several drives' drafts as one, so a list is drawn up across them
    /// all: copies on two drives, a Unity project on one using an editor on
    /// another.
    SuggestionDraft MergeDrafts(SuggestionKind kind, std::vector<SuggestionDraft> drafts);

    /// What is in one Recycle Bin folder (X:\$Recycle.Bin\<SID>), from
    /// the $I file Windows keeps beside each item.
    std::vector<Suggestion> RecycledIn(std::wstring const& folder);

    /// Told what has been found so far, while copies are still being looked
    /// for; from any thread, one call at a time.
    using SuggestionsFound = std::function<void(std::vector<Suggestion> const&)>;

    /// The rest: the disk. Copies are found by reading them, which can take
    /// a while; cancel stops it. The answer is everything, the most space
    /// first. onFound, when given, hears early of the duplicates list's
    /// items: the disk images, then the likely copies, before they are read
    /// through. The answer has only the copies that proved exact.
    std::vector<Suggestion> FinishSuggestions(SuggestionDraft draft, SuggestionPlaces const& places, std::int64_t now,
                                              std::atomic<bool> const& cancel, SuggestionsFound const& onFound = {});

    /// Both at once, for a tree no one else is changing.
    std::vector<Suggestion> Suggest(SuggestionKind kind, DirTree const& tree, SuggestionPlaces const& places,
                                    std::int64_t now);

    /// Two files hold the same bytes. Not for two names of one file.
    bool SameContent(std::wstring const& a, std::wstring const& b, std::atomic<bool> const& cancel);
}
