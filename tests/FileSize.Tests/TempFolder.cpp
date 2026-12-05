#include "TempFolder.h"

#include <filesystem>
#include <stdexcept>
#include <vector>

TempFolder::TempFolder()
{
    wchar_t temp[MAX_PATH + 1]{};
    GetTempPathW(MAX_PATH + 1, temp);

    static int counter = 0;
    Path = std::wstring(temp) + L"FileSizeTests-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
           std::to_wstring(++counter);
    std::filesystem::remove_all(Path);
    std::filesystem::create_directories(Path);

    // GetTempPath can give a short 8.3 name; the scanner reports long ones.
    wchar_t full[1024]{};
    if (GetLongPathNameW(Path.c_str(), full, 1024) > 0) Path = full;
}

TempFolder::~TempFolder()
{
    std::error_code ignored;
    std::filesystem::remove_all(Path, ignored);
}

std::wstring TempFolder::operator/(std::wstring const& relative) const
{
    return Path + L"\\" + relative;
}

void TempFolder::MakeFolder(std::wstring const& relative) const
{
    std::filesystem::create_directories(*this / relative);
}

void TempFolder::WriteFile(std::wstring const& relative, std::uint64_t bytes) const
{
    HANDLE file = CreateFileW((*this / relative).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("cannot create test file");

    std::vector<char> data(static_cast<size_t>(bytes), 'x');
    DWORD written = 0;
    if (bytes) ::WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(file);
}
