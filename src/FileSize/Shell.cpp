#include "pch.h"
#include "Shell.h"

#include <appmodel.h>
#include <winrt/Windows.Storage.Streams.h>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "gdi32.lib")

namespace FileSize::Shell
{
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

    bool IsPackaged()
    {
        UINT32 length = 0;
        return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
    }

    std::wstring Version()
    {
        std::wstring path = ExecutablePath();
        DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
        if (size == 0) return {};

        std::vector<BYTE> data(size);
        VS_FIXEDFILEINFO* info{};
        UINT length{};
        if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()) ||
            !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info)
            return {};

        // Three parts, as releases are tagged; the fourth is always 0.
        return std::to_wstring(HIWORD(info->dwFileVersionMS)) + L"." +
               std::to_wstring(LOWORD(info->dwFileVersionMS)) + L"." +
               std::to_wstring(HIWORD(info->dwFileVersionLS));
    }

    void UpdateSpace(Drive& drive)
    {
        ULARGE_INTEGER available{}, total{}, free{};
        if (GetDiskFreeSpaceExW(drive.Root.c_str(), &available, &total, &free))
        {
            drive.Capacity = total.QuadPart;
            drive.Free = free.QuadPart;
        }
    }

    std::vector<Drive> Drives(bool others)
    {
        std::vector<Drive> drives;

        // No "insert a disk" box for an empty card reader or DVD drive.
        UINT oldMode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i)
        {
            if (!(mask & (1u << i))) continue;

            Drive drive;
            drive.Root = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":\\";
            drive.Type = GetDriveTypeW(drive.Root.c_str());

            bool wanted = drive.Type == DRIVE_FIXED ||
                          (others && (drive.Type == DRIVE_REMOVABLE || drive.Type == DRIVE_REMOTE ||
                                      drive.Type == DRIVE_CDROM || drive.Type == DRIVE_RAMDISK));
            if (!wanted) continue;

            DWORD serial = 0;
            if (!GetVolumeInformationW(drive.Root.c_str(), nullptr, 0, &serial, nullptr, nullptr, nullptr, 0))
                continue;   // not ready: no media, or a share that is offline
            drive.Serial = serial;

            SHFILEINFOW info{};
            if (SHGetFileInfoW(drive.Root.c_str(), 0, &info, sizeof(info), SHGFI_DISPLAYNAME) && info.szDisplayName[0])
                drive.Name = info.szDisplayName;
            else
                drive.Name = drive.Root.substr(0, 2);

            UpdateSpace(drive);
            drives.push_back(std::move(drive));
        }

        SetErrorMode(oldMode);
        return drives;
    }

    std::wstring const& TypeName(std::wstring const& extension)
    {
        // Node-based, so a reference to a name outlives later additions.
        static std::unordered_map<std::wstring, std::wstring> names;
        if (auto it = names.find(extension); it != names.end()) return it->second;

        // A made-up name with the extension: SHGFI_USEFILEATTRIBUTES asks
        // the registry about it and never touches the disk.
        SHFILEINFOW info{};
        std::wstring probe = L"x" + extension;
        std::wstring name;
        if (SHGetFileInfoW(probe.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                           SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
            name = info.szTypeName;

        return names.emplace(extension, std::move(name)).first->second;
    }

    std::wstring const& FolderTypeName()
    {
        static std::wstring const name = []
        {
            SHFILEINFOW info{};
            if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &info, sizeof(info),
                               SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
                return std::wstring(info.szTypeName);
            return std::wstring();
        }();
        return name;
    }

    namespace
    {
        winrt::Microsoft::UI::Xaml::Media::ImageSource FromItem(IShellItem* item, int pixels)
        {
            if (!item) return nullptr;
            winrt::com_ptr<IShellItemImageFactory> factory;
            if (FAILED(item->QueryInterface(IID_PPV_ARGS(factory.put())))) return nullptr;

            HBITMAP bitmap{};
            if (FAILED(factory->GetImage({ pixels, pixels }, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap)) || !bitmap)
                return nullptr;

            BITMAP info{};
            GetObjectW(bitmap, sizeof(info), &info);
            int width = info.bmWidth, height = info.bmHeight;

            BITMAPINFO header{};
            header.bmiHeader.biSize = sizeof(header.bmiHeader);
            header.bmiHeader.biWidth = width;
            header.bmiHeader.biHeight = -height;   // top-down, as XAML wants it
            header.bmiHeader.biPlanes = 1;
            header.bmiHeader.biBitCount = 32;
            header.bmiHeader.biCompression = BI_RGB;

            winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap image(width, height);
            auto pixelsOut = image.PixelBuffer();
            HDC dc = GetDC(nullptr);
            // Premultiplied BGRA both sides: the shell's icons and XAML's bitmaps.
            int lines = GetDIBits(dc, bitmap, 0, static_cast<UINT>(height), pixelsOut.data(), &header, DIB_RGB_COLORS);
            ReleaseDC(nullptr, dc);
            DeleteObject(bitmap);
            if (lines != height) return nullptr;

            image.Invalidate();
            return image;
        }
    }

    winrt::Microsoft::UI::Xaml::Media::ImageSource Picture(std::wstring const& path, int pixels)
    {
        winrt::com_ptr<IShellItem> item;
        if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put())))) return nullptr;
        return FromItem(item.get(), pixels);
    }

    winrt::Microsoft::UI::Xaml::Media::ImageSource ComputerPicture(int pixels)
    {
        winrt::com_ptr<IShellItem> item;
        if (FAILED(SHGetKnownFolderItem(FOLDERID_ComputerFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(item.put()))))
            return nullptr;
        return FromItem(item.get(), pixels);
    }

    std::wstring ComputerName()
    {
        wchar_t name[256]{};
        DWORD size = 256;
        if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, name, &size)) return name;
        size = 256;
        if (GetComputerNameW(name, &size)) return name;
        return {};
    }
}
