#pragma once

#include <cstdint>
#include <string>

/// Numbers and dates as the user's Windows writes them.
namespace FileSize::Format
{
    /// "1.23 GB", exactly as Explorer shows sizes, in the user's language.
    std::wstring Bytes(std::uint64_t bytes);

    /// "12,345" with the user's digit grouping.
    std::wstring Count(std::uint64_t count);

    /// "12.5%" for 12.5: one decimal, the user's decimal mark.
    std::wstring Percent(double percent);

    /// A FILETIME as the short date.
    std::wstring Date(std::int64_t fileTime);

    /// A FILETIME as the short date and time.
    std::wstring DateTime(std::int64_t fileTime);

    /// For when a scan finished: "today at 14:03", or the date and time.
    std::wstring When(std::int64_t fileTime);
}
