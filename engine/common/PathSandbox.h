#pragma once

#include "Attributes.h"
#include <filesystem>
#include <string>
#include <system_error>

namespace cuff
{
    // UTF-8 text as a path, and a path as UTF-8 text, the same under C++17 and C++20. C++20 deprecates u8path, and its
    // u8string() is a std::u8string; the engine keeps its text in std::string, so a host can build it as either. On
    // Windows the system converts them, and what is not UTF-8 (or, the other way, a name that is not UTF-16) becomes
    // U+FFFD: the standard library throws for it, and any bytes can come from a script.
    inline std::filesystem::path pathOfUtf8(const std::string &text)
    {
#if defined(_WIN32)
        std::wstring wide(text.size(), L'\0'); // never more units than bytes
        const int n = text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &wide[0], static_cast<int>(wide.size()));
        wide.resize(static_cast<size_t>(n));
        return std::filesystem::path(std::move(wide));
#elif defined(__cpp_lib_char8_t)
        return std::filesystem::path(std::u8string(text.begin(), text.end()));
#else
        return std::filesystem::u8path(text);
#endif
    }

    inline std::string utf8OfPath(const std::filesystem::path &path)
    {
#if defined(_WIN32)
        const std::wstring &wide = path.native();
        std::string text(wide.size() * 3, '\0'); // at most three bytes for each unit
        const int n = wide.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &text[0], static_cast<int>(text.size()), nullptr, nullptr);
        text.resize(static_cast<size_t>(n));
        return text;
#elif defined(__cpp_lib_char8_t)
        const std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
#else
        return path.u8string();
#endif
    }

    // A path that the host hands the engine as a string: the script's folder (`scriptDir`) and Engine::Options::rootDir.
    // It is UTF-8, as every other string of the engine is. On Windows, a string that is not UTF-8 is read in the ANSI
    // code page instead, as every such path was before 6.2.0, so a host that still passes one keeps working.
    inline std::filesystem::path hostPath(const std::string &text)
    {
#if defined(_WIN32)
        // Strict UTF-8: no overlong forms, no surrogates, nothing above U+10FFFF.
        const auto *s = reinterpret_cast<const unsigned char *>(text.data());
        const size_t n = text.size();
        bool utf8 = true;
        for (size_t i = 0; i < n && utf8;)
        {
            const unsigned char c = s[i];
            size_t len = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
            if (len == 0 || i + len > n)
            {
                utf8 = false;
                break;
            }
            for (size_t k = 1; k < len; ++k)
                if ((s[i + k] & 0xC0) != 0x80)
                    utf8 = false;
            if (utf8 && len == 3 && ((c == 0xE0 && s[i + 1] < 0xA0) || (c == 0xED && s[i + 1] > 0x9F)))
                utf8 = false;
            if (utf8 && len == 4 && ((c == 0xF0 && s[i + 1] < 0x90) || (c == 0xF4 && s[i + 1] > 0x8F)))
                utf8 = false;
            i += len;
        }
        return utf8 ? pathOfUtf8(text) : std::filesystem::path(text);
#else
        return std::filesystem::path(text);
#endif
    }

    // Where a path leads once every link on the way is followed: the path to compare with an allowed folder, and the one
    // to open afterwards. What does not exist yet is added as it is written.
    struct RealPath
    {
        std::filesystem::path path;
        std::filesystem::path named; // the absolute path as it was given, before any link was followed
        bool valid = true;     // false for what is not a path to a file or a folder: a device (NUL, COM1)
        bool dangling = false; // it leads through a link whose target does not exist: writing there could create the target
    };

