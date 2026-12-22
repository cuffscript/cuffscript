#if defined(_MSC_VER) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS // getenv, strerror and _wfopen are used as the standard defines them
#endif
#include "Verify.h"
#include "../engine/common/ErrorFormat.h"
#include "../engine/common/PathSandbox.h"
#include "../engine/Version.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <atomic>
#include <climits>
#include <cwchar>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h> // after the engine, which includes <windows.h> its own way (engine/common/Attributes.h)
#ifdef _MSC_VER
#pragma comment(lib, "shell32")
#endif
#else
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;

namespace
{
    enum Exit
    {
        kOk = 0,
        kWouldChange = 1,
        kFailed = 2,
    };

    struct Input
    {
        fs::path path;
        std::string name; // as shown in messages
        bool standardInput = false;
    };

    void say(const std::string &text)
    {
        std::fwrite(text.data(), 1, text.size(), stderr);
    }

    void usage(FILE *out)
    {
        std::fputs("Usage: cufffmt [options] [path ...]\n"
                   "Formats CuffScript source in the house style.\n"
                   "\n"
                   "  path               a .cuff file, or a directory to search for .cuff files\n"
                   "  (no path, or -)    read standard input\n"
                   "  -i, --in-place     rewrite the files that change, instead of printing the result\n"
                   "  --check            change nothing; list the files that are not formatted\n"
                   "  -h, --help         show this help and exit\n"
                   "  --version          show the version and exit\n"
                   "\n"
                   "Without -i or --check, the formatted text of one file is written to standard output.\n"
                   "A file that does not parse is reported and left as it is.\n"
                   "Exit status: 0 done, 1 --check found files to format, 2 an error.\n",
                   out);
    }

#ifdef _WIN32
    std::atomic<UINT> g_savedCodePage{0};

    BOOL WINAPI restoreCodePage(DWORD)
    {
        const UINT cp = g_savedCodePage.exchange(0);
        if (cp != 0)
            SetConsoleOutputCP(cp);
        return 0;
    }

    bool isConsole(DWORD which)
    {
        const HANDLE h = GetStdHandle(which);
        DWORD mode = 0;
        return h != INVALID_HANDLE_VALUE && h != nullptr && GetConsoleMode(h, &mode) != 0;
    }

    std::string narrow(const wchar_t *w)
    {
        const size_t len = wcslen(w);
        if (len == 0 || len > static_cast<size_t>(INT_MAX))
            return std::string();
        const int n = WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(len), nullptr, 0, nullptr, nullptr);
        if (n <= 0)
            return std::string();
        std::string out(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(len), &out[0], n, nullptr, nullptr);
        return out;
    }

    FILE *openFile(const fs::path &p, bool write) { return _wfopen(p.c_str(), write ? L"wb" : L"rb"); }
#else
    FILE *openFile(const fs::path &p, bool write) { return std::fopen(p.c_str(), write ? "wb" : "rb"); }
