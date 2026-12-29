#pragma once

#include "CuffEngine.h"
#ifndef CUFF_EXCLUDE_DLC_HARDWARE
#include "DesktopHardware.h"
#endif
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cuff
{

    enum class OptionStatus
    {
        NotEngineOption, // not one of ours: the front end handles it (or rejects it)
        Consumed,        // recognised and applied; `i` now points at its last argument
        Invalid          // recognised but malformed; `error` says why
    };

    // A flag that configures the engine. Each is described here once: `cuffc` and `cuffsh` read it with parseEngineOption
    // and show it with engineOptionsHelp, so the two accept the same flags with the same meaning.
    struct EngineOption
    {
        const char *name;
        const char *value; // what its value is called in the help, or null for a flag that takes none
        const char *help;
        bool (*apply)(EngineOptions &options, const std::string &value, std::string &error); // false: `error` says why, after the flag's name
    };

    // A flag that only one library reads is not there in a build that leaves the library out.
    inline const std::vector<EngineOption> &engineOptionList()
    {
        using Options = EngineOptions;
        using Text = std::string;
        static const auto count = [](const Text &value, uint64_t most, uint64_t &out, Text &error)
        {
            uint64_t n = 0;
            if (!numtext::readCount(value, UINT64_MAX, n))
            {
                error = " expects a non-negative integer";
                return false;
            }
            out = std::min(n, most);
            return true;
        };
        static const std::vector<EngineOption> list = {
            // Stored as given; a front end that needs a different path encoding converts it afterwards.
            {"--root", "<dir>", "let 'use ... from' and DLC:filesystem reach anywhere under <dir>",
             [](Options &o, const Text &v, Text &)
             { o.rootDir = v; return true; }},
            {"--max-steps", "<n>", "stop after <n> loop iterations + function calls (0 = unlimited)",
             [](Options &o, const Text &v, Text &error)
             { return count(v, UINT64_MAX, o.maxSteps, error); }},
            {"--timeout", "<ms>", "stop after <ms> milliseconds of run time (0 = unlimited)",
             [](Options &o, const Text &v, Text &error)
             {
                 uint64_t ms = 0;
                 if (!count(v, UINT32_MAX, ms, error))
                     return false;
                 o.timeoutMs = static_cast<uint32_t>(ms);
                 return true;
             }},
            {"--no-check", nullptr, "run without looking for mistakes first",
             [](Options &o, const Text &, Text &)
             { o.check = false; return true; }},
#ifndef CUFF_EXCLUDE_DLC_NETWORK
            {"--no-network", nullptr, "switch DLC:network off (calls into it raise E5-005)",
             [](Options &o, const Text &, Text &)
             { o.networkEnabled = false; return true; }},
            {"--allow-private-network", nullptr, "let DLC:network reach addresses that are not public (loopback, LAN, ...)",
             [](Options &o, const Text &, Text &)
             { o.allowPrivateNetworkTargets = true; return true; }},
#endif
#ifndef CUFF_EXCLUDE_DLC_FILESYSTEM
            {"--no-filesystem", nullptr, "switch DLC:filesystem off (calls into it raise E5-005)",
             [](Options &o, const Text &, Text &)
             { o.filesystemEnabled = false; return true; }},
            {"--allow-read", "<path>", "let DLC:filesystem read this folder or file too, by its absolute path",
             [](Options &o, const Text &v, Text &error)
             {
                 // A misspelt name would otherwise show only as files that the script cannot find.
                 std::error_code ec;
                 if (v.empty() || !std::filesystem::exists(hostPath(v), ec))
                 {
                     error = ": there is no file or folder '" + v + "'";
                     return false;
                 }
                 o.allowRead.push_back(v);
                 return true;
             }},
            {"--allow-write", "<path>", "the same, and also create, change and delete there\n(each may be given more than once)",
             [](Options &o, const Text &v, Text &error)
             {
                 // What is to be written may not be there yet.
                 if (v.empty())
                 {
                     error = ": there is no file or folder ''";
                     return false;
                 }
                 o.allowWrite.push_back(v);
                 return true;
             }},
#endif
#ifndef CUFF_EXCLUDE_DLC_HARDWARE
            {"--hardware", nullptr, "give DLC:hardware this computer's battery, temperature and beep\n(off by default: every hw_ function then raises E4-044)",
             [](Options &o, const Text &, Text &)
             { o.hardware = desktopHardware(); return true; }},
#endif
        };
        return list;
    }

    // Reads args[i] if it is one of these flags, and the value after it if it takes one.
    inline OptionStatus parseEngineOption(const std::vector<std::string> &args, size_t &i, EngineOptions &options,
                                          std::string &error)
    {
        const std::string &arg = args[i];
        for (const EngineOption &option : engineOptionList())
        {
            if (arg != option.name)
                continue;
            if (option.value && i + 1 >= args.size())
            {
                error = arg + " requires a value";
                return OptionStatus::Invalid;
            }
            std::string why;
            if (option.apply(options, option.value ? args[++i] : std::string(), why))
                return OptionStatus::Consumed;
            error = arg + why;
            return OptionStatus::Invalid;
        }
        return OptionStatus::NotEngineOption;
    }

    // The lines of these flags in a front end's --help: what each does begins in one column.
    inline std::string engineOptionsHelp()
    {
        constexpr size_t kColumn = 25;
        const std::string newRow = "\n" + std::string(kColumn, ' ');
        std::string out;
        for (const EngineOption &option : engineOptionList())
        {
            std::string left = std::string("  ") + option.name + (option.value ? std::string(" ") + option.value : "");
            left += left.size() < kColumn ? std::string(kColumn - left.size(), ' ') : newRow;
            out += left;
            for (const char *c = option.help; *c; ++c)
                out += *c == '\n' ? newRow : std::string(1, *c);
            out += '\n';
        }
        return out;
    }

}
