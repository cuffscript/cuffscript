#pragma once

// The shell is a front end over cuff::Engine (engine/CuffEngine.h): every entry is handed to one long-lived
// Engine, which parses it, runs it against the same interpreter as the entries before it, and returns any
// failure already rendered in the engine's own report format. Nothing in this file parses code, runs it or
// builds an error message, so when the engine changes (a new error format, a new option, a new limit) the
// shell follows without being touched. The same Engine is what `cuffc` runs a script through.

#include "../engine/CuffEngine.h"
#include "../engine/common/Limits.h"
#include "Banner.h"
#include "LineEditor.h"
#include "Platform.h"
#include "Terminal.h"
#include "Text.h"
#include "../engine/Version.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace cuff::cli
{

    // Marks "a chunk is actively executing" for the Ctrl+C handler in
    // Terminal.h: the unmodified engine has no hook to ask a running
    // computation to stop, so a Ctrl+C received while this guard is alive
    // exits the whole process instead of pretending to cancel gracefully.
    // Always cleared on the way out, including when run() throws.
    struct RunningGuard
    {
        RunningGuard() { g_programRunning.store(true, std::memory_order_relaxed); }
        ~RunningGuard() { g_programRunning.store(false, std::memory_order_relaxed); }
        RunningGuard(const RunningGuard &) = delete;
        RunningGuard &operator=(const RunningGuard &) = delete;
    };

    class Repl
    {
    public:
        struct Options
        {
            cuff::EngineOptions engineConfig;
            bool showBanner = true;
            bool useColor = true;
            std::string startupFile; // run before the prompt appears (empty = none)
        };

        Repl(Terminal &term, Options opts)
            : term_(term), opts_(std::move(opts)), session_(opts_.engineConfig)
        {
            if (!opts_.useColor)
                term_.disableColor();
        }

        // Runs a .cuff file in the current session, exactly the way cuffc runs
        // a script. Used for the startup file and for ':load'. Never throws.
        // Returns whether the file was read and ran without an error. `last`: no entry follows that could declare what
        // the file only uses (Engine::run).
        bool loadFile(const std::string &pathUtf8, bool last = false)
        {
            std::string source, ioError;
            if (!platform::readFile(pathUtf8, cuff::limits::kMaxSourceBytes, source, ioError))
            {
                printShellError("Cannot open file '" + text::sanitize(pathUtf8) + "' (" + ioError + ")");
                return false;
            }
            if (source.size() > cuff::limits::kMaxSourceBytes)
            {
                printShellError("File is too large (limit " + cuff::limits::formatBytes(cuff::limits::kMaxSourceBytes) + ")");
                return false;
            }
            return executeSource(source, platform::parentDirectory(pathUtf8), last);
        }

        // The process exit status: an interactive session always ends with 0, and a
        // session fed from a pipe or a file ends with 1 when the startup file or the
        // script it ran failed, like cuffc. A program that calls exit() ends the
        // session with its status, wherever it runs.
        int run()
        {
            const bool interactive = term_.inputIsTerminal();
            // The logo goes first, before anything the startup file prints.
            if (interactive && opts_.showBanner)
                printBanner();

            bool ok = true;
            if (!opts_.startupFile.empty())
                ok = loadFile(opts_.startupFile, !interactive);
            if (exited_)
                return exitStatus_;

            if (!interactive)
            {
                ok = runNonInteractive() && ok;
                if (exited_)
                    return exitStatus_;
                return ok ? 0 : 1;
            }

            LineEditor editor(term_);
            for (;;)
            {
                std::string entry;
                const EntryStatus st = editor.readEntry(entry);
                if (st == EntryStatus::Eof)
                    break;
                if (st == EntryStatus::Cancelled)
                    continue;

                const std::string trimmed = text::trim(entry);
                if (trimmed.empty())
                    continue;

                if (trimmed[0] == ':' && trimmed.find('\n') == std::string::npos)
                {
                    if (!dispatchMeta(trimmed))
                        break; // ':exit' / ':quit'
                    if (exited_) // a file run by :load called exit()
                        return exitStatus_;
                    continue;
                }

                executeSource(entry, scriptDir_);
                if (exited_)
                    return exitStatus_;
            }
            return 0;
        }

    private:
        Terminal &term_;
        Options opts_;
        cuff::Engine session_;
        std::string scriptDir_ = ".";
        // The program called exit(): the session ends there, with its status.
        bool exited_ = false;
        int exitStatus_ = 0;

        // stdin isn't a terminal (piped or redirected): there is no prompt and
        // no Shift+Enter to press, so the whole input is one script, exactly
        // like `cuffc` reading a script from stdin.
        bool runNonInteractive()
        {
            std::string source;
            if (!platform::readAllStdin(cuff::limits::kMaxSourceBytes, source))
            {
                printShellError("Failed to read stdin");
                return false;
            }
            if (source.size() > cuff::limits::kMaxSourceBytes)
            {
                printShellError("Input is too large (limit " + cuff::limits::formatBytes(cuff::limits::kMaxSourceBytes) + ")");
                return false;
            }
            return executeSource(source, scriptDir_, true);
        }

        // ---- execution -------------------------------------------------------

        bool executeSource(const std::string &source, const std::string &dir, bool last = false)
        {
            cuff::Engine::Outcome outcome;
            {
                RunningGuard running;
                outcome = session_.run(source, dir, last);
            }
            if (!outcome.success)
                printEngineError(outcome.error);
            if (outcome.exited)
            {
                exited_ = true;
                exitStatus_ = outcome.exitStatus;
            }
            return outcome.success;
        }

        // Matches cuffc's own error output ("ERROR: " + engine message). Only
        // control characters are neutralised, so a message can't drive the
        // terminal.
        void printEngineError(const std::string &engineMessage)
        {
            std::cout << std::flush;
            std::cerr << "ERROR: " << text::sanitize(engineMessage) << "\n";
        }

        // For problems that are the shell's own (bad :load path, unknown
        // command...), in the style cuffc uses for its own CLI errors.
        void printShellError(const std::string &msg)
        {
            std::cout << std::flush;
            std::cerr << "Error: " << text::sanitize(msg) << "\n";
        }

        // ---- meta-commands ---------------------------------------------------

        static std::string unquote(const std::string &s)
        {
            if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\'')))
                return s.substr(1, s.size() - 2);
            return s;
        }

        // Returns false when the session should end.
        bool dispatchMeta(const std::string &cmdLine)
        {
            std::string cmd = cmdLine;
            std::string arg;
            if (const size_t sp = cmdLine.find_first_of(" \t"); sp != std::string::npos)
            {
                cmd = cmdLine.substr(0, sp);
                arg = unquote(text::trim(cmdLine.substr(sp + 1)));
            }

            if (cmd == ":exit" || cmd == ":quit" || cmd == ":q")
                return false;

            if (cmd == ":help" || cmd == ":h" || cmd == ":?")
            {
                printHelp();
                return true;
            }

            if (cmd == ":version")
            {
                std::cout << "CuffScript " << kVersion << " (cuffsh)\n";
                return true;
            }

            if (cmd == ":clear" || cmd == ":cls")
            {
                term_.clearScreen();
                return true;
            }

            if (cmd == ":reset")
            {
                session_.reset();
                std::cout << "Session reset.\n";
                return true;
            }

            if (cmd == ":load")
            {
                if (arg.empty())
                {
                    printShellError("usage: :load <path>");
                    return true;
                }
                loadFile(arg);
                return true;
            }

            printShellError("Unknown command '" + text::sanitize(cmd) + "' (try :help)");
            return true;
        }

        void printHelp()
        {
            std::cout <<
                "  :help            show this help\n"
                "  :load <path>     run a .cuff file in the current session\n"
                "  :reset           clear all session state (variables, functions and classes)\n"
                "  :clear           clear the screen\n"
                "  :version         show version info\n"
                "  :exit, :quit     leave the shell\n"
                "\n"
                "Enter runs what you've typed. Shift+Enter (or Alt+Enter) adds a new line\n"
                "instead, for if/loop/func/class/with and other multi-line code. Arrow keys, Home/End,\n"
                "Delete, Ctrl+A/E/K/U/W edit the entry; Up/Down also step through history.\n"
                "Pasted multi-line text arrives as one entry.\n"
                "\n"
                "Only what your code print()s is shown, as when running a script.\n"
                "Ctrl+C at the prompt cancels the entry. While code is RUNNING it exits the\n"
                "shell, because the engine has no way to stop a computation once started;\n"
                "--timeout guards against runaway loops.\n";
        }

        void printBanner()
        {
            if (!term_.outputIsTerminal())
                return;
            std::cout << term_.paint("36", logo());
            std::cout << "CuffScript Interactive Shell " << kVersion << "  (:help for help)\n\n";
        }
    };

} // namespace cuff::cli
