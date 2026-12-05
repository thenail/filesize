#pragma once

#include <string>

/// Small questions for Windows about this app and the drives.
namespace FileSize::Shell
{
    /// This executable's full path.
    std::wstring ExecutablePath();

    /// True when running from an MSIX package - the Microsoft Store build -
    /// rather than from the installer's or the zip's plain folder.
    bool IsPackaged();

    /// This executable's version, as "1.0.0", from its own VERSIONINFO - the
    /// one place the number is kept. Empty if it cannot be read.
    std::wstring Version();

    struct Drive
    {
        /// "C:\"
        std::wstring Root;
        /// As Explorer names it: "Local Disk (C:)", "Photos (D:)".
        std::wstring Name;
        /// GetDriveType's answer: DRIVE_FIXED, DRIVE_REMOVABLE, ...
        unsigned Type{};
        std::uint32_t Serial{};
        std::uint64_t Capacity{};
        std::uint64_t Free{};
    };

    /// The drives that are ready: fixed ones always, the others too when
    /// asked for. In letter order.
    std::vector<Drive> Drives(bool others);

    /// Capacity and free space now, for a drive that is already listed.
    void UpdateSpace(Drive& drive);

    /// What Explorer calls a file of this type: "Text Document" for ".txt".
    /// Asked of the registry, not the disk; remembered per extension, so the
    /// reference stays good. UI thread only.
    std::wstring const& TypeName(std::wstring const& extension);

    /// What Explorer calls a folder: "File folder".
    std::wstring const& FolderTypeName();

    /// Explorer's own picture for a drive or a folder, as a bitmap XAML can
    /// show: the coloured drive icons of This PC. Null if there is none.
    winrt::Microsoft::UI::Xaml::Media::ImageSource Picture(std::wstring const& path, int pixels);

    /// The same for This PC itself.
    winrt::Microsoft::UI::Xaml::Media::ImageSource ComputerPicture(int pixels);

    /// The PC's name, as Settings shows it.
    std::wstring ComputerName();
}
