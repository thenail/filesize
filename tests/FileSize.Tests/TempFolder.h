#pragma once

#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <string>

/// A fresh folder under %TEMP% for one test, removed again afterwards.
struct TempFolder
{
    TempFolder();
    ~TempFolder();

    TempFolder(TempFolder const&) = delete;
    TempFolder& operator=(TempFolder const&) = delete;

    std::wstring Path;

    /// Full path of something inside it.
    std::wstring operator/(std::wstring const& relative) const;

    void MakeFolder(std::wstring const& relative) const;
    void WriteFile(std::wstring const& relative, std::uint64_t bytes) const;
};