#if defined(_WIN32)
    namespace detail
    {
        // A path without the \\?\ in front, which a host may hand over and the system always gives back.
        inline std::wstring withoutPrefix(const std::wstring &path)
        {
            if (path.compare(0, 8, L"\\\\?\\UNC\\") == 0)
                return L"\\\\" + path.substr(8);
            if (path.compare(0, 4, L"\\\\?\\") == 0 && path.size() > 5 && path[5] == L':')
                return path.substr(4);
            return path;
        }

        inline std::wstring withPrefix(const std::wstring &path)
        {
            return path.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + path.substr(2) : L"\\\\?\\" + path;
        }

        // True when a folder on the way, or the end, is a link of any kind.
        inline bool hasLink(const std::wstring &path, size_t rootLength)
        {
            for (size_t end = path.find(L'\\', rootLength);; end = path.find(L'\\', end + 1))
            {
                const DWORD attributes = GetFileAttributesW(withPrefix(path.substr(0, end)).c_str());
                if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                    return true;
                if (end == std::wstring::npos)
                    return false;
            }
        }
    }

    // The system is asked, not std::filesystem: GCC's library for Windows follows symbolic links and takes a junction,
    // the other kind of link to a folder, for a plain folder. The system's answer also has the names as they are on the
    // disk, so that a folder is the same one in capitals, by its short name (PROGRA~1) or through another drive letter.
    inline RealPath realPath(const std::filesystem::path &path)
    {
        RealPath out;
        out.path = path;
        const std::wstring given = detail::withoutPrefix(path.wstring());
        std::wstring full(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = GetFullPathNameW(given.c_str(), static_cast<DWORD>(full.size()), &full[0], nullptr);
            if (n == 0)
            {
                out.valid = false;
                return out;
            }
            const bool fits = n < full.size();
            full.resize(n);
            if (fits)
                break;
        }
        // What is left of the form \\.\ or \\?\ is a device: GetFullPathNameW turns NUL and COM1 into one.
        if (full.compare(0, 4, L"\\\\.\\") == 0 || full.compare(0, 4, L"\\\\?\\") == 0)
        {
            out.valid = false;
            return out;
        }
        const size_t rootLength = std::filesystem::path(full).root_path().wstring().size();
        while (full.size() > rootLength && full.back() == L'\\')
            full.pop_back();
        out.path = out.named = full;

        // The longest part that exists, and the rest after it.
        std::wstring head = full, rest;
        for (;;)
        {
            const HANDLE h = CreateFileW(detail::withPrefix(head).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                std::wstring real(MAX_PATH, L'\0');
                DWORD n = GetFinalPathNameByHandleW(h, &real[0], static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
                if (n >= real.size())
                {
                    real.resize(n);
                    n = GetFinalPathNameByHandleW(h, &real[0], static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
                }
                CloseHandle(h);
                if (n != 0 && n < real.size())
                {
                    real.resize(n);
                    head = detail::withoutPrefix(real);
                }
                else if (detail::hasLink(head, rootLength))
                {
                    out.valid = false; // a file system that does not say where the link leads
                    return out;
                }
                break;
            }
            const DWORD attributes = GetFileAttributesW(detail::withPrefix(head).c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                out.dangling = true;
                return out;
            }
            const size_t cut = head.find_last_of(L'\\');
            if (head.size() <= rootLength || cut == std::wstring::npos || cut + 1 < rootLength)
                break;
            rest.insert(0, head.substr(cut));
            head.resize(cut + 1 == rootLength ? rootLength : cut);
        }
        if (!rest.empty() && !head.empty() && head.back() == L'\\')
            head.pop_back();
        out.path = head + rest;
        return out;
    }
#else
    inline RealPath realPath(const std::filesystem::path &path)
    {
        namespace fs = std::filesystem;
        RealPath out;
        std::error_code ec;
        // Absolute first: a relative path of which nothing exists would be left relative.
        fs::path full = fs::absolute(path, ec);
        if (ec)
            full = path;
        out.named = full;
        ec.clear();
        out.path = fs::weakly_canonical(full, ec);
        if (ec)
            out.path = full.lexically_normal(); // a folder that may not be looked into, for instance
        // Followed a second time. Where a folder on the way is not there or may not be looked into, what comes after it,
        // ".." and all, was worked out as text: "none/../link/file" has become "link/file", and the link is one that
        // nobody has followed yet. What is left has no "..", so there is nothing more to find after that.
        ec.clear();
        const fs::path again = fs::weakly_canonical(out.path, ec);
        const bool followed = !ec;
        if (followed)
            out.path = again;
        // Every link that leads somewhere has been followed, so one that is still there leads nowhere yet. It can only be
        // in the part that does not exist; in a path that could not be followed, anywhere.
        for (fs::path on = out.path; on.has_relative_path(); on = on.parent_path())
        {
            const fs::file_type type = fs::symlink_status(on, ec).type();
            if (type == fs::file_type::symlink)
            {
                out.dangling = true;
                break;
            }
            if (followed && type != fs::file_type::not_found && type != fs::file_type::none && type != fs::file_type::unknown)
                break;
        }
        return out;
    }
#endif

    // Component-wise containment check, not a string prefix test.
    inline bool isInsideRoot(const std::filesystem::path &path, const std::filesystem::path &root)
    {
        auto r = root.begin();
        auto p = path.begin();
        for (; r != root.end(); ++r, ++p)
        {
            if (r->empty())
                break;
            if (p == path.end() || *r != *p)
                return false;
        }
        return true;
    }
}
