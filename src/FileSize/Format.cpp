#include "pch.h"
#include "Format.h"
#include "Strings.h"

namespace FileSize::Format
{
    std::wstring Bytes(std::uint64_t bytes)
    {
        wchar_t buffer[64]{};
        if (SUCCEEDED(StrFormatByteSizeEx(bytes, SFBS_FLAGS_ROUND_TO_NEAREST_DISPLAYED_DIGIT, buffer, 64)))
            return buffer;
        return std::to_wstring(bytes);
    }

    namespace
    {
        /// The user's number format, read once: a table formats thousands.
        struct NumberStyle
        {
            wchar_t Decimal[8]{};
            wchar_t Thousand[8]{};
            NUMBERFMTW Format{};

            NumberStyle()
            {
                wchar_t grouping[16]{};
                GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, Decimal, 8);
                GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_STHOUSAND, Thousand, 8);
                GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SGROUPING, grouping, 16);

                DWORD leadingZero = 1, negative = 1;
                GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_ILZERO | LOCALE_RETURN_NUMBER,
                                reinterpret_cast<LPWSTR>(&leadingZero), sizeof(DWORD) / sizeof(wchar_t));
                GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_INEGNUMBER | LOCALE_RETURN_NUMBER,
                                reinterpret_cast<LPWSTR>(&negative), sizeof(DWORD) / sizeof(wchar_t));

                Format.LeadingZero = leadingZero;
                // The locale says "3;0" for groups of three, "3;2;0" for India's
                // 12,34,567; NUMBERFMT wants 3 and 32.
                Format.Grouping = (grouping[0] >= L'0' && grouping[0] <= L'9') ? grouping[0] - L'0' : 3;
                if (grouping[0] == L'3' && grouping[2] == L'2') Format.Grouping = 32;
                Format.lpDecimalSep = Decimal;
                Format.lpThousandSep = Thousand;
                Format.NegativeOrder = negative;
            }
        };

        std::wstring Number(std::wstring const& digits, unsigned decimals)
        {
            static NumberStyle const style;
            NUMBERFMTW format = style.Format;
            format.NumDigits = decimals;

            wchar_t buffer[64]{};
            if (GetNumberFormatEx(LOCALE_NAME_USER_DEFAULT, 0, digits.c_str(), &format, buffer, 64) > 0)
                return buffer;
            return digits;
        }

        bool ToLocal(std::int64_t fileTime, SYSTEMTIME& local)
        {
            if (fileTime <= 0) return false;
            auto bits = static_cast<std::uint64_t>(fileTime);
            FILETIME utc{ static_cast<DWORD>(bits), static_cast<DWORD>(bits >> 32) };
            SYSTEMTIME system{};
            return FileTimeToSystemTime(&utc, &system) && SystemTimeToTzSpecificLocalTime(nullptr, &system, &local);
        }

        std::wstring Date(SYSTEMTIME const& time)
        {
            wchar_t buffer[96]{};
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &time, nullptr, buffer, 96, nullptr);
            return buffer;
        }

        std::wstring Time(SYSTEMTIME const& time)
        {
            wchar_t buffer[96]{};
            GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, buffer, 96);
            return buffer;
        }
    }

    std::wstring Count(std::uint64_t count)
    {
        return Number(std::to_wstring(count), 0);
    }

    std::wstring Percent(double percent)
    {
        wchar_t digits[32]{};
        swprintf_s(digits, L"%.1f", percent);
        return Strings::Format(L"Percent", { Number(digits, 1) });
    }

    std::wstring Date(std::int64_t fileTime)
    {
        SYSTEMTIME local{};
        if (!ToLocal(fileTime, local)) return {};
        return Date(local);
    }

    std::wstring DateTime(std::int64_t fileTime)
    {
        SYSTEMTIME local{};
        if (!ToLocal(fileTime, local)) return {};
        return Date(local) + L" " + Time(local);
    }

    std::wstring When(std::int64_t fileTime)
    {
        SYSTEMTIME local{}, now{};
        if (!ToLocal(fileTime, local)) return {};
        GetLocalTime(&now);

        if (local.wYear == now.wYear && local.wMonth == now.wMonth && local.wDay == now.wDay)
            return Strings::Format(L"TodayAt", { Time(local) });
        return Date(local) + L" " + Time(local);
    }
}
