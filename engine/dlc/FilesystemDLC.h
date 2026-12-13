#pragma once

#include "DLCCommon.h"

#include "../common/PathSandbox.h"
#include <filesystem>
#include <algorithm>
#include <fstream>

namespace cuff
{

// All paths are confined to the host-configured sandbox root.
// Sandbox violations throw; ordinary filesystem failures return
// the function's normal failure value.

    struct FilesystemDLCOptions
    {
        bool enabled = true;
        std::filesystem::path root;
    };

    [[noreturn]] inline void throwFilesystemDisabled(const char *fn, const SourceLocation &loc)
    {
        throw ModuleError(ErrorCode::DLCFeatureUnavailable,
                          std::string("DLC:filesystem's ") + fn + "() is disabled for this run (filesystem access was turned off by the host)",
                          loc, "the host embedding this engine controls this — see Engine::Options::filesystemEnabled");
    }

    [[noreturn]] inline void throwFilesystemAccessDenied(const char *fn, const std::string &rawPath, const SourceLocation &loc)
    {
        throw ModuleError(ErrorCode::FilesystemAccessDenied,
                          std::string("DLC:filesystem's ") + fn + "(\"" + rawPath + "\") reaches outside the sandboxed root",
                          loc, "use a path relative to, and inside, the script's directory (or the host's configured rootDir)");
    }

    // Resolves `rawPath` against opts.root and rejects anything that would escape it.
    inline std::filesystem::path resolveSandboxedPath(const char *fn, const std::string &rawPath,
                                                       const FilesystemDLCOptions &opts, const SourceLocation &loc)
    {
        namespace fs = std::filesystem;
        fs::path rel = pathOfUtf8(rawPath);  // plain construction would read it as ANSI on Windows
        if (rel.has_root_name() || rel.has_root_directory())
            throwFilesystemAccessDenied(fn, rawPath, loc);
        fs::path full = opts.root / rel;
        std::error_code ec;
        fs::path canon = fs::weakly_canonical(full, ec);
        if (ec)
            canon = full.lexically_normal();
        if (!isInsideRoot(canon, opts.root))
            throwFilesystemAccessDenied(fn, rawPath, loc);
        // weakly_canonical follows every link that leads somewhere, so a link that is still there is one whose target
        // does not exist yet. Writing through it would create that target, wherever it is.
        if (!ec && fs::is_symlink(fs::symlink_status(canon, ec)))
            throwFilesystemAccessDenied(fn, rawPath, loc);
        return canon;
    }

    // The path argument `i` of `fn`, checked and resolved the way every function of the library does it.
    inline std::filesystem::path sandboxedArg(const char *fn, std::vector<Value> &args, size_t i,
                                              const FilesystemDLCOptions &opts, const SourceLocation &loc)
    {
        if (!opts.enabled)
            throwFilesystemDisabled(fn, loc);
        return resolveSandboxedPath(fn, expectStr(fn, args, i, loc), opts, loc);
    }

    // The functions are plain ones that take the options, bound to one shared copy of them: one kind of callable for the
    // whole library, where a lambda that captured the options would be a kind of its own for each function.
    struct FilesystemFn
    {
        Value (*fn)(std::vector<Value> &, const SourceLocation &, const FilesystemDLCOptions &);
        std::shared_ptr<const FilesystemDLCOptions> opts;
        Value operator()(std::vector<Value> &args, const SourceLocation &loc) const { return fn(args, loc, *opts); }
    };

