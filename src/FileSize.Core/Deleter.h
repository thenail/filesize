#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/// Deleting through Windows' own file operation: its progress, its error
/// boxes and its "needs administrator" prompt, and the Recycle Bin. And,
/// for good, a quicker way first (DeleteForGood).
namespace FileSize::Core
{
    enum class DeleteMode
    {
        /// To the Recycle Bin; Windows asks before deleting for good what
        /// is too big for it.
        Recycle,
        Permanent,
    };

    struct DeleteResult
    {
        /// The paths that are still there afterwards: refused, in use, or
        /// cancelled by the user in Windows' own dialogs.
        std::vector<std::wstring> Remaining;
        /// The user cancelled part of it in one of Windows' dialogs.
        bool Aborted{};
        /// Files removed, counted by DeleteForGood only.
        std::uint64_t Deleted{};
    };

    /// Blocks until done, so it belongs on a thread of its own; it sets up
    /// the single-threaded apartment Windows' file operation needs.
    /// The deletes are confirmed already: Windows does not ask again. Quiet
    /// shows nothing at all - no progress, no errors - for tests.
    DeleteResult DeleteItems(std::vector<std::wstring> const& paths, DeleteMode mode, HWND owner, bool quiet = false);

    /// How many files have gone so far.
    using DeleteProgress = std::function<void(std::uint64_t files)>;

    /// Deletes for good the way a build tool clears its output: one walk of
    /// each folder, files removed as they are found, on a few threads at
    /// once, with no counting first and nothing shown. Many times quicker
    /// than Windows' own for a folder of many small files.
    ///
    /// A junction or symbolic link inside is removed itself, never what it
    /// points to. A file that is briefly busy is tried again; one that stays
    /// busy, or is refused, is left - and so is every folder above it, in
    /// Remaining, for DeleteItems to try with Windows' own prompts.
    ///
    /// Blocks until done. progress, when given, hears every tenth of a
    /// second, from the calling thread.
    DeleteResult DeleteForGood(std::vector<std::wstring> const& paths, DeleteProgress const& progress = {});
}
