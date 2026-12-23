#ifndef ALIA_OS_WIN32_STRINGS_HPP
#define ALIA_OS_WIN32_STRINGS_HPP
#include <windows.h>
#include <string>
#include <string_view>

namespace alia {
    namespace detail {
        inline std::wstring utf8_to_utf16(const char *utf8) {
            if (!utf8 || *utf8 == '\0')
                return L"";
            int size = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
            if (size <= 0)
                return L"";
            std::wstring result(size, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &result[0], size);
            result.pop_back();
            return result;
        }

        inline std::wstring utf8_to_utf16(std::string_view utf8) {
            if (utf8.empty())
                return L"";
            int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
            if (size <= 0)
                return L"";
            std::wstring result(size, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &result[0], size);
            return result;
        }

        inline std::string utf16_to_utf8(const wchar_t *utf16) {
            if (!utf16 || *utf16 == L'\0')
                return "";
            int size = WideCharToMultiByte(CP_UTF8, 0, utf16, -1, nullptr, 0, nullptr, nullptr);
            if (size <= 0)
                return "";
            std::string result(size, '\0');
            WideCharToMultiByte(CP_UTF8, 0, utf16, -1, &result[0], size, nullptr, nullptr);
            result.pop_back();
            return result;
        }
    } // namespace detail
} // namespace alia
#endif