    inline void registerFilesystemDLC(std::unordered_map<std::string, NativeFn> &reg, FilesystemDLCOptions options)
    {
        const auto shared = std::make_shared<const FilesystemDLCOptions>(std::move(options));
        auto add = [&](const char *name, Value (*fn)(std::vector<Value> &, const SourceLocation &, const FilesystemDLCOptions &))
        { reg[name] = FilesystemFn{fn, shared}; };

        add("file_exist", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_exist", args, 1, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_exist", loc);
            auto resolved = resolveSandboxedPath("file_exist", expectStr("file_exist", args, 0, loc), opts, loc);
            std::error_code ec;
            bool exists = std::filesystem::is_regular_file(resolved, ec) && !ec;
            return Value::makeBool(exists);
        });

        add("file_size", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_size", args, 1, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_size", loc);
            auto resolved = resolveSandboxedPath("file_size", expectStr("file_size", args, 0, loc), opts, loc);
            std::error_code ec;
            auto sz = std::filesystem::file_size(resolved, ec);
            if (ec)
                return Value::makeEmpty();
            return Value::makeNumber(static_cast<double>(sz));
        });

        add("file_read", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_read", args, 1, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_read", loc);
            auto resolved = resolveSandboxedPath("file_read", expectStr("file_read", args, 0, loc), opts, loc);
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
            std::string content(static_cast<size_t>(sz), '\0');
            if (sz > 0)
                in.read(&content[0], static_cast<std::streamsize>(sz));
            if (!in)
                return Value::makeEmpty();
            return Value::makeStr(std::move(content));
        });

        add("file_readlines", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_readlines", args, 1, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_readlines", loc);
            auto resolved = resolveSandboxedPath("file_readlines", expectStr("file_readlines", args, 0, loc), opts, loc);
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
            auto list = std::make_shared<ValueList>();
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

        add("file_write", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_write", args, 2, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_write", loc);
            auto resolved = resolveSandboxedPath("file_write", expectStr("file_write", args, 0, loc), opts, loc);
            const std::string &text = expectStr("file_write", args, 1, loc);
            std::ofstream out(resolved, std::ios::binary | std::ios::trunc);
            if (!out)
                return Value::makeBool(false);
            out << text;
            out.flush();
            return Value::makeBool(static_cast<bool>(out));
        });

        add("file_add", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_add", args, 2, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_add", loc);
            auto resolved = resolveSandboxedPath("file_add", expectStr("file_add", args, 0, loc), opts, loc);
            const std::string &text = expectStr("file_add", args, 1, loc);
            std::ofstream out(resolved, std::ios::binary | std::ios::app);
            if (!out)
                return Value::makeBool(false);
            out << text;
            out.flush();
            return Value::makeBool(static_cast<bool>(out));
        });

        add("file_remove", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_remove", args, 1, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_remove", loc);
            auto resolved = resolveSandboxedPath("file_remove", expectStr("file_remove", args, 0, loc), opts, loc);
            std::error_code ec;
            // remove() would also delete an empty directory.
            if (!std::filesystem::is_regular_file(resolved, ec) || ec)
                return Value::makeBool(false);
            bool removed = std::filesystem::remove(resolved, ec);
            return Value::makeBool(removed && !ec);
        });

        add("file_isdir", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_isdir", args, 1, loc);
            auto resolved = sandboxedArg("file_isdir", args, 0, opts, loc);
            std::error_code ec;
            return Value::makeBool(std::filesystem::is_directory(resolved, ec) && !ec);
        });

        add("file_list", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_list", args, 1, loc);
            auto resolved = sandboxedArg("file_list", args, 0, opts, loc);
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
            auto list = std::make_shared<ValueList>();
            list->items.reserve(names.size());
            for (std::string &name : names)
                list->items.push_back(Value::makeStr(std::move(name)));
            return Value::makeList(list);
        });

        add("file_makedir", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_makedir", args, 1, loc);
            auto resolved = sandboxedArg("file_makedir", args, 0, opts, loc);
            std::error_code ec;
            std::filesystem::create_directories(resolved, ec);
            // create_directories() says false for a folder that was already there, which is a success here.
            return Value::makeBool(std::filesystem::is_directory(resolved, ec));
        });

        add("file_removedir", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_removedir", args, 1, loc);
            auto resolved = sandboxedArg("file_removedir", args, 0, opts, loc);
            std::error_code ec;
            // Only an empty folder, and never the allowed folder itself; remove() would also delete a file.
            if (!std::filesystem::is_directory(resolved, ec) || ec || resolved == resolveSandboxedPath("file_removedir", ".", opts, loc))
                return Value::makeBool(false);
            return Value::makeBool(std::filesystem::remove(resolved, ec) && !ec);
        });

        add("file_copy", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_copy", args, 2, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_copy", loc);
            auto from = resolveSandboxedPath("file_copy", expectStr("file_copy", args, 0, loc), opts, loc);
            auto to = resolveSandboxedPath("file_copy", expectStr("file_copy", args, 1, loc), opts, loc);
            std::error_code ec;
            if (!std::filesystem::is_regular_file(from, ec) || ec)
                return Value::makeBool(false);
            // copy_options::none: an existing destination is an error, not an overwrite.
            bool copied = std::filesystem::copy_file(from, to, std::filesystem::copy_options::none, ec);
            return Value::makeBool(copied && !ec);
        });

        add("file_move", [](std::vector<Value> &args, const SourceLocation &loc, const FilesystemDLCOptions &opts) -> Value
        {
            expectArgCount("file_move", args, 2, loc);
            if (!opts.enabled)
                throwFilesystemDisabled("file_move", loc);
            auto from = resolveSandboxedPath("file_move", expectStr("file_move", args, 0, loc), opts, loc);
            auto to = resolveSandboxedPath("file_move", expectStr("file_move", args, 1, loc), opts, loc);
            std::error_code ec;
            auto kind = std::filesystem::symlink_status(from, ec).type();
            if (ec || (kind != std::filesystem::file_type::regular && kind != std::filesystem::file_type::directory))
                return Value::makeBool(false);
            // The allowed folder itself is never moved, and rename() would silently replace an existing destination.
            if (from == resolveSandboxedPath("file_move", ".", opts, loc) || std::filesystem::exists(to, ec) || ec)
                return Value::makeBool(false);
            std::filesystem::rename(from, to, ec);
            return Value::makeBool(!ec);
        });
    }

}