#endif

    // The command line: the arguments and the paths they name. On Windows argv is in the ANSI code page, which cannot
    // hold every file name, so the wide command line is read instead.
    std::vector<std::pair<std::string, fs::path>> arguments(int argc, char **argv)
    {
        std::vector<std::pair<std::string, fs::path>> out;
#ifdef _WIN32
        int wargc = 0;
        LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        if (wargv)
        {
            for (int i = 1; i < wargc; ++i)
                out.emplace_back(narrow(wargv[i]), fs::path(wargv[i]));
            LocalFree(wargv);
            return out;
        }
#endif
        for (int i = 1; i < argc; ++i)
            out.emplace_back(argv[i], fs::path(argv[i]));
        return out;
    }

    bool readAll(FILE *f, std::string &out)
    {
        const size_t cap = cuff::limits::kMaxSourceBytes + 1;
        char buf[1 << 16];
        out.clear();
        while (out.size() < cap)
        {
            const size_t n = std::fread(buf, 1, std::min(sizeof buf, cap - out.size()), f);
            out.append(buf, n);
            if (n == 0)
                break;
        }
        return !std::ferror(f);
    }

    bool writeAll(FILE *f, const std::string &data)
    {
        return std::fwrite(data.data(), 1, data.size(), f) == data.size() && std::fflush(f) == 0;
    }

    // Replaces a file's contents through a new file beside it, so the file is either the old text or the new one.
    // A link is followed to the file it names.
    bool replaceFile(const fs::path &target, const std::string &data, std::string &error)
    {
        std::error_code ec;
        fs::path real = fs::canonical(target, ec);
        if (ec)
            real = target;
        fs::path temp = real;
        temp += ".cufffmt.tmp";
        if (fs::exists(temp, ec))
        {
            error = "a file named " + cuff::utf8OfPath(temp.filename()) + " is in the way";
            return false;
        }
        FILE *f = openFile(temp, true);
        if (!f)
        {
            error = std::string("cannot create a file beside it: ") + std::strerror(errno);
            return false;
        }
        const bool written = writeAll(f, data);
        const bool closed = std::fclose(f) == 0;
        if (!written || !closed)
        {
            fs::remove(temp, ec);
            error = "cannot write the new text";
            return false;
        }
#ifdef _WIN32
        if (!ReplaceFileW(real.c_str(), temp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) &&
            !MoveFileExW(temp.c_str(), real.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            fs::remove(temp, ec);
            error = "cannot replace the file (Windows error " + std::to_string(GetLastError()) + ")";
            return false;
        }
#else
        struct stat st;
        if (::stat(real.c_str(), &st) == 0)
            ::chmod(temp.c_str(), st.st_mode & 07777);
        if (std::rename(temp.c_str(), real.c_str()) != 0)
        {
            error = std::string("cannot replace the file: ") + std::strerror(errno);
            fs::remove(temp, ec);
            return false;
        }
#endif
        return true;
    }

    // The files a path names: itself, or the .cuff files under a directory, in a fixed order.
    bool expand(const std::string &name, const fs::path &path, std::vector<Input> &out)
    {
        std::error_code ec;
        if (!fs::is_directory(path, ec))
        {
            out.push_back({path, name, false});
            return true;
        }
        std::vector<fs::path> found;
        fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".cuff" && it->is_regular_file(ec))
                found.push_back(it->path());
        if (ec)
        {
            say("cufffmt: " + name + ": " + ec.message() + "\n");
            return false;
        }
        std::sort(found.begin(), found.end());
        for (const fs::path &p : found)
            out.push_back({p, cuff::utf8OfPath(p), false});
        return true;
    }

    enum class Mode
    {
        Print,
        InPlace,
        Check,
    };

    // Formats one input. Returns kOk, kWouldChange (--check only) or kFailed.
    int run(const Input &in, Mode mode)
    {
        std::string text;
        if (in.standardInput)
        {
            if (!readAll(stdin, text))
            {
                say("cufffmt: cannot read standard input\n");
                return kFailed;
            }
        }
        else
        {
            FILE *f = openFile(in.path, false);
            if (!f)
            {
                say("cufffmt: " + in.name + ": " + std::strerror(errno) + "\n");
                return kFailed;
            }
            const bool ok = readAll(f, text);
            std::fclose(f);
            if (!ok)
            {
                say("cufffmt: " + in.name + ": cannot read the file\n");
                return kFailed;
            }
        }

        std::string out;
        try
        {
            out = cuff::fmt::formatChecked(text);
        }
        catch (const cuff::CuffError &e)
        {
            say(in.name + ": not formatted, it does not parse\n" + cuff::renderErrorWithSnippet(e, text) + "\n");
            return kFailed;
        }
        catch (const cuff::fmt::Unsafe &e)
        {
            say(in.name + ": not formatted: " + e.what() + "\n");
            return kFailed;
        }
        catch (const std::exception &e)
        {
            say(in.name + ": not formatted: " + e.what() + "\n");
            return kFailed;
        }

        switch (mode)
        {
        case Mode::Check:
            if (out == text)
                return kOk;
            std::fwrite((in.name + "\n").data(), 1, in.name.size() + 1, stdout);
            return kWouldChange;
        case Mode::InPlace:
        {
            if (out == text)
                return kOk;
            std::string error;
            if (!replaceFile(in.path, out, error))
            {
                say("cufffmt: " + in.name + ": " + error + "\n");
                return kFailed;
            }
            return kOk;
        }
        case Mode::Print:
            if (!writeAll(stdout, out))
            {
                say("cufffmt: cannot write to standard output\n");
                return kFailed;
            }
            return kOk;
        }
        return kOk;
    }
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    const UINT cp = GetConsoleOutputCP();
    if ((isConsole(STD_OUTPUT_HANDLE) || isConsole(STD_ERROR_HANDLE)) && cp != 0 && cp != CP_UTF8 && SetConsoleOutputCP(CP_UTF8))
    {
        g_savedCodePage = cp;
        SetConsoleCtrlHandler(restoreCodePage, 1);
        std::atexit([] { restoreCodePage(0); });
    }
#endif

    Mode mode = Mode::Print;
    std::vector<Input> inputs;
    bool options = true;
    bool failed = false;
    for (const auto &[arg, path] : arguments(argc, argv))
    {
        if (options && arg == "--")
            options = false;
        else if (options && (arg == "-h" || arg == "--help"))
        {
            usage(stdout);
            return kOk;
        }
        else if (options && arg == "--version")
        {
            std::printf("cufffmt %s\n", cuff::kVersion);
            return kOk;
        }
        else if (options && (arg == "-i" || arg == "--in-place"))
        {
            if (mode == Mode::Check)
            {
                say("cufffmt: -i and --check cannot be used together\n");
                return kFailed;
            }
            mode = Mode::InPlace;
        }
        else if (options && arg == "--check")
        {
            if (mode == Mode::InPlace)
            {
                say("cufffmt: -i and --check cannot be used together\n");
                return kFailed;
            }
            mode = Mode::Check;
        }
        else if (arg == "-")
            inputs.push_back({fs::path(), "<stdin>", true});
        else if (options && arg.size() > 1 && arg[0] == '-')
        {
            say("cufffmt: unknown option " + arg + "\n");
            usage(stderr);
            return kFailed;
        }
        else if (!expand(arg, path, inputs))
            failed = true;
    }
    if (inputs.empty() && !failed)
        inputs.push_back({fs::path(), "<stdin>", true});
    if (mode == Mode::Print && inputs.size() > 1)
    {
        say("cufffmt: " + std::to_string(inputs.size()) +
            " files to print; name one, or use -i to rewrite them or --check to list those that would change\n");
        return kFailed;
    }

    int status = failed ? kFailed : kOk;
    for (const Input &in : inputs)
    {
        if (in.standardInput && mode == Mode::InPlace)
        {
            say("cufffmt: standard input cannot be rewritten in place\n");
            status = kFailed;
            continue;
        }
        status = std::max(status, run(in, mode));
    }
    return status;
}
