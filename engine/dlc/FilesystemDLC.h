#pragma once

#include "DLCCommon.h"

#include "../common/PathSandbox.h"
#include <filesystem>
#include <algorithm>
#include <fstream>

namespace cuff
{

// A relative path is confined to the host-configured sandbox root; an absolute one, to the folders and files that the host
// allows besides it. Sandbox violations throw; ordinary filesystem failures return the function's normal failure value.

    // A folder (with everything in it) or a file outside the root that the host lets a script reach.
    struct FilesystemGrant
    {
        std::filesystem::path real;
        std::filesystem::path rootName; // the drive or the server it was given with, before links were followed
        bool write = false;
    };

    struct FilesystemDLCOptions
    {
        bool enabled = true;
        std::filesystem::path root;
        std::vector<FilesystemGrant> grants;
    };

    enum class FileAccess
    {
        Read,
        Write // creating, changing, moving and deleting
    };

    [[noreturn]] inline void throwFilesystemDisabled(const char *fn, const SourceLocation &loc)
    {
        throw ModuleError(ErrorCode::DLCFeatureUnavailable,
                          std::string("DLC:filesystem's ") + fn + "() is disabled for this run (filesystem access was turned off by the host)",
                          loc, "the host embedding this engine controls this — see Engine::Options::filesystemEnabled");
    }

    [[noreturn]] CUFF_COLD inline void throwFilesystemAccessDenied(const char *fn, const std::string &rawPath, bool readOnly, const SourceLocation &loc)
    {
        throw ModuleError(ErrorCode::FilesystemAccessDenied,
                          std::string("DLC:filesystem's ") + fn + "(" + utf8::quoted(rawPath) + ") " +
                              (readOnly ? "would change what the script may only read" : "reaches outside what the script is allowed to use"),
                          loc,
                          readOnly ? "the host allows writing there with --allow-write (Engine::Options::allowWrite)"
                                   : "use a path relative to, and inside, the script's directory (or --root), or an absolute path that the host allows with "
                                     "--allow-read or --allow-write");
    }

