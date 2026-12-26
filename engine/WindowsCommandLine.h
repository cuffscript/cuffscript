#pragma once

// The command line of a Windows program, divided into its arguments. argv is in the ANSI code page, which cannot hold
// every file name, so cuffc, cuffsh and cufffmt read the wide one. shell32.dll has a function for it
// (CommandLineToArgvW), and loading that library takes longer than everything else such a program does to start.

#ifdef _WIN32

#include "common/Attributes.h" // <windows.h>
#include <climits>
#include <cstddef>
#include <string>
#include <vector>

namespace cuff
{

    inline std::string utf8OfWide(const std::wstring &w)
    {
        if (w.empty() || w.size() > static_cast<size_t>(INT_MAX))
            return std::string();
        const int len = static_cast<int>(w.size());
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), len, nullptr, 0, nullptr, nullptr);
        if (n <= 0)
            return std::string();
        std::string out(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), len, &out[0], n, nullptr, nullptr);
        return out;
    }

    // What CommandLineToArgvW gives for a line that is not empty. The program's name is written its own way: up to the
    // next quote if it begins with one, else up to a blank. In the arguments, blanks inside quotes belong to the argument,
    // a backslash is one unless a quote follows its run, half of such a run is dropped, and a quote after an odd number of
    // them is a character. Three quotes in a row are one character too.
    inline std::vector<std::wstring> splitCommandLine(const wchar_t *s)
    {
        const auto blank = [](wchar_t c) { return c == L' ' || c == L'\t'; };
        std::vector<std::wstring> out(1);
        if (*s == L'"')
        {
            for (++s; *s && *s != L'"'; ++s)
                out[0] += *s;
            if (*s)
                ++s;
        }
        else
            for (; *s && !blank(*s); ++s)
                out[0] += *s;
        for (;;)
        {
            while (blank(*s))
                ++s;
            if (!*s)
                return out;
            std::wstring arg;
            size_t slashes = 0;
            int quotes = 0; // above 0 inside quotes
            while (*s && (quotes != 0 || !blank(*s)))
            {
                if (*s != L'"')
                {
                    slashes = *s == L'\\' ? slashes + 1 : 0;
                    arg += *s++;
                    continue;
                }
                arg.resize(arg.size() - (slashes + 1) / 2);
                if (slashes % 2 != 0)
                    arg += L'"';
                else
                    ++quotes;
                slashes = 0;
                for (++s; *s == L'"'; ++s)
                    if (++quotes == 3)
                    {
                        arg += L'"';
                        quotes = 0;
                    }
                if (quotes == 2)
                    quotes = 0;
            }
            out.push_back(std::move(arg));
        }
    }

    // The program's name and its arguments.
    inline std::vector<std::wstring> wideCommandLine() { return splitCommandLine(GetCommandLineW()); }

}

#endif
