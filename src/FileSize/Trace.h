#pragma once

#include "CommandLine.h"

/// Timings for finding out what is slow, written to
/// %LOCALAPPDATA%\FileSize\trace.txt - only when started with --trace.
namespace FileSize::Trace
{
    inline bool Enabled()
    {
        static bool const enabled = CommandLine::Has(L"--trace");
        return enabled;
    }

    inline void Log(std::wstring const& message)
    {
        if (!Enabled()) return;

        static std::mutex lock;
        static std::wstring const path = []
        {
            PWSTR folder = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder))) result = folder;
            CoTaskMemFree(folder);
            result += L"\\FileSize";
            CreateDirectoryW(result.c_str(), nullptr);
            result += L"\\trace.txt";
            DeleteFileW(result.c_str());
            return result;
        }();

        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t stamp[32]{};
        swprintf_s(stamp, L"%02d:%02d:%02d.%03d  ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);

        std::wstring line = stamp + message + L"\r\n";
        int bytes = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
        std::string utf8(bytes, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), utf8.data(), bytes, nullptr, nullptr);

        std::scoped_lock guard{ lock };
        HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        CloseHandle(file);
    }

    /// Milliseconds on a monotonic clock.
    inline double NowMs()
    {
        static LARGE_INTEGER const frequency = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
        LARGE_INTEGER counter;
        QueryPerformanceCounter(&counter);
        return static_cast<double>(counter.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
    }
}