    inline bool sameRootName(const std::filesystem::path &a, const std::filesystem::path &b)
    {
#if defined(_WIN32)
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, 1) == CSTR_EQUAL;
#else
        return a == b;
#endif
    }

    // Resolves `rawPath` and rejects anything that the script may not reach in that way.
    inline std::filesystem::path resolveSandboxedPath(const char *fn, const std::string &rawPath, FileAccess access,
                                                       const FilesystemDLCOptions &opts, const SourceLocation &loc)
    {
        namespace fs = std::filesystem;
        // The system would stop reading the path at a zero byte, and open another file than the one checked here.
        if (rawPath.find('\0') != std::string::npos)
            throwFilesystemAccessDenied(fn, rawPath.substr(0, rawPath.find('\0')), false, loc);
        const fs::path given = pathOfUtf8(rawPath);  // plain construction would read it as ANSI on Windows
        if (!given.is_absolute())
        {
            if (given.has_root_name() || given.has_root_directory()) // "C:x", "\x": relative to what the process happens to be in
                throwFilesystemAccessDenied(fn, rawPath, false, loc);
            const RealPath real = realPath(opts.root / given);
            if (!real.valid || real.dangling || !isInsideRoot(real.path, opts.root))
                throwFilesystemAccessDenied(fn, rawPath, false, loc);
            return real.path;
        }
        // A path on a drive or a server that nothing allowed is on is refused before it is looked at: looking at
        // \\server\share would connect to the server, and sign in to it.
        if (std::none_of(opts.grants.begin(), opts.grants.end(), [&](const FilesystemGrant &g)
                         { return sameRootName(given.root_name(), g.rootName) || sameRootName(given.root_name(), g.real.root_name()); }))
            throwFilesystemAccessDenied(fn, rawPath, false, loc);
        const RealPath real = realPath(given);
        bool readOnly = false;
        if (real.valid && !real.dangling)
            for (const FilesystemGrant &g : opts.grants)
                if (isInsideRoot(real.path, g.real))
                {
                    if (access == FileAccess::Read || g.write)
                        return real.path;
                    readOnly = true;
                }
        throwFilesystemAccessDenied(fn, rawPath, readOnly, loc);
    }

    // A folder that the host named: a script may empty it, and not remove or move it.
    inline bool isAllowedFolderItself(const std::filesystem::path &path, const FilesystemDLCOptions &opts)
    {
        return path == opts.root || std::any_of(opts.grants.begin(), opts.grants.end(), [&](const FilesystemGrant &g) { return path == g.real; });
    }

    // On Windows a file, or a folder with the file in it, cannot be renamed while another program has the file open, and a
    // virus scanner or an indexer opens every new file for a moment: that moment is waited for.
    inline bool renameFile(const std::filesystem::path &from, const std::filesystem::path &to)
    {
        std::error_code ec;
        std::filesystem::rename(from, to, ec);
#ifdef _WIN32
        for (int tries = 0; tries < 20 && (ec == std::errc::permission_denied || ec == std::errc::device_or_resource_busy); ++tries)
        {
            sleepMilliseconds(10);
            std::filesystem::rename(from, to, ec);
        }
#endif
        return !ec;
    }

    // The path argument `i` of `fn`, checked and resolved the way every function of the library does it.
    inline std::filesystem::path sandboxedArg(const char *fn, Arguments &args, size_t i, FileAccess access,
                                              const FilesystemDLCOptions &opts, const SourceLocation &loc)
    {
        if (!opts.enabled)
            throwFilesystemDisabled(fn, loc);
        return resolveSandboxedPath(fn, expectStr(fn, args, i, loc), access, opts, loc);
    }

    // The functions are plain ones that take the options, bound to one shared copy of them: one kind of callable for the
    // whole library, where a lambda that captured the options would be a kind of its own for each function.
    struct FilesystemFn
    {
        Value (*fn)(Arguments &, const SourceLocation &, const FilesystemDLCOptions &);
        std::shared_ptr<const FilesystemDLCOptions> opts;
        Value operator()(Arguments &args, const SourceLocation &loc) const { return fn(args, loc, *opts); }
    };

    inline void registerFilesystemDLC(std::unordered_map<std::string, NativeFn> &reg, FilesystemDLCOptions options)
    {
        const auto shared = std::make_shared<const FilesystemDLCOptions>(std::move(options));
        auto add = [&](const char *name, Value (*fn)(Arguments &, const SourceLocation &, const FilesystemDLCOptions &))
        { reg[name] = FilesystemFn{fn, shared}; };

        add("file_exist", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_exist", args, 1, loc);
            auto resolved = sandboxedArg("file_exist", args, 0, FileAccess::Read, opts, loc);
            std::error_code ec;
            bool exists = std::filesystem::is_regular_file(resolved, ec) && !ec;
            return Value::makeBool(exists);
        });

        add("file_size", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_size", args, 1, loc);
            auto resolved = sandboxedArg("file_size", args, 0, FileAccess::Read, opts, loc);
            std::error_code ec;
            auto sz = std::filesystem::file_size(resolved, ec);
            if (ec)
                return Value::makeEmpty();
            return Value::makeNumber(static_cast<double>(sz));
        });

        add("file_read", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_read", args, 1, loc);
            auto resolved = sandboxedArg("file_read", args, 0, FileAccess::Read, opts, loc);
            std::error_code ec;
            auto sz = std::filesystem::file_size(resolved, ec);
            if (ec)
                return Value::makeEmpty();
            // Checked against the file's stat'd size before allocating or reading.
            if (sz > limits::kMaxStringBytes)
                throw CuffRuntimeError(ErrorCode::SizeLimitExceeded,
                                       "file_read(): file exceeds the maximum allowed string size", loc);
            std::ifstream in(resolved, std::ios::binary);
            if (!in)
                return Value::makeEmpty();
            // The size is where the reading starts, not what it comes to: the system says 0 for what is in /proc and 4096
            // for what is in /sys, and another program may be writing to the file.
            std::string content(static_cast<size_t>(sz) + 1, '\0');
            size_t have = 0;
            for (;;)
            {
                in.read(&content[have], static_cast<std::streamsize>(content.size() - have));
                have += static_cast<size_t>(in.gcount());
                if (have > limits::kMaxStringBytes)
                    throw CuffRuntimeError(ErrorCode::SizeLimitExceeded, "file_read(): file exceeds the maximum allowed string size", loc);
                if (!in)
                    break;
                content.resize(have + std::max<size_t>(have, 4096));
            }
            if (!in.eof())
                return Value::makeEmpty();
            content.resize(have);
            return Value::makeStr(std::move(content));
        });

        add("file_readlines", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_readlines", args, 1, loc);
            auto resolved = sandboxedArg("file_readlines", args, 0, FileAccess::Read, opts, loc);
            std::error_code ec;
            auto sz = std::filesystem::file_size(resolved, ec);
            if (ec)
                return Value::makeEmpty();
            if (sz > limits::kMaxStringBytes)
                throw CuffRuntimeError(ErrorCode::SizeLimitExceeded,
                                       "file_readlines(): file exceeds the maximum allowed string size", loc);
            std::ifstream in(resolved, std::ios::binary);
            if (!in)
                return Value::makeEmpty();
            auto list = makeRef<ValueList>();
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back(); // tolerate CRLF line endings
                if (list->items.size() >= limits::kMaxCollectionItems)
                    throw CuffRuntimeError(ErrorCode::SizeLimitExceeded,
                                           "file_readlines(): file has too many lines", loc);
                list->items.push_back(Value::makeStr(line));
            }
            if (!in.eof())
                return Value::makeEmpty();
            return Value::makeList(list);
        });

        add("file_write", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_write", args, 2, loc);
            auto resolved = sandboxedArg("file_write", args, 0, FileAccess::Write, opts, loc);
            const std::string &text = expectStr("file_write", args, 1, loc);
            std::ofstream out(resolved, std::ios::binary | std::ios::trunc);
            if (!out)
                return Value::makeBool(false);
            out << text;
            out.flush();
            return Value::makeBool(static_cast<bool>(out));
        });

        add("file_add", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_add", args, 2, loc);
            auto resolved = sandboxedArg("file_add", args, 0, FileAccess::Write, opts, loc);
            const std::string &text = expectStr("file_add", args, 1, loc);
            std::ofstream out(resolved, std::ios::binary | std::ios::app);
            if (!out)
                return Value::makeBool(false);
            out << text;
            out.flush();
            return Value::makeBool(static_cast<bool>(out));
        });

        add("file_remove", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_remove", args, 1, loc);
            auto resolved = sandboxedArg("file_remove", args, 0, FileAccess::Write, opts, loc);
            std::error_code ec;
            // remove() would also delete an empty directory.
            if (!std::filesystem::is_regular_file(resolved, ec) || ec)
                return Value::makeBool(false);
            bool removed = std::filesystem::remove(resolved, ec);
            return Value::makeBool(removed && !ec);
        });

        add("file_isdir", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_isdir", args, 1, loc);
            auto resolved = sandboxedArg("file_isdir", args, 0, FileAccess::Read, opts, loc);
            std::error_code ec;
            return Value::makeBool(std::filesystem::is_directory(resolved, ec) && !ec);
        });

        add("file_list", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_list", args, 1, loc);
            auto resolved = sandboxedArg("file_list", args, 0, FileAccess::Read, opts, loc);
            std::error_code ec;
            if (!std::filesystem::is_directory(resolved, ec) || ec)
                return Value::makeEmpty();
            std::vector<std::string> names;
            std::filesystem::directory_iterator it(resolved, ec);
            if (ec)
                return Value::makeEmpty();
            for (const std::filesystem::directory_iterator end; it != end; it.increment(ec))
            {
                if (ec)
                    return Value::makeEmpty();
                if (names.size() >= limits::kMaxCollectionItems)
                    throw CuffRuntimeError(ErrorCode::SizeLimitExceeded, "file_list(): folder has too many entries", loc);
                names.push_back(utf8OfPath(it->path().filename()));
            }
            if (ec)
                return Value::makeEmpty();
            std::sort(names.begin(), names.end());
            auto list = makeRef<ValueList>();
            list->items.reserve(names.size());
            for (std::string &name : names)
                list->items.push_back(Value::makeStr(std::move(name)));
            return Value::makeList(list);
        });

        add("file_makedir", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_makedir", args, 1, loc);
            auto resolved = sandboxedArg("file_makedir", args, 0, FileAccess::Write, opts, loc);
            std::error_code ec;
            std::filesystem::create_directories(resolved, ec);
            // create_directories() says false for a folder that was already there, which is a success here.
            return Value::makeBool(std::filesystem::is_directory(resolved, ec));
        });

        add("file_removedir", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_removedir", args, 1, loc);
            auto resolved = sandboxedArg("file_removedir", args, 0, FileAccess::Write, opts, loc);
            std::error_code ec;
            // Only an empty folder, and never the allowed folder itself; remove() would also delete a file.
            if (!std::filesystem::is_directory(resolved, ec) || ec || isAllowedFolderItself(resolved, opts))
                return Value::makeBool(false);
            return Value::makeBool(std::filesystem::remove(resolved, ec) && !ec);
        });

        add("file_copy", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_copy", args, 2, loc);
            auto from = sandboxedArg("file_copy", args, 0, FileAccess::Read, opts, loc);
            auto to = sandboxedArg("file_copy", args, 1, FileAccess::Write, opts, loc);
            std::error_code ec;
            if (!std::filesystem::is_regular_file(from, ec) || ec)
                return Value::makeBool(false);
            // copy_options::none: an existing destination is an error, not an overwrite.
            bool copied = std::filesystem::copy_file(from, to, std::filesystem::copy_options::none, ec);
            return Value::makeBool(copied && !ec);
        });

        add("file_move", [](Arguments &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_move", args, 2, loc);
            auto from = sandboxedArg("file_move", args, 0, FileAccess::Write, opts, loc);
            auto to = sandboxedArg("file_move", args, 1, FileAccess::Write, opts, loc);
            std::error_code ec;
            auto kind = std::filesystem::symlink_status(from, ec).type();
            if (ec || (kind != std::filesystem::file_type::regular && kind != std::filesystem::file_type::directory))
                return Value::makeBool(false);
            // The allowed folder itself is never moved, and rename() would silently replace an existing destination.
            if (isAllowedFolderItself(from, opts) || std::filesystem::exists(to, ec) || ec)
                return Value::makeBool(false);
            return Value::makeBool(renameFile(from, to));
        });
    }

}
