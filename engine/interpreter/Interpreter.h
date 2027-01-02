#pragma once

#include "Value.h"
#include "../bytecode/Bytecode.h"
#include "../bytecode/Compiler.h"
#include "../common/Arithmetic.h"
#include "../common/Text.h"
#include "../common/Attributes.h"
#include "../common/CodeRef.h"
#include "../common/Limits.h"
#include "NativeFunctions.h"
#include "../check/Signatures.h"
#include "../common/CuffError.h"
#include "../common/ErrorFormat.h"
#include "../common/SourceText.h"
#include "../common/PathSandbox.h"
#include "../parser/ASTNodes.h"
#include "../parser/Parser.h"
#include "../regex/RegexEngine.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <deque>
#include <exception>
#include <map>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <cstdint>

// The machine jumps from one instruction to the next through a table of labels where the compiler has them
// (GCC, Clang) and through a switch elsewhere; -DCUFF_VM_SWITCH asks for the switch everywhere.
#if !defined(CUFF_VM_SWITCH) && (defined(__GNUC__) || defined(__clang__))
#define CUFF_VM_LABELS 1
#else
#define CUFF_VM_LABELS 0
#endif

namespace cuff
{

    // An error the program raised with `fail`. It carries the Error object that was raised, so a handler
    // (`or_else as e`) receives that very object, whatever class it is an instance of.
    class ProgramError : public CuffError
    {
    public:
        Value payload;

        ProgramError(const std::string &msg, const SourceLocation &loc, Value object, const std::string &hintText = "")
            : CuffError(ErrorCode::ProgramError, msg, loc, hintText), payload(std::move(object))
        {
        }
    };

    // Runs a program: compiles each function, and each statement of the top level, to bytecode (bytecode/Compiler.h)
    // the first time it is needed, and executes that in one loop (runLoop). A call from the program to one of its own
    // functions is a new frame in the same loop, so it uses none of the thread's stack.
    class Interpreter final : private ObjectDisplayHook, private WaitHook
    {
        // The books of the lists, maps and objects made while this engine runs, for freeing those that only refer
        // to each other. It is the first member so that it is the last to go: by then everything the engine itself
        // referred to has been let go, and what is left in the books is a cycle or is held by the host.
        CycleHeap cycles_;

    public:
        struct Config
        {
            std::string rootDir; // modules must resolve inside this directory (default: the script's directory)
            // The file the program was read from, if it was: a module that uses it reads the program's variables, where it would
            // otherwise run the file again as a module.
            std::string scriptFile;
            uint64_t maxSteps = 0;
            uint32_t timeoutMs = 0;
            size_t stackBudgetBytes = 0; // native stack the engine may use; 0 = derive from the real stack size
            bool networkEnabled = true;
            bool allowPrivateNetworkTargets = false; // let DLC:network reach addresses that are not public (see docs/guide/untrusted-scripts.md)
            bool filesystemEnabled = true;
            // Folders and files outside `rootDir` that DLC:filesystem may reach, by absolute paths: to read, and to read
            // and change. Modules are not loaded from them.
            std::vector<std::string> allowRead;
            std::vector<std::string> allowWrite;
            // Free lists, maps and objects that only refer to each other (see CycleHeap). Off, such a cycle stays
            // until the engine goes.
            bool collectCycles = true;
            // What args() gives the program: `cuffc script.cuff a b` passes "a" and "b".
            std::vector<std::string> arguments;
            // The parts of the device that DLC:hardware reaches, each a function of the host (dlc/HardwareDLC.h). None
            // is given unless the host gives it, and a part that is not given is E4-044.
            Hardware hardware;
            // Look a program through before it runs, and refuse one with a mistake that is certain (check/Checker.h).
            bool check = true;
            // Called with each piece of code the compiler makes, as it is made (`cuffc --bytecode` prints them).
            std::function<void(const bc::Proto &)> onCompiled;
        };

        Interpreter() { initialize(); }
        explicit Interpreter(Config config) : config_(std::move(config)) { initialize(); }

        Interpreter(const Interpreter &) = delete;
        Interpreter &operator=(const Interpreter &) = delete;

        // Frees the lists, maps and objects that only refer to each other, now; how many that was. The engine does
        // this by itself as a program runs (unless Config::collectCycles is off); a host calls it to have the memory
        // back at a moment of its choosing. Not while a program is running.
        size_t collectCycles() { return running_ ? 0 : cycles_.collect(); }
        // How many lists, maps and objects made by this engine are alive.
        size_t trackedValues() const { return cycles_.tracked(); }

        // How much native stack the engine may use. A program's own calls use none; what does is work that nests
        // inside the machine: the compiler following nested expressions, an object's `to_str` run from inside
        // print, a field's default value that makes another object, a module that loads a module. `soft` is where
        // that work gives up with the catchable E4-017; `hard` is the floor below which even leaf work such as
        // regex matching refuses to start, so something deep inside a program that is already near `soft` still
        // fails with an error rather than overflowing.
        struct StackPlan
        {
            size_t soft;
            size_t hard;
        };

        // `configured` is Config::stackBudgetBytes (0 = derive it); `available` is the stack the thread really
        // has below the caller (0 = unknown). A configured budget is honoured only as far as the thread can
        // back it: asking for more than exists must not turn a runaway recursion into a crash.
        static StackPlan planStack(size_t configured, size_t available)
        {
            constexpr size_t kMargin = 256 * 1024;
            constexpr size_t kLeafReserve = 768 * 1024;
            constexpr size_t kHardExtra = 3 * 1024 * 1024;

            StackPlan plan;
            plan.soft = std::min(configured ? configured : limits::kDefaultStackBudget, limits::kMaxStackBudget);
            plan.hard = plan.soft + kHardExtra;
            if (available)
            {
                const size_t usable = available > kMargin ? available - kMargin : available / 2;
                if (!configured || plan.hard > usable)
                    plan.hard = usable;
                plan.soft = std::min(configured ? plan.soft : limits::kMaxStackBudget,
                                     plan.hard - std::min(kLeafReserve, plan.hard / 3));
            }
            return plan;
        }

        // Runs a program against what earlier runs declared. Throws what the program raised. `last`: no other text
        // follows, so a name that a function uses and nothing declares is a mistake.
        void run(const Program &program, const std::string &scriptDir, bool last = false)
        {
            last_ = last;
            scriptDir_ = scriptDir.empty() ? std::string(".") : scriptDir;
            initModuleRoot();
            entered([&]
                    {
                        execProgram(program, globals_, false);
                        finishTasks();
                    });
        }

        // The check that comes before a run, by itself. Modules are not loaded, so names that nothing declares are only
        // reported in a program that loads none. A text that does nothing but declare is taken for a module, whose names
        // can come from the program that loads it.
        void checkOnly(const Program &program)
        {
            const auto &all = program.statements;
            const bool isModule = std::all_of(all.begin(), all.end(), [](const std::unique_ptr<Stmt> &s) { return declares(*s); });
            if (isModule && std::any_of(all.begin(), all.end(), [&](const std::unique_ptr<Stmt> &s) { return extendsUnknown(*s, all); }))
                return; // what its classes have is not known
            last_ = !isModule;
            entered([&]
                    {
                        addModules(program, globals_);
                        declare(program, nullptr);
                        check(program, globals_, 0, isModule || program.afterModules != 0);
                    });
        }

        bool extendsUnknown(const Stmt &s, const std::vector<std::unique_ptr<Stmt>> &all) const
        {
            if (s.kind != StmtKind::ClassDecl || s.apart<ClassDecl>().parentName.empty())
                return false;
            const uint32_t parent = s.apart<ClassDecl>().parentNameId;
            return !findClass(parent) && std::none_of(all.begin(), all.end(), [&](const std::unique_ptr<Stmt> &other)
                                                      { return other->kind == StmtKind::ClassDecl && other->apart<ClassDecl>().nameId == parent; });
        }

        static bool declares(const Stmt &s)
        {
            if (s.kind == StmtKind::OrElse)
                return declares(*std::get_if<OrElseStmt>(&s.data)->primaryStmt);
            return s.kind == StmtKind::UseStmt || s.kind == StmtKind::FunctionDecl || s.kind == StmtKind::ClassDecl || s.kind == StmtKind::Declaration;
        }

        // ---- what a host program reaches besides running text (the Engine class is the public face of these) ------

        // Calls a function of the program by name and gives what it returned. The arguments are checked as a call
        // written in a script is.
        Value call(const std::string &name, std::vector<Value> args)
        {
            static const SourceLocation nowhere = noLocation();
            Value out;
            entered([&]
                    {
                        const uint32_t id = internName(name);
                        const FunctionDecl *decl = findUser(id);
                        if (!decl)
                        {
                            if (classHandle(id))
                                throw UndefinedFunctionError("'" + name + "' is a class, not a function", nowhere,
                                                             "a host makes an object by calling a function of the program that makes it");
                            throwUndefinedFunction(name, nowhere);
                        }
                        const size_t n = std::min(args.size(), decl->params.size());
                        for (size_t k = 0; k < n; ++k)
                            if (!typeAccepts(decl->paramTypes[k], args[k], nowhere))
                                throwParamTypeMismatch(name, *decl, k, args[k], nowhere);
                        callFunction(*decl, &args, nullptr, nullptr, nowhere, out);
                        finishTasks();
                    });
            return out;
        }

        // A variable of the program's top level, or nothing when no such variable is declared.
        bool readGlobal(const std::string &name, Value &out)
        {
            const Reg *slot = globals_.find(internName(name));
            if (!slot || !(slot->meta() & bc::kMetaDeclared))
                return false;
            out = slot->v;
            return true;
        }

        // Assigns to a variable of the top level, under the rules of an assignment in a script (its type, a
        // constant). A name that is not declared yet is declared as `any`.
        void writeGlobal(const std::string &name, Value v)
        {
            static const SourceLocation nowhere = noLocation();
            if (running_)
                throw CuffRuntimeError(ErrorCode::UnsupportedOperation, "a variable cannot be set from outside while the program is running",
                                       nowhere);
            if (!isIdentifier(name) || keywordMap().count(name))
                throw CuffRuntimeError(ErrorCode::InvalidArgumentValue, "'" + name + "' cannot be the name of a variable", nowhere,
                                       "a name is letters, digits and '_', does not start with a digit, and is not a reserved word");
            Reg *slot = globals_.slotFor(internName(name));
            if (!(slot->meta() & bc::kMetaDeclared))
            {
                slot->v = std::move(v);
                setSlotMeta(*slot, bc::makeMeta(0, false));
                return;
            }
            if (slot->meta() & bc::kMetaConst)
                throw ConstantError(ErrorCode::ConstantReassignment, "cannot change constant '" + name + "'", nowhere);
            checkAssigned(slot->meta() >> bc::kMetaTypeShift, v, name, nowhere);
            slot->v = std::move(v);
        }

        // Adds a function that scripts call by name, as they call a library function. A function of the program with
        // the same name is found first, as with any built-in; a library loaded later does not replace it.
        void addNative(const std::string &name, NativeFn fn)
        {
            hostNatives_[name] = fn;
            natives_[name] = std::move(fn);
        }

    private:
        using Reg = bc::Reg;
        using Proto = bc::Proto;
        using Instr = bc::Instr;
        using Op = bc::Op;

        // One running function, top-level statement or default value.
        struct Frame
        {
            const Instr *ip;             // where it continues: saved when it calls, read when an error unwinds
            Reg *regs;
            Proto *proto;
            Value *ret;                  // where its result goes
            const ClassInfo *owner;      // the class that wrote the running method: what `private` and `super` refer to
            void *extra;                 // what `flags.kind` says
            uint32_t number;             // its place on its stack, from 1
            uint32_t argc;
            uint16_t segment;
            uint16_t depth;              // how many calls there are up to and including it
            bc::FrameFlags flags;

            ObjectData *constructing() const
            {
                return flags.kind == bc::FrameKind::Construct ? static_cast<ObjectData *>(extra) : nullptr;
            }
            bc::VarTable *vars() const { return flags.kind == bc::FrameKind::TopLevel ? static_cast<bc::VarTable *>(extra) : nullptr; }
            const SourceLocation *callLoc() const
            {
                return flags.kind == bc::FrameKind::HostCall ? static_cast<const SourceLocation *>(extra) : nullptr;
            }
        };

        struct UserFn
        {
            const FunctionDecl *decl = nullptr;
            Proto *proto = nullptr;
            // The same as `proto`, for the calls that were settled (CallF). A `func` in a block of the top level can declare
            // the name again as another function, which those calls know nothing about: then there is none for good.
            Proto *settled = nullptr;
            bool replaced = false;
        };

        struct Segment
        {
            std::unique_ptr<Reg[]> cells;
            size_t size = 0;
        };

        // One line of execution: the frames of the calls that are under way and the registers they use. The machine
        // works on the stack that is loaded into its own members (frameBlocks_ and what follows it); the stack of a
        // task that is set aside is kept here.
        struct Stack
        {
            std::vector<std::unique_ptr<Frame[]>> frameBlocks;
            Frame *top = nullptr;
            std::vector<Segment> segments;
            uint32_t curSeg = 0;
            Reg *segEnd = nullptr;
            size_t uncatchable = static_cast<size_t>(-1);
            uint32_t firstCells = kTaskSegmentCells;
            uint32_t frameShift = kTaskFrameShift;
        };

        // An async call that was started without `await`. It runs on a stack of its own, so it can be set aside while
        // it waits and taken up again. The main program is a task too (mainTask_): the one that is never started and
        // never finishes, and that runs on the machine's first stack.
        struct Task
        {
            enum class State : uint8_t
            {
                Queued,  // started by the program, not yet run
                Ready,   // can run as soon as the running task waits or ends
                Running,
                Waiting, // for another task, or for what a library function waits for
                Done,
                Failed
            };
            State state = State::Queued;
            bool detached = false; // the call was a statement of its own, so no Task value exists: its error ends the program
            bool pinned = false;   // waits inside a run of the loop that C++ started; only that run can take it up again
            bool woken = false;    // a pinned task: what it waited for has happened
            bool observed = false; // its error was handed to a task that awaited it
            bool socketOpen = false;

            const FunctionDecl *decl = nullptr;
            std::vector<Value> args;
            Value self; // the receiver of an async method
            const ClassInfo *owner = nullptr;
            Stack stack;

            std::vector<Value> result; // the one value, from when the task first runs (see ObjectData::held)
            std::exception_ptr error;

            // While it waits: where the value it waits for goes, the error to raise in it instead, and where it waits.
            Value *resumeSlot = nullptr;
            std::exception_ptr resumeError;
            const SourceLocation *waitLoc = nullptr;
            SourceRef waitSource;
            Task *awaiting = nullptr;
            std::unique_ptr<Wait> wait;
            std::multimap<Wait::Clock::time_point, Task *>::iterator timer;
            bool timed = false;

            std::vector<Task *> waiters; // the tasks that await this one
            std::shared_ptr<Task> keep;  // holds the task until it has finished, whether or not a Task value exists
            Task *prev = nullptr, *next = nullptr;
        };

        // How a field gets its value when an object is made. Most defaults are a literal, which needs no code run.
        struct FieldInit
        {
            enum Kind : uint8_t
            {
                Constant,
                NewList,
                NewMap,
                Thunk
            } kind = Constant;
            bool fits = false; // the value is known to be of the field's type
            Value constant;
            Proto *thunk = nullptr;
        };

        // What the machine keeps for a class once it has been used: how to fill a new object, and the compiled `init`.
        struct ClassRuntime
        {
            std::vector<FieldInit> inits;
            std::vector<Value> defaults; // every default is a literal of its field's type: a new object starts as a copy of these
            bool plain = false;
            bool hasConstantFields = false;
            Proto *init = nullptr;
        };

        friend class Checker;

        Config config_;
        bool running_ = false;
        bool last_ = false; // see run()
        // What the texts so far say about the names of the program, for the check.
        std::unordered_set<std::string> usedLibraries_;
        std::unordered_set<uint32_t> blockFunctions_;
        bool functionsLoadModules_ = false;
        // A build for the tests holds the check to its word. Without the check before a run, what it would have reported is
        // noted here, by syntax tree node, and an instruction of such a node that does its work is an internal error.
#ifdef CUFF_VM_CHECK
        static constexpr bool kHoldsCheck = true;
#else
        static constexpr bool kHoldsCheck = false;
#endif
        std::unordered_map<const void *, std::string> refused_; // with what is reported
        const void *runningNode_ = nullptr;

        static const void *guardOf(const void *node) { return static_cast<const char *>(node) + 1; }

        CUFF_NOINLINE void refusedWorks()
        {
            const auto at = runningNode_ ? refused_.find(runningNode_) : refused_.end();
            if (at != refused_.end())
                throw InternalEngineError("the check before the run refuses what works: " + at->second);
        }
        NativeTable hostNatives_;
        bc::VarTable globals_;
        bc::Compiler compiler_;
        NativeTable natives_;
        std::vector<UserFn> userById_;
        std::vector<uint32_t> programFunctions_; // see programFunctions()
        std::unordered_map<const void *, std::unique_ptr<Proto>> protos_; // by FunctionDecl, or FieldDecl for a default
        std::vector<std::unique_ptr<Proto>> retired_;
        std::vector<Proto *> snapshotProtos_;

        // The machine's stack. Frames and registers are kept in blocks that never move, so a pointer to either stays
        // good while something else (a native function that prints an object, a module being loaded) runs the loop
        // again on top of them.
        // A stack's frames come in blocks of 2^shift and its registers in segments that double. The program's own
        // stack starts with room for ordinary nesting. A task's starts small, because there can be thousands of
        // them and most are a call or two deep: four frames and 32 registers, about 1.4 KiB.
        static constexpr uint32_t kMainFrameShift = 5;
        static constexpr uint32_t kTaskFrameShift = 2;
        static constexpr uint32_t kFirstSegmentCells = 1024;
        static constexpr uint32_t kTaskSegmentCells = 32;
        static constexpr size_t kMaxSegmentCells = 64 * 1024;
        static constexpr size_t kNoFrame = static_cast<size_t>(-1);
        std::vector<std::unique_ptr<Frame[]>> frameBlocks_;
        Frame *top_ = nullptr; // the running frame
        size_t frameMask_ = (size_t(1) << kMainFrameShift) - 1; // frames in a block of the loaded stack, less one
        uint32_t frameShift_ = kMainFrameShift;
        std::vector<Segment> segments_;
        uint32_t curSeg_ = 0;
        Reg *segEnd_ = nullptr;
        size_t uncatchable_ = kNoFrame; // the frame whose own `or_else` must not catch the error in flight
        size_t loopStop_ = 0;           // the stopCount of the innermost runLoop that is running
        uint32_t firstCells_ = kFirstSegmentCells;

        std::vector<const NativeFn *> nativeById_;
        std::vector<const NativeFn *> freeNatives_; // those that a call by the name reaches: see callOther
        // A module has the variables of its top level to itself: its functions reach them with `global`, and the file that
        // uses it by its name.
        struct Module
        {
            std::unique_ptr<Program> program;
            bc::VarTable vars;
        };
        std::vector<std::unique_ptr<Module>> loadedModules_;
        std::unordered_map<std::string, bc::VarTable *> importedPaths_;
        std::unordered_map<const SourceText *, bc::VarTable *> moduleVars_; // by the text of the module
        std::string scriptDir_ = ".";
        std::filesystem::path moduleRoot_;
        std::vector<FilesystemGrant> fileGrants_;
        int moduleDepth_ = 0;

        // ---- classes -------------------------------------------------------------------------------------------
        // The registry belongs to this interpreter (there is no process-wide class table), indexed by name id like
        // userById_. A class is declared once in a program, whichever run or module declares it; only one of a module
        // that failed gives its name up (ClassInfo::abandoned).
        std::vector<Ref<ClassInfo>> classById_;
        std::vector<Ref<ClassInfo>> replacedClasses_; // kept, since compiled code may know a class by its address
        size_t classCount_ = 0;
        uint32_t classSerial_ = 0;
        Ref<ClassInfo> errorClass_;
        std::unique_ptr<Program> preludeProgram_;
        uint32_t initId_ = 0, toStrId_ = 0;

        struct BoundMethod
        {
            const MethodEntry *entry;
            uint32_t functionId;
        };
        std::unordered_map<uint32_t, std::vector<BoundMethod>> builtinMethods_;
        size_t errMessageIdx_ = 0, errCodeIdx_ = 0, errLineIdx_ = 0, errColumnIdx_ = 0, errHintIdx_ = 0, errTraceIdx_ = 0;

        // ---- tasks -----------------------------------------------------------------------------------------------
        Task mainTask_;
        Task *current_ = &mainTask_;      // the task whose stack is loaded
        std::deque<Task *> ready_;        // in the order they became able to run
        std::multimap<Wait::Clock::time_point, Task *> timers_; // every task with a Wait, by the time it must be looked at
        std::vector<Task *> socketWaits_; // the tasks whose Wait has a socket open
        std::deque<Task *> socketQueue_;  // the tasks whose Wait has not been given room for its socket yet
        std::vector<SocketWait> pollItems_;
        Task *liveHead_ = nullptr;        // every task that has not finished
        size_t liveTasks_ = 0;
        size_t waitingTasks_ = 0;         // those of them that have started and are set aside
        std::vector<std::shared_ptr<Task>> unobserved_; // failed tasks whose error no one has received yet
        std::vector<Stack> spareStacks_;
        std::unique_ptr<Wait> pendingWait_; // what the native function that just ran asked to wait for
        std::exception_ptr resumeError_;    // the error to raise in the task that is being taken up again
        bool suspend_ = false;              // the running task has to be set aside
        Ref<ClassInfo> taskClass_;

        static constexpr int kMaxCallDepth = limits::kMaxCallDepth;

        uintptr_t stackLimit_ = 0;
#if defined(__EMSCRIPTEN__)
        size_t nestedRuns_ = 0; // runs of the machine inside one another (tooDeeplyNested)
#endif
        uint64_t stepsLeft_ = UINT64_MAX; // counted down by every step; at 0 there is something to do (stepsRanOut)
        uint64_t stepsLater_ = 0;         // the rest of the limit: with a deadline, steps are taken a few at a time
        bool timed_ = false;
        std::chrono::steady_clock::time_point deadline_;

        // While a run is in progress, printing an object (print, f-strings, to_str) may have to run its `to_str`
        // method, which only this interpreter can do.
        struct DisplayHookScope
        {
            ObjectDisplayHook *previous;
            explicit DisplayHookScope(ObjectDisplayHook *hook) : previous(activeObjectDisplay()) { activeObjectDisplay() = hook; }
            ~DisplayHookScope() { activeObjectDisplay() = previous; }
        };

        struct WaitHookScope
        {
            WaitHook *previous;
            explicit WaitHookScope(WaitHook *hook) : previous(activeWaitHook()) { activeWaitHook() = hook; }
            ~WaitHookScope() { activeWaitHook() = previous; }
        };

        struct StackFloorScope
        {
            explicit StackFloorScope(uintptr_t floor) { stackFloor() = floor; }
            ~StackFloorScope() { stackFloor() = 0; }
        };

        struct RunningScope
        {
            bool &flag;
            explicit RunningScope(bool &f) : flag(f) { flag = true; }
            ~RunningScope() { flag = false; }
        };

        // Sets up what running code needs around it (how much stack it may use, the budgets, the way natives reach
        // this machine) and runs `body`. An error ends the run: tasks that have not finished must not run later, and
        // what an error that is not the program's own (out of memory) left on the machine is cleared.
        // A one-shot interpreter is simply discarded, but a shell keeps one alive across entries.
        void entered(CodeRef body)
        {
            if (running_)
                throw CuffRuntimeError(ErrorCode::UnsupportedOperation, "the engine is already running a program", noLocation(),
                                       "a function of the host that a script calls cannot run or call the same engine again");
            RunningScope runningScope(running_);
            const uintptr_t sp = stackPointer();
            const StackPlan plan = planStack(config_.stackBudgetBytes, availableStackBytes());
            stackLimit_ = sp > plan.soft ? sp - plan.soft : 0;
            compiler_.setStackLimit(stackLimit_);
            StackFloorScope floorScope(sp > plan.hard ? sp - plan.hard : 0);
            DisplayHookScope displayScope(this);
            WaitHookScope waitScope(this);
            CycleHeap::Scope cycleScope(&cycles_);
            cycles_.silence();
            stepsLater_ = config_.maxSteps ? config_.maxSteps : UINT64_MAX;
            timed_ = config_.timeoutMs != 0;
            takeSteps();
            if (timed_)
                deadline_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(config_.timeoutMs);
            cycles_.ringIfDue();
            try
            {
                body();
            }
            catch (...)
            {
                abandonTasks();
                unwindTo(0);
                throw;
            }
            if (cycles_.due())
                cycles_.collect();
        }

        static bool isIdentifier(const std::string &name)
        {
            if (name.empty() || !isAlpha(static_cast<unsigned char>(name[0])))
                return false;
            for (char c : name)
                if (!isAlphaNum(static_cast<unsigned char>(c)))
                    return false;
            return true;
        }

        // ---- budgets ---------------------------------------------------------------------------------------------

        // Checked wherever the engine is about to nest: before it runs the loop again from inside a native function,
        // a default value or a module.
        CUFF_ALWAYS_INLINE void guardNative(const SourceLocation &loc) const
        {
            if (stackPointer() < stackLimit_ || tooDeeplyNested())
                throwStackExhausted(loc);
        }

        // WebAssembly runs on the JavaScript engine's stack, which the stack pointer above does not measure and which
        // is far smaller: there, how many runs of the machine are inside one another is counted as well.
        bool tooDeeplyNested() const
        {
#if defined(__EMSCRIPTEN__)
            return nestedRuns_ >= limits::kMaxNestedRunsWasm;
#else
            return false;
#endif
        }

        [[noreturn]] CUFF_COLD static void throwStackExhausted(const SourceLocation &loc)
        {
            throw StackOverflowError("native stack budget exhausted — calls and blocks are nested too deeply", loc);
        }

        // The same check for work whose text is not that of the code that is running.
        void guardNative(const SourceLocation &loc, const SourceRef &source) const
        {
            if (stackPointer() >= stackLimit_ && !tooDeeplyNested())
                return;
            StackOverflowError e("native stack budget exhausted — calls and blocks are nested too deeply", loc);
            e.attachSource(source);
            throw e;
        }

        // One step of the budget: a pass of a loop, a call, an object made.
        CUFF_ALWAYS_INLINE void tick(const SourceLocation &loc)
        {
            if (CUFF_UNLIKELY(--stepsLeft_ == 0))
                stepsRanOut(loc);
        }

        void takeSteps()
        {
            stepsLeft_ = timed_ ? std::min<uint64_t>(stepsLater_, kStepsPerLook) : stepsLater_;
            stepsLater_ -= stepsLeft_;
        }
        static constexpr uint64_t kStepsPerLook = 1024; // the deadline is looked at once in so many steps

        // The count of steps came to its end: the program reached its limit, or it is time to look at the clock, or the
        // count had been borrowed to say that it is time to look for cycles (CycleHeap::ringAt).
        CUFF_COLD void stepsRanOut(const SourceLocation &loc)
        {
            if (cycles_.rang())
            {
                stepsLeft_ = cycles_.silence() - 1;
                if (stepsLeft_ != 0)
                {
                    cycles_.collect();
                    return;
                }
            }
            if (stepsLater_ != 0)
            {
                checkDeadline(loc);
                takeSteps();
                cycles_.ringIfDue();
                return;
            }
            budgetExceeded(ErrorCode::ExecutionStepLimit, "execution step limit (" + std::to_string(config_.maxSteps) + ") exceeded", loc);
        }

        CUFF_NOINLINE void checkDeadline(const SourceLocation &loc) const
        {
            if (std::chrono::steady_clock::now() > deadline_)
                budgetExceeded(ErrorCode::ExecutionTimeout, "execution time limit (" + std::to_string(config_.timeoutMs) + " ms) exceeded",
                               loc);
        }

        [[noreturn]] CUFF_COLD static void budgetExceeded(ErrorCode code, const std::string &msg, const SourceLocation &loc)
        {
            throw CuffRuntimeError(code, msg, loc);
        }

        [[noreturn]] CUFF_COLD static void throwSizeLimit(const char *what, const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::SizeLimitExceeded,
                                   std::string(what) + " exceeds the maximum allowed size", loc);
        }

        static void checkStringSize(size_t n, const SourceLocation &loc)
        {
            if (n > limits::kMaxStringBytes)
                throwSizeLimit("string", loc);
        }

        static void checkCollectionSize(size_t n, const SourceLocation &loc)
        {
            if (n > limits::kMaxCollectionItems)
                throwSizeLimit("collection", loc);
        }

        void initialize()
        {
            registerBuiltins(natives_);
            cycles_.setEnabled(config_.collectCycles);
            cycles_.ringAt(&stepsLeft_);
            runLoop(kTellMachineCode);
            mainTask_.state = Task::State::Running;
            segmentFor(0, kFirstSegmentCells);
            segEnd_ = segments_[0].cells.get() + segments_[0].size;
            initialIdsAndPrelude();
        }

        // ---- the built-in Error class ---------------------------------------------------------------------------
        // Written in the language itself and registered like any class of a program, so a program can build,
        // extend and raise it with nothing special in the evaluator but `fail` and `or_else as`.
        static const char *preludeSource()
        {
            return "class Task do:\n"
                   "    private func init() do:\n"
                   "    end\n"
                   "end\n"
                   "\n"
                   "class Error do:\n"
                   "    str message = \"\"\n"
                   "    str code = \"E7-001\"\n"
                   "    number line = 0\n"
                   "    number column = 0\n"
                   "    str hint = \"\"\n"
                   "    list backtrace = []\n"
                   "\n"
                   "    func init(str message = \"\") do:\n"
                   "        self.message = message\n"
                   "    end\n"
                   "\n"
                   "    pure func to_str() do:\n"
                   "        return f\"[{self.code}] {self.message}\"\n"
                   "    end\n"
                   "end\n";
        }

        CUFF_COLD void initialIdsAndPrelude()
        {
            initId_ = internName("init");
            toStrId_ = internName("to_str");
            for (const MethodEntry &e : methodTable())
                if (!*e.library || dlcInBuild(e.library)) // a library left out of the build has no methods
                    builtinMethods_[internName(e.method)].push_back({&e, internName(e.function)});

            preludeProgram_ = parseProgram(makeSourceRef(std::string(preludeSource()), "<built-in>"));
            registerClasses(*preludeProgram_);
            errorClass_ = classById_[internName("Error")];
            errorClass_->isBuiltin = true;
            taskClass_ = classById_[internName("Task")];
            taskClass_->isBuiltin = true;
            natives_["task_done"] = [this](Arguments &args, const SourceLocation &loc) -> Value
            {
                expectArgCount("task_done", args, 1, loc);
                const Task *task = taskOf(args[0]);
                if (!task)
                    throw TypeError("task_done() expects a task, got " + typeNameOf(args[0]), loc);
                return Value::makeBool(task->state == Task::State::Done || task->state == Task::State::Failed);
            };
            natives_["args"] = [this](Arguments &args, const SourceLocation &loc) -> Value
            {
                expectArgCount("args", args, 0, loc);
                auto list = makeRef<ValueList>();
                list->items.reserve(config_.arguments.size());
                for (const std::string &argument : config_.arguments)
                {
                    ensureStringSize(argument.size(), loc);
                    list->items.push_back(Value::makeStr(argument));
                }
                return Value::makeList(std::move(list));
            };
            classCount_ = 0; // the limit is on the classes a program declares
            errMessageIdx_ = errorClass_->fieldIndex.at(internName("message"));
            errCodeIdx_ = errorClass_->fieldIndex.at(internName("code"));
            errLineIdx_ = errorClass_->fieldIndex.at(internName("line"));
            errColumnIdx_ = errorClass_->fieldIndex.at(internName("column"));
            errHintIdx_ = errorClass_->fieldIndex.at(internName("hint"));
            errTraceIdx_ = errorClass_->fieldIndex.at(internName("backtrace"));
        }

        ClassInfo *findClass(uint32_t id) const
        {
            return id < classById_.size() ? classById_[id].get() : nullptr;
        }

        const Ref<ClassInfo> *classHandle(uint32_t id) const
        {
            if (id < classById_.size() && classById_[id])
                return &classById_[id];
            return nullptr;
        }

        [[noreturn]] CUFF_COLD static void throwClassError(ErrorCode code, const std::string &msg, const SourceLocation &loc,
                                                           const std::string &hint = "")
        {
            throw CuffRuntimeError(code, msg, loc, hint);
        }

        [[noreturn]] CUFF_COLD static void throwUnknownClass(const std::string &name, const SourceLocation &loc)
        {
            TypeKind kind;
            if (builtinTypeFromName(name, kind))
                throwClassError(ErrorCode::UnknownClass, "'" + name + "' is a type, not a class", loc,
                                "`isa` and `extends` take a class; `type_of(value) is \"" + name + "\"` tests for a type");
            if (!(name[0] >= 'A' && name[0] <= 'Z'))
                throwClassError(ErrorCode::UnknownClass, "unknown type '" + name + "'", loc, hintForWord(name) ? hintForWord(name) :
                                "the types are number, str, boolean, list, map, match, pattern, object, empty, any, and the classes, "
                                "whose names start with a capital letter");
            throwClassError(ErrorCode::UnknownClass, "unknown class '" + name + "'", loc,
                            "declare it with `class " + name + " do: ... end` at the top level of a file, and check the spelling");
        }

        // Declares every class of `program` before anything runs, so a class can be used above where it is written
        // and `extends` can name a class that comes later in the file.
        CUFF_COLD void registerClasses(const Program &program)
        {
            std::vector<const ClassDecl *> decls;
            for (const auto &s : program.statements)
                if (s->kind == StmtKind::ClassDecl)
                    decls.push_back(&s->apart<ClassDecl>());
            if (decls.empty())
                return;

            size_t added = 0;
            for (const ClassDecl *d : decls)
                if (!classHandle(d->nameId))
                    ++added;
            if (classCount_ + added > limits::kMaxClasses)
                throwClassError(ErrorCode::SizeLimitExceeded,
                                "too many classes (a program can declare at most " + std::to_string(limits::kMaxClasses) + ")",
                                decls.front()->loc);

            // Every name is looked at before any class is built, so a name that is taken declares nothing.
            std::unordered_map<uint32_t, size_t> inBatch;
            for (size_t i = 0; i < decls.size(); ++i)
            {
                const ClassDecl &d = *decls[i];
                checkClassName(d);
                if (!inBatch.emplace(d.nameId, i).second)
                    throwClassError(ErrorCode::ClassNameConflict, "class '" + d.name + "' is declared more than once", d.nameLoc,
                                    "give each class its own name");
                checkClassNameFree(d);
            }

            std::vector<uint8_t> state(decls.size(), 0); // of each: 0 not begun, 1 being built (its parent first), 2 built
            for (size_t i = 0; i < decls.size(); ++i)
                buildClass(decls, inBatch, state, i);
        }

        void checkClassName(const ClassDecl &d) const
        {
            if (d.name.empty() || d.name[0] < 'A' || d.name[0] > 'Z')
                throwClassError(ErrorCode::InvalidClassName, "class name '" + d.name + "' must start with an uppercase letter", d.nameLoc,
                                "for example: " + capitalizeAscii(d.name));
        }

        static std::string capitalizeAscii(std::string s)
        {
            if (!s.empty() && s[0] >= 'a' && s[0] <= 'z')
                s[0] = static_cast<char>(s[0] - 'a' + 'A');
            return s;
        }

        void checkClassNameFree(const ClassDecl &d) const
        {
            if (const ClassInfo *existing = findClass(d.nameId); existing && !existing->abandoned)
            {
                if (existing->isBuiltin)
                    throwClassError(ErrorCode::ClassNameConflict, "'" + d.name + "' is a built-in class and cannot be declared again", d.nameLoc,
                                    existing == taskClass_.get() ? std::string("choose another name")
                                                           : "choose another name, or extend it: class My" + d.name + " extends " + d.name + " do: ... end");
                throwClassError(ErrorCode::ClassNameConflict, "class '" + d.name + "' is already declared", d.nameLoc,
                                "give each class its own name");
            }
            if (findUser(d.nameId) || natives_.count(d.name))
                throwClassError(ErrorCode::ClassNameConflict,
                                "class '" + d.name + "' has the same name as a function", d.nameLoc,
                                "classes and functions share one namespace; rename one of them");
        }

        CUFF_COLD void buildClass(const std::vector<const ClassDecl *> &decls, const std::unordered_map<uint32_t, size_t> &inBatch,
                                  std::vector<uint8_t> &state, size_t index)
        {
            if (state[index] == 2)
                return;
            const ClassDecl &d = *decls[index];
            if (state[index] == 1)
                throwClassError(ErrorCode::InvalidInheritance,
                                "class '" + d.name + "' inherits from itself through its ancestors", d.nameLoc,
                                "follow the 'extends' chain: it must end at a class that has no parent");
            state[index] = 1;

            Ref<ClassInfo> parent;
            if (!d.parentName.empty())
            {
                if (d.parentNameId == d.nameId)
                    throwClassError(ErrorCode::InvalidInheritance, "class '" + d.name + "' cannot extend itself", d.parentLoc);
                auto it = inBatch.find(d.parentNameId);
                if (it != inBatch.end())
                {
                    buildClass(decls, inBatch, state, it->second);
                    parent = classById_[d.parentNameId];
                }
                else if (const auto *known = classHandle(d.parentNameId))
                {
                    // An object of a child of Task would be a Task that no call stands behind.
                    if (*known == taskClass_)
                        throwClassError(ErrorCode::InvalidInheritance, "'Task' cannot be extended", d.parentLoc,
                                        "a Task is what a call of an async function gives; keep one in a field instead");
                    parent = *known;
                }
                else if (findUser(d.parentNameId) || natives_.count(d.parentName))
                {
                    throwClassError(ErrorCode::InvalidInheritance, "'" + d.parentName + "' is a function, not a class", d.parentLoc,
                                    "only a class can be extended");
                }
                else
                {
                    throwUnknownClass(d.parentName, d.parentLoc);
                }
            }

            auto info = makeRef<ClassInfo>();
            info->name = d.name;
            info->serial = ++classSerial_;
            info->source = d.source;
            info->nameId = d.nameId;
            info->parent = parent;
            info->depth = parent ? parent->depth + 1 : 0;
            if (info->depth > limits::kMaxInheritanceDepth)
                throwClassError(ErrorCode::SizeLimitExceeded,
                                "class '" + d.name + "' is nested too deeply (a class may have at most " +
                                    std::to_string(limits::kMaxInheritanceDepth) + " ancestors)",
                                d.loc);
            if (parent)
            {
                parent->isExtended = true;
                info->fields = parent->fields;
                info->fieldIndex = parent->fieldIndex;
                info->methods = parent->methods;
            }

            std::unordered_set<uint32_t> own;
            for (const FieldDecl &f : d.fields)
            {
                if (own.count(f.nameId))
                    throwClassError(ErrorCode::DuplicateMember, "'" + f.name + "' is declared twice in class '" + d.name + "'", f.nameLoc);
                if (const auto *inherited = info->findField(f.nameId))
                    throwClassError(ErrorCode::DuplicateMember,
                                    "field '" + f.name + "' is already declared by parent class '" + inherited->declaredIn->name + "'",
                                    f.nameLoc, "a child class inherits its parent's fields; use that one");
                if (info->findMethod(f.nameId))
                    throwClassError(ErrorCode::DuplicateMember,
                                    "field '" + f.name + "' has the same name as a method that class '" + d.name + "' inherits", f.nameLoc,
                                    "a field and a method cannot share a name");
                if (f.isConstant && !isValidConstantName(f.name))
                    throw ConstantError(ErrorCode::InvalidConstantName,
                                        "constant name '" + f.name + "' must be written in ALL CAPS (uppercase letters, digits, underscores only)",
                                        f.nameLoc, "for example: " + upperAscii(f.name));
                own.insert(f.nameId);
                ClassInfo::Field field;
                field.name = f.name;
                field.nameId = f.nameId;
                field.isPrivate = f.isPrivate;
                field.isConstant = f.isConstant;
                field.declaredIn = info.get();
                field.decl = &f;
                field.typeKind = static_cast<uint8_t>(f.type.kind);
                info->fieldIndex[f.nameId] = static_cast<uint32_t>(info->fields.size());
                info->fields.push_back(std::move(field));
            }
            for (const auto &m : d.methods)
            {
                const FunctionDecl &decl = m->apart<FunctionDecl>();
                if (own.count(decl.nameId))
                    throwClassError(ErrorCode::DuplicateMember, "'" + decl.name + "' is declared twice in class '" + d.name + "'", decl.nameLoc);
                if (info->findField(decl.nameId))
                    throwClassError(ErrorCode::DuplicateMember,
                                    "method '" + decl.name + "' has the same name as a field of class '" + d.name + "'", decl.nameLoc,
                                    "a field and a method cannot share a name");
                own.insert(decl.nameId);
                info->methods[decl.nameId] = ClassInfo::Method{&decl, info.get()};
            }
            if (info->fields.size() + info->methods.size() > limits::kMaxClassMembers)
                throwClassError(ErrorCode::SizeLimitExceeded,
                                "class '" + d.name + "' has too many members (the most a class can have, counting inherited ones, is " +
                                    std::to_string(limits::kMaxClassMembers) + ")",
                                d.loc);
            info->init = info->findMethod(initId_);
            info->toStr = info->findMethod(toStrId_);

            if (d.nameId >= classById_.size())
                classById_.resize(d.nameId + 1);
            nameTaken(d.nameId);
            Ref<ClassInfo> &place = classById_[d.nameId];
            if (place)
                replacedClasses_.push_back(std::move(place));
            else
                ++classCount_;
            place = std::move(info);
            state[index] = 2;
        }

        // Throws the mistakes found in the statements of `program` from `from` on and in all its functions
        // (check/Checker.h). `missingModules`: it uses modules that have not been loaded.
        void check(const Program &program, bc::VarTable &vars, size_t from, bool missingModules = false);

        // The functions and classes of a text, before any of its statements runs, and the check of the text against
        // `vars`, the variables it runs with (null: later, or not at all). When one of them cannot be declared or the
        // check finds something, none is declared: the program is as it was, and the corrected text can be run.
        void declare(const Program &program, bc::VarTable *vars)
        {
            usedLibraries_.insert(program.libraries.begin(), program.libraries.end());
            blockFunctions_.insert(program.blockFunctions.begin(), program.blockFunctions.end());
            functionsLoadModules_ = functionsLoadModules_ || program.functionsLoadModules;
            std::vector<std::pair<uint32_t, UserFn>> before;
            const size_t replacedBefore = replacedClasses_.size();
            try
            {
                for (const auto &s : program.statements)
                    if (s->kind == StmtKind::FunctionDecl)
                    {
                        const FunctionDecl &decl = s->apart<FunctionDecl>();
                        before.emplace_back(decl.nameId, decl.nameId < userById_.size() ? userById_[decl.nameId] : UserFn{});
                        registerFunction(decl);
                    }
                registerClasses(program);
                if (vars)
                    check(program, *vars, 0);
            }
            catch (...)
            {
                for (auto it = before.rbegin(); it != before.rend(); ++it)
                    if (it->first < userById_.size())
                        userById_[it->first] = it->second;
                forEachClassOf(program, [this](Ref<ClassInfo> &cls)
                               {
                                   cls = nullptr;
                                   --classCount_;
                               });
                for (; replacedClasses_.size() > replacedBefore; replacedClasses_.pop_back(), ++classCount_)
                    classById_[replacedClasses_.back()->nameId] = replacedClasses_.back();
                throw;
            }
            if (moduleDepth_ == 0)
                for (const auto &entry : before)
                    programFunctions_.push_back(entry.first);
        }

        // Calls `use` with the place of each class that was declared by `program`.
        template <typename Use>
        CUFF_COLD void forEachClassOf(const Program &program, Use &&use)
        {
            for (const auto &s : program.statements)
                if (s->kind == StmtKind::ClassDecl)
                    if (const uint32_t id = s->apart<ClassDecl>().nameId; findClass(id) && findClass(id)->source == program.source)
                        use(classById_[id]);
        }

        // ---- functions -------------------------------------------------------------------------------------------

        void registerFunction(const FunctionDecl &decl)
        {
            nameTaken(decl.nameId);
            if (findClass(decl.nameId))
                throwClassError(ErrorCode::ClassNameConflict, "function '" + decl.name + "' has the same name as a class", decl.loc,
                                "classes and functions share one namespace; rename one of them");
            if (decl.nameId >= userById_.size())
                userById_.resize(decl.nameId + 1);
            UserFn &fn = userById_[decl.nameId];
            const bool replaced = fn.replaced || (fn.decl && fn.decl != &decl);
            fn = UserFn{&decl, nullptr, nullptr, replaced};
        }

        const FunctionDecl *findUser(uint32_t id) const
        {
            return id < userById_.size() ? userById_[id].decl : nullptr;
        }

    public:
        // The functions that the texts run so far declared at their top level (a module's are not among them), and
        // whether the program has a declared variable of its top level by a name.
        const std::vector<uint32_t> &programFunctions() const { return programFunctions_; }
        bool declaresVariable(uint32_t id) const { return globals_.isDeclared(id); }

        // The names of the modules that those texts have loaded.
        std::vector<uint32_t> moduleNames() const
        {
            std::vector<uint32_t> names;
            for (const bc::VarTable::Module &m : globals_.modules)
                if (m.vars)
                    names.push_back(m.nameId);
            return names;
        }

    private:

        // The variables of the top level that a text is written under.
        bc::VarTable &homeOf(const SourceRef &source)
        {
            const auto it = moduleVars_.find(source.get());
            return it == moduleVars_.end() ? globals_ : *it->second;
        }

        // The compiled form of a function or method, made the first time it is called.
        CUFF_NOINLINE Proto *protoOf(const FunctionDecl &decl)
        {
            std::unique_ptr<Proto> &slot = protos_[&decl];
            if (!slot)
                slot = std::make_unique<Proto>();
            if (!slot->ready)
            {
                compiler_.compileFunction(decl, homeOf(decl.source), *slot);
                if (CUFF_UNLIKELY(config_.onCompiled != nullptr))
                    config_.onCompiled(*slot);
                if (slot->usesSnapshot)
                    snapshotProtos_.push_back(slot.get());
            }
            return slot.get();
        }

        // A function that bridges a variable of the program is compiled against what that variable is declared as
        // (Compiler::globalHere). When the top level declares such a variable again as something else, or for the
        // first time, those functions are compiled again at their next call.
        CUFF_NOINLINE void snapshotsChanged()
        {
            for (Proto *p : snapshotProtos_)
            {
                p->ready = false;
                if (top_ || liveTasks_ != 0)
                    retireIfRunning(p);
            }
            snapshotProtos_.clear();
        }

        static bool runsOn(const std::vector<std::unique_ptr<Frame[]>> &blocks, const Frame *top, uint32_t shift, const Proto *p)
        {
            const size_t count = top ? top->number : 0;
            const size_t mask = (size_t(1) << shift) - 1;
            for (size_t k = 0; k < count; ++k)
                if (blocks[k >> shift][k & mask].proto == p)
                    return true;
            return false;
        }

        // Code that is running is never compiled over: it is kept until the calls that run it have returned. Those
        // calls are on the loaded stack (a module that a running function loads) or on the stack of a task that is
        // set aside.
        void retireIfRunning(Proto *p)
        {
            const Stack &main = mainTask_.stack;
            bool running = runsOn(frameBlocks_, top_, frameShift_, p) ||
                           (current_ != &mainTask_ && runsOn(main.frameBlocks, main.top, main.frameShift, p));
            for (const Task *task = liveHead_; task && !running; task = task->next)
                running = task != current_ && runsOn(task->stack.frameBlocks, task->stack.top, task->stack.frameShift, p);
            if (!running)
                return;
            auto it = protos_.find(p->decl);
            if (it != protos_.end() && it->second.get() == p)
            {
                retired_.push_back(std::move(it->second));
                protos_.erase(it);
            }
        }

        // Declares a variable of a top level, or declares it again.
        CUFF_ALWAYS_INLINE void setSlotMeta(Reg &slot, uint32_t meta)
        {
            const uint32_t old = slot.meta();
            if (CUFF_UNLIKELY(old & bc::kMetaWatched) && ((old ^ meta) & bc::kMetaAttrs))
            {
                slot.meta() = meta;
                snapshotsChanged();
                return;
            }
            slot.meta() = meta | (old & bc::kMetaWatched);
        }

        CUFF_ALWAYS_INLINE const NativeFn *findNative(const std::string &name, uint32_t id)
        {
            if (CUFF_LIKELY(id < nativeById_.size() && nativeById_[id]))
                return nativeById_[id];
            return findNativeByName(name, id);
        }

        CUFF_NOINLINE const NativeFn *findNativeByName(const std::string &name, uint32_t id)
        {
            auto it = natives_.find(name);
            if (it == natives_.end())
                return nullptr;
            if (id >= nativeById_.size())
                nativeById_.resize(id + 1, nullptr);
            nativeById_[id] = &it->second;
            return &it->second;
        }

        [[noreturn]] CUFF_COLD static void throwNestedFunction(const FunctionDecl &decl)
        {
            throw CuffRuntimeError(ErrorCode::NestedFunctionNotSupported,
                                   "nested function definitions are not supported ('" + decl.name + "' is defined inside another function)",
                                   decl.loc, "move '" + decl.name + "' to the top level");
        }

        [[noreturn]] CUFF_COLD static void throwReturnValueOutsideFunction(const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::UnsupportedOperation,
                                   "'return' with a value can only be used inside a function",
                                   loc, "at the top level, show a value with print(...)");
        }

        static bool isValidConstantName(const std::string &name)
        {
            bool hasUpper = false;
            for (char c : name)
            {
                if (c >= 'a' && c <= 'z')
                    return false;
                if (c >= 'A' && c <= 'Z')
                    hasUpper = true;
            }
            return hasUpper;
        }

        [[noreturn]] CUFF_COLD static void throwDeclarationMismatch(const std::string &typeName, const Value &v, const std::string &name,
                                                                    const SourceLocation &loc, const char *what)
        {
            throw CuffRuntimeError(ErrorCode::DeclarationTypeMismatch,
                                   "cannot assign " + withArticle(v, " value") + " to " + typeName + " " + what + " '" + name + "'",
                                   loc, "a variable keeps the type it was declared with (" + typeName + "); use 'any' for a variable that holds different types");
        }

        // Whether a value satisfies a type: a built-in kind, or the class named by `classNameId`, whose objects and those
        // of its subclasses it accepts. `empty` satisfies `empty` and `any` only.
        bool acceptsType(TypeKind kind, uint32_t classNameId, const Value &v)
        {
            switch (kind)
            {
            case TypeKind::Any:
                return true;
            case TypeKind::Empty:
                return v.isEmpty();
            case TypeKind::Number:
                return v.isNumber();
            case TypeKind::Str:
                return v.isStr();
            case TypeKind::Boolean:
                return v.isBool();
            case TypeKind::List:
                return v.isList();
            case TypeKind::Map:
                return v.isMap();
            case TypeKind::Match:
                return v.isMatch();
            case TypeKind::Pattern:
                return v.isPattern();
            case TypeKind::Object:
                return v.isObject();
            case TypeKind::Class:
            {
                const ClassInfo *cls = findClass(classNameId);
                return cls && v.isObject() && v.asObject()->cls->isSubclassOf(cls);
            }
            }
            return true;
        }

        bool typeAccepts(const TypeSpec &type, const Value &v, const SourceLocation &loc)
        {
            if (type.kind == TypeKind::Class && !findClass(type.classNameId))
                throwUnknownClass(type.className, loc);
            return acceptsType(type.kind, type.classNameId, v);
        }

        void checkDeclaredType(const TypeSpec &type, const Value &v, const std::string &name, const SourceLocation &loc,
                               const char *what = "variable")
        {
            if (type.kind == TypeKind::Any)
                return;
            if (!typeAccepts(type, v, loc))
                throwDeclarationMismatch(type.name(), v, name, loc, what);
        }

        static std::string upperAscii(const std::string &s)
        {
            std::string out = s;
            for (char &c : out)
                c = ascii::upper(c);
            return out;
        }

        [[noreturn]] CUFF_COLD static void throwConstantValue(const Value &v, const SourceLocation &loc)
        {
            const std::string type = typeNameOf(v);
            throw ConstantError(ErrorCode::ConstantReassignment,
                                "cannot change this " + type + ": it belongs to a constant, which is read-only under every name", loc,
                                "make a copy to change: `" + type + " mine = copy(...)`");
        }

        // Before anything in a list, a map or an object is changed (see setConstant).
        CUFF_ALWAYS_INLINE static void checkMayChange(const Counted &c, const Value &v, const SourceLocation &loc)
        {
            if (CUFF_UNLIKELY(c.constant))
                throwConstantValue(v, loc);
        }

        [[noreturn]] CUFF_COLD static void throwPureGlobalAccess(const std::string &name, const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::PureFunctionGlobalAccess,
                                   "cannot access global variable '" + name + "' from inside a pure function", loc,
                                   "remove the 'pure' keyword to allow this");
        }

        [[noreturn]] CUFF_COLD static void throwPureFieldWrite(const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::PureFunctionFieldWrite,
                                   "a pure function cannot change a field", loc,
                                   "remove the 'pure' keyword to allow this");
        }

        [[noreturn]] CUFF_COLD static void throwNotAnObject(const std::string &name, const Value &v, const SourceLocation &loc)
        {
            const std::vector<MethodEntry> &methods = methodTable();
            const bool isMethod = std::any_of(methods.begin(), methods.end(), [&](const MethodEntry &m) { return name == m.method && (m.receivers & receiverBit(v.type())); });
            throw CuffRuntimeError(ErrorCode::NotAnObject, "cannot read '." + name + "' of " + withArticle(v, " value") + ": it is not an object", loc,
                                   isMethod    ? "a method is called with parentheses: `." + name + "(...)`"
                                   : v.isMap() ? "an entry of a map is read as `m[\"" + name + "\"]`"
                                               : std::string("only objects made from a class have fields and methods"));
        }

        // The public members of a class, for the hint of an unknown-member error.
        static std::string publicMembers(const ClassInfo &cls)
        {
            std::string fields, methods;
            for (const auto &f : cls.fields)
                if (!f.isPrivate)
                    fields += (fields.empty() ? "" : ", ") + f.name;
            std::vector<std::string> names;
            for (const auto &kv : cls.methods)
                if (!kv.second.decl->isPrivate && kv.second.decl->name != "init")
                    names.push_back(kv.second.decl->name);
            std::sort(names.begin(), names.end());
            for (const auto &n : names)
                methods += (methods.empty() ? "" : ", ") + n + "()";
            std::string out;
            if (!fields.empty())
                out += "fields: " + fields;
            if (!methods.empty())
                out += std::string(out.empty() ? "" : "; ") + "methods: " + methods;
            return out.empty() ? "the class has no public members" : out;
        }

        // `obj.name` where the class has no such field (or the name is a method).
        [[noreturn]] CUFF_COLD static void throwNoField(const ClassInfo &cls, const std::string &name, uint32_t id,
                                                        const SourceLocation &loc)
        {
            if (cls.findMethod(id))
                throw CuffRuntimeError(ErrorCode::MethodNotCalled,
                                       "'" + name + "' is a method of '" + cls.name + "', not a field", loc,
                                       "call it with parentheses: " + name + "(...)");
            throw CuffRuntimeError(ErrorCode::UnknownMember, "class '" + cls.name + "' has no field '" + name + "'", loc,
                                   publicMembers(cls));
        }

        // `obj.name(...)` where the class has no such method (or the name is a field).
        [[noreturn]] CUFF_COLD static void throwNoMethod(const ClassInfo &cls, const std::string &name, uint32_t id,
                                                         const SourceLocation &loc)
        {
            if (cls.findField(id))
                throw CuffRuntimeError(ErrorCode::MethodNotCalled,
                                       "'" + name + "' is a field of '" + cls.name + "', not a method", loc,
                                       "read it without parentheses: obj." + name);
            throw CuffRuntimeError(ErrorCode::UnknownMember, "class '" + cls.name + "' has no method '" + name + "'", loc,
                                   publicMembers(cls));
        }

        [[noreturn]] CUFF_COLD static void throwPrivate(const ClassInfo &declaredIn, const std::string &name, const char *kind,
                                                        const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::PrivateMemberAccess,
                                   std::string("'") + name + "' is a private " + kind + " of '" + declaredIn.name + "'", loc,
                                   "it can only be used inside the methods of " + declaredIn.name + " itself");
        }

        // A built-in type's TypeKind is one more than the ValueType of the values it accepts, so the test for one is
        // a comparison.
        static_assert(static_cast<int>(TypeKind::Empty) == static_cast<int>(ValueType::Empty) + 1 &&
                          static_cast<int>(TypeKind::Number) == static_cast<int>(ValueType::Number) + 1 &&
                          static_cast<int>(TypeKind::Str) == static_cast<int>(ValueType::Str) + 1 &&
                          static_cast<int>(TypeKind::Boolean) == static_cast<int>(ValueType::Boolean) + 1 &&
                          static_cast<int>(TypeKind::List) == static_cast<int>(ValueType::List) + 1 &&
                          static_cast<int>(TypeKind::Map) == static_cast<int>(ValueType::Map) + 1 &&
                          static_cast<int>(TypeKind::Match) == static_cast<int>(ValueType::Match) + 1 &&
                          static_cast<int>(TypeKind::Pattern) == static_cast<int>(ValueType::Pattern) + 1 &&
                          static_cast<int>(TypeKind::Object) == static_cast<int>(ValueType::Object) + 1 &&
                          static_cast<uint32_t>(TypeKind::Class) < bc::kClassTypeBase,
                      "TypeKind and ValueType must stay in step");

        CUFF_ALWAYS_INLINE static bool isKind(const Value &v, uint32_t kind)
        {
            return static_cast<uint32_t>(v.type()) + 1 == kind;
        }

        // Whether `v` is an object of the very class that a name stands for at this moment: how a class type is
        // usually met, and settled without walking the object's ancestors.
        CUFF_ALWAYS_INLINE bool isExactly(const Value &v, uint32_t classNameId) const
        {
            return v.isObject() && classNameId < classById_.size() && classById_[classNameId].get() == v.asObject()->cls.get();
        }

        CUFF_NOINLINE bool fitsClass(uint32_t classNameId, const Value &v)
        {
            return isExactly(v, classNameId) || acceptsType(TypeKind::Class, classNameId, v);
        }

        // `type` is a declared type as a variable's meta holds it: 0 for `any`, a TypeKind, or a class.
        CUFF_ALWAYS_INLINE bool fits(uint32_t type, const Value &v)
        {
            if (type == 0 || isKind(v, type))
                return true;
            return type >= bc::kClassTypeBase && fitsClass(type - bc::kClassTypeBase, v);
        }

// `moved`: `src` is a temporary that ends here.
#define CUFF_TAKE(dst, src, moved)                                                                                     \
    do                                                                                                                 \
    {                                                                                                                  \
        if (moved)                                                                                                     \
            (dst).take(src);                                                                                           \
        else                                                                                                           \
            (dst).put(src);                                                                                            \
    } while (0)

        // An assignment keeps a variable to the type it was declared with.
        CUFF_ALWAYS_INLINE void checkAssigned(uint32_t type, const Value &v, const std::string &name, const SourceLocation &loc)
        {
            if (CUFF_UNLIKELY(!fits(type, v)))
                throwAssignedMismatch(type, v, name, loc);
        }

        [[noreturn]] CUFF_NOINLINE void throwAssignedMismatch(uint32_t type, const Value &v, const std::string &name,
                                                              const SourceLocation &loc)
        {
            TypeSpec spec;
            if (type >= bc::kClassTypeBase)
            {
                spec.kind = TypeKind::Class;
                const ClassInfo *cls = findClass(type - bc::kClassTypeBase);
                spec.className = cls ? cls->name : "?";
            }
            else
            {
                spec.kind = static_cast<TypeKind>(type);
            }
            throwDeclarationMismatch(spec.name(), v, name, loc, "variable");
        }

        [[noreturn]] CUFF_COLD static void throwConstantName(const std::string &name, const SourceLocation &loc)
        {
            throw ConstantError(ErrorCode::InvalidConstantName,
                                "constant name '" + name + "' must be written in ALL CAPS (uppercase letters, digits, underscores only)", loc,
                                "for example: " + upperAscii(name));
        }

        // The checks of a declaration that could not be settled when it was compiled.
        CUFF_NOINLINE void checkDeclaration(const DeclarationStmt &decl, const Value &v)
        {
            if (decl.type.kind == TypeKind::Class)
            {
                if (isExactly(v, decl.type.classNameId))
                    return;
                if (!findClass(decl.type.classNameId))
                    throwUnknownClass(decl.type.className, decl.type.loc);
            }
            checkDeclaredType(decl.type, v, decl.name, decl.nameLoc);
        }

        static std::string displayText(const Value &v) { return v.isStr() ? v.asStr() : v.toDisplayString(); }

        // The Error object a handler receives for an error that was raised while the program ran. An error the program
        // raised itself with `fail` is handed back as the very object that was raised.
        Value makeErrorValue(const CuffError &e)
        {
            if (const auto *raised = dynamic_cast<const ProgramError *>(&e))
                return raised->payload;
            auto obj = makeRef<ObjectData>();
            obj->cls = errorClass_;
            obj->fields.resize(errorClass_->fields.size());
            obj->fields[errMessageIdx_] = Value::makeStr(e.message);
            obj->fields[errCodeIdx_] = Value::makeStr(errorCodeTag(e.code));
            obj->fields[errLineIdx_] = Value::makeNumber(e.location.line);
            obj->fields[errColumnIdx_] = Value::makeNumber(e.location.column);
            obj->fields[errHintIdx_] = Value::makeStr(e.hint);
            obj->fields[errTraceIdx_] = traceValue(e);
            obj->origin = std::make_shared<CuffError>(e);
            return Value::makeObject(std::move(obj));
        }

        // An error's backtrace as the program sees it (Error.backtrace): a list of maps, innermost first, each with
        // the function ("" at a top level), the file ("" for the program itself), the line and column, and how many
        // times more the same call follows it (`repeated`).
        Value traceValue(const CuffError &e)
        {
            auto list = makeRef<ValueList>();
            for (const TraceEntry *t : e.traceEntries())
            {
                auto m = makeRef<ValueMap>();
                m->set("function", Value::makeStr(t->function));
                m->set("file", Value::makeStr(t->source ? t->source->name : std::string()));
                m->set("line", Value::makeNumber(t->location.line));
                m->set("column", Value::makeNumber(t->location.column));
                m->set("repeated", Value::makeNumber(t->repeated));
                list->items.push_back(Value::makeMap(std::move(m)));
            }
            return Value::makeList(std::move(list));
        }

        Value newErrorValue(const std::string &message)
        {
            auto obj = makeRef<ObjectData>();
            obj->cls = errorClass_;
            obj->fields.resize(errorClass_->fields.size());
            obj->fields[errMessageIdx_] = Value::makeStr(message);
            obj->fields[errCodeIdx_] = Value::makeStr("E7-001");
            obj->fields[errLineIdx_] = Value::makeNumber(0);
            obj->fields[errColumnIdx_] = Value::makeNumber(0);
            obj->fields[errHintIdx_] = Value::makeStr(std::string());
            obj->fields[errTraceIdx_] = Value::makeList(makeRef<ValueList>());
            return Value::makeObject(std::move(obj));
        }

        // `owner`: the class of the method that made the call, if one did.
        [[noreturn]] CUFF_COLD static void throwUndefinedFunction(const std::string &name, const SourceLocation &loc, const ClassInfo *owner = nullptr)
        {
            std::string hint = "check the spelling; the functions of a module are there after its `use`";
            if (owner && owner->findMethod(internName(name)))
                hint = "a method of the same object is called as `self." + name + "(...)`";
            else
                hint = nameHint(name, hint);
            throw UndefinedFunctionError("undefined function '" + name + "'", loc, hint);
        }

        // For a function that is not there: one of a library, one that ends in the name (`max` for math_max), or what
        // CuffScript has in place of a word of another language.
        CUFF_COLD static std::string nameHint(const std::string &name, const std::string &otherwise)
        {
            if (const Signature *s = signatureOf(name.c_str()); s && dlcInBuild(s->library))
                return needsLibrary(s->library);
            if (const char *word = name == "double" ? nullptr : hintForWord(name)) // a likely name for a function
                return word;
            std::string like;
            for (const Signature &s : kSignatures)
            {
                const std::string full = s.name;
                const size_t tail = full.size() - std::min(full.size(), name.size());
                if (tail != 0 && full.compare(tail, name.size(), name) == 0 && full[tail - 1] == '_' && (*s.library == 0 || dlcInBuild(s.library)))
                    like += (like.empty() ? "`" : " or `") + full + (*s.library ? "` of DLC:" + std::string(s.library) : "`");
            }
            return like.empty() ? otherwise : "did you mean " + like + "?";
        }

        static std::string needsLibrary(const std::string &library) { return "it comes from a library: add 'use DLC:" + library + "'"; }

        [[noreturn]] CUFF_COLD static void throwNotCallable(const std::string &name, const Value &v, const SourceLocation &loc)
        {
            throw UndefinedFunctionError("'" + name + "' is " + withArticle(v) + ", not a function",
                                         loc, "did you mean to call a different name, or use '" + name + "' as a value instead?");
        }

        // Where the value an error is about was written: the start of its expression, or `loc` without one.
        CUFF_COLD static const SourceLocation &whereIs(const Expr *e, const SourceLocation &loc)
        {
            return e ? startOf(*e) : loc;
        }

        // Throws `e`, an error about a value written in the program: reported where `at` begins, or without `at` (an
        // index or a slice the machine works out) tagged with which of the bracketed values it is about
        // (CuffError::argument), for handleError to move it there. So the machine's own calls pass nothing for it.
        template <typename E>
        [[noreturn]] CUFF_COLD static void raiseAbout(E e, const Expr *at, int part)
        {
            if (at)
                e.relocate(startOf(*at));
            else
                e.argument = part;
            throw e;
        }

        static long long expectWholeNumber(double d, const char *what, const SourceLocation &loc, const Expr *at = nullptr, int part = 0)
        {
            if (CUFF_UNLIKELY(!(std::fabs(d) <= kExactLimit) || d != std::floor(d)))
                throwNotWhole(d, what, loc, at, part);
            return static_cast<long long>(d);
        }

        static constexpr double kExactLimit = 9007199254740992.0;

        [[noreturn]] CUFF_COLD static void throwNotWhole(double d, const char *what, const SourceLocation &loc, const Expr *at, int part)
        {
            if (d != std::floor(d))
                raiseAbout(CuffRuntimeError(ErrorCode::FractionalIndex,
                                       std::string(what) + " must be a whole number, got " + formatCuffNumber(d),
                                       loc,
#ifndef CUFF_EXCLUDE_DLC_MATH
                                       "round it explicitly first (DLC:math's round/floor/ceil)"),
#else
                                       "make it a whole number first"),
#endif
                           at, part);
            raiseAbout(CuffRuntimeError(ErrorCode::InvalidArgumentValue,
                                        std::string(what) + " is outside the supported range (+/-9007199254740992), got " + formatCuffNumber(d),
                                        loc),
                       at, part);
        }

        static size_t resolveIndex1Based(long long idx, size_t length, const SourceLocation &loc, const Expr *at = nullptr, int part = 0)
        {
            const long long real = idx > 0 ? idx - 1 : static_cast<long long>(length) + idx;
            if (CUFF_UNLIKELY(idx == 0 || real < 0 || static_cast<unsigned long long>(real) >= length))
                throwNoSuchIndex(idx, length, loc, at, part);
            return static_cast<size_t>(real);
        }

        [[noreturn]] CUFF_COLD static void throwNoSuchIndex(long long idx, size_t length, const SourceLocation &loc, const Expr *at, int part)
        {
            if (idx == 0)
                raiseAbout(IndexError(ErrorCode::ZeroIndexAccess,
                                      "index 0 does not exist — CuffScript indexing starts at 1", loc,
                                      "use 1 for the first element, or -1 for the last"),
                           at, part);
            raiseAbout(IndexError(ErrorCode::IndexOutOfRange,
                                  "index " + std::to_string(idx) + " is out of range (length " + std::to_string(length) + ")", loc),
                       at, part);
        }

        // The item a number counted from the front names, or null when finding it takes more than that.
        CUFF_ALWAYS_INLINE static Value *itemAt(ValueList &list, double d)
        {
            if (!(d >= 1.0 && d <= static_cast<double>(list.items.size())))
                return nullptr;
            const size_t at = static_cast<size_t>(d);
            return static_cast<double>(at) == d ? &list.items[at - 1] : nullptr;
        }

        // `at` is the index's expression, where an error about the index is reported; `loc`, the `[`, is for one about
        // what is indexed.
        Value indexInto(const Value &target, const Value &indexVal, const SourceLocation &loc, const Expr *at = nullptr)
        {
            if (target.isList())
            {
                if (!indexVal.isNumber())
                    raiseAbout(TypeError("list index must be a number (1-based)", loc), at, 1);
                size_t real = resolveIndex1Based(expectWholeNumber(indexVal.asNumber(), "list index", loc, at, 1), target.asList()->items.size(), loc, at, 1);
                return target.asList()->items[real];
            }
            if (target.isStr())
            {
                if (!indexVal.isNumber())
                    raiseAbout(TypeError("str index must be a number (1-based)", loc), at, 1);
                const StrData &sd = target.asStrData();
                size_t cp = resolveIndex1Based(expectWholeNumber(indexVal.asNumber(), "str index", loc, at, 1), sd.codepoints(), loc, at, 1);
                if (sd.ascii())
                    return Value::makeChar(static_cast<unsigned char>(sd.text()[cp]));
                size_t from = sd.offsetOf(cp);
                size_t to = sd.offsetOf(cp + 1);
                return Value::makeStr(sd.text().substr(from, to - from));
            }
            if (target.isMap())
            {
                if (!indexVal.isStr())
                    raiseAbout(TypeError("map keys are strings — cannot index with " + withArticle(indexVal), loc), at, 1);
                const Value *v = target.asMap()->get(indexVal.asStrData());
                if (!v)
                    raiseAbout(KeyError("key " + utf8::quoted(indexVal.asStr()) + " does not exist in this map", loc), at, 1);
                return *v;
            }
            if (target.isMatch())
            {
                const auto &m = target.asMatch();
                if (indexVal.isNumber())
                {
                    size_t real = resolveIndex1Based(expectWholeNumber(indexVal.asNumber(), "capture index", loc, at, 1), m->positional.size(), loc, at, 1);
                    return Value::makeStr(m->positional[real]);
                }
                if (indexVal.isStr())
                {
                    auto it = m->named.find(indexVal.asStr());
                    if (it == m->named.end())
                        raiseAbout(KeyError("named capture " + utf8::quoted(indexVal.asStr()) + " does not exist in this match result", loc), at, 1);
                    return Value::makeStr(it->second);
                }
                raiseAbout(TypeError("a match result's index must be a number (positional) or str (named capture)", loc), at, 1);
            }
            throw TypeError("cannot index into " + withArticle(target, " value"), loc);
        }

        // target[index] into `out`, for what is not an item of a list: first what a program does often.
        CUFF_NOINLINE void indexOther(Value &out, const Value &target, const Value &index, const SourceLocation &loc)
        {
            if (target.isStr() && index.isNumber())
            {
                const StrData &sd = target.asStrData();
                const double d = index.asNumber();
                if (sd.ascii() && d >= 1.0 && d <= static_cast<double>(sd.text().size()))
                {
                    const size_t at = static_cast<size_t>(d);
                    if (static_cast<double>(at) == d)
                    {
                        out = Value::makeStr(cycles_.asciiText(static_cast<unsigned char>(sd.text()[at - 1])));
                        return;
                    }
                }
            }
            else if (target.isMap() && index.isStr())
            {
                if (const Value *v = target.asMap()->get(index.asStrData()))
                {
                    out.put(*v);
                    return;
                }
            }
            Value v = indexInto(target, index, loc);
            out = std::move(v);
        }

        // target[first][second], one step after the other.
        CUFF_NOINLINE void indexTwice(Value &out, const Value &target, const Value &first, const Value &second, const IndexAccess &node)
        {
            const IndexAccess &inner = *std::get_if<IndexAccess>(&node.target->data);
            const Value row = indexInto(target, first, inner.loc, inner.index.get());
            Value v = indexInto(row, second, node.loc, node.index.get());
            out = std::move(v);
        }

        // `from` and `to` are the bounds' expressions, where an error about one of them is reported.
        Value sliceInto(const Value &target, const Value &startVal, const Value &endVal, const SourceLocation &loc,
                        const Expr *from = nullptr, const Expr *to = nullptr)
        {
            if (!startVal.isNumber() || !endVal.isNumber())
                raiseAbout(TypeError("slice bounds must be numbers", loc), startVal.isNumber() ? to : from, startVal.isNumber() ? 2 : 1);
            long long s = expectWholeNumber(startVal.asNumber(), "slice start", loc, from, 1);
            long long e = expectWholeNumber(endVal.asNumber(), "slice end", loc, to, 2);

            if (target.isList())
            {
                size_t n = target.asList()->items.size();
                size_t rs = resolveIndex1Based(s, n, loc, from, 1);
                size_t re = resolveIndex1Based(e, n, loc, to, 2);
                auto result = makeRef<ValueList>();
                if (rs <= re)
                {
                    const auto &src = target.asList()->items;
                    result->items.assign(src.begin() + static_cast<std::ptrdiff_t>(rs), src.begin() + static_cast<std::ptrdiff_t>(re) + 1);
                }
                return Value::makeList(result);
            }
            if (target.isStr())
            {
                const StrData &sd = target.asStrData();
                size_t n = sd.codepoints();
                size_t rs = resolveIndex1Based(s, n, loc, from, 1);
                size_t re = resolveIndex1Based(e, n, loc, to, 2);
                if (rs > re)
                    return Value::makeStr(std::string());
                const size_t first = sd.offsetOf(rs);
                const size_t end = sd.offsetOf(re + 1);
                return Value::makeStr(sd.text().substr(first, end - first));
            }
            throw TypeError("cannot slice " + withArticle(target, " value"), loc);
        }

        CUFF_NOINLINE Value evalBinaryOpSlow(const BinaryOp &b, const Value &l, const Value &r)
        {
            switch (b.op)
            {
            case BinOp::Add:
                if (l.isStr() && r.isStr())
                {
                    const std::string &a = l.asStr();
                    const std::string &c = r.asStr();
                    checkStringSize(a.size() + c.size(), b.loc);
                    if (c.empty())
                        return l;
                    if (a.empty())
                        return r;
                    std::string out;
                    out.reserve(a.size() + c.size());
                    out += a;
                    out += c;
                    return Value::makeStr(std::move(out));
                }
                if (l.isList() && r.isList())
                {
                    const auto &la = l.asList()->items;
                    const auto &lb = r.asList()->items;
                    checkCollectionSize(la.size() + lb.size(), b.loc);
                    auto out = makeRef<ValueList>();
                    out->items.reserve(la.size() + lb.size());
                    out->items.insert(out->items.end(), la.begin(), la.end());
                    out->items.insert(out->items.end(), lb.begin(), lb.end());
                    return Value::makeList(std::move(out));
                }
                throw TypeError("cannot add " + typeNameOf(l) + " and " + typeNameOf(r), b.loc,
                                "'+' works on number+number, str+str, or list+list");

            case BinOp::Sub:
            case BinOp::Mul:
            case BinOp::Div:
            case BinOp::Mod:
            case BinOp::Pow:
                throw TypeError(std::string("'") + binOpName(b.op) + "' requires two numbers, got " + typeNameOf(l) + " and " + typeNameOf(r), b.loc);
            case BinOp::And:
            case BinOp::Or:
                break;

            case BinOp::Is:
                return Value::makeBool(valuesEqual(l, r, b.loc));
            case BinOp::IsNot:
                return Value::makeBool(!valuesEqual(l, r, b.loc));
            case BinOp::Matches:
                return matchesOp(b, l, r);

            case BinOp::Greater:
            case BinOp::Less:
            case BinOp::GreaterEq:
            case BinOp::LessEq:
                return compareOrdered(b.op, l, r, b.loc);
            }
            throw InternalEngineError("unknown binary operator");
        }

        // `text matches p"..."`: does the pattern match the whole text?
        static Value matchesOp(const BinaryOp &b, const Value &l, const Value &r)
        {
            if (!l.isStr())
                throw TypeError("'matches' needs a str on the left, got " + typeNameOf(l), b.loc);
            if (!r.isPattern())
                throw TypeError("'matches' needs a pattern on the right, got " + typeNameOf(r), b.loc,
                                "write the pattern as p\"...\", or build one from a str with pattern(text)");
            const PatternData &pat = *r.asPattern();
            regex::MatchOutcome out;
            return Value::makeBool(regex::RegexEngine::fullMatch(pat.compiled, l.asStr(), pat.flags(), b.loc, out));
        }

        // What an arithmetic operator answers when its result is not a finite number: a division by zero, or a result that is
        // too large for one.
        [[noreturn]] CUFF_COLD static void throwNotFinite(const BinaryOp &b, const Value &right)
        {
            if (right.asNumber() == 0.0 && (b.op == BinOp::Div || b.op == BinOp::Mod))
                throw DivisionByZeroError(b.op == BinOp::Div ? "division by zero" : "modulo by zero", b.loc);
            throw ValueError(std::string("'") + binOpName(b.op) + "' result is too large to represent", b.loc);
        }

        // The same for the operands of an instruction, which have changed places when a constant stands on the left.
        [[noreturn]] CUFF_COLD static void throwNotFiniteAt(const Instr &ins, const BinaryOp &b, const Value &l, const Value &r)
        {
            throwNotFinite(b, ins.x & bc::kConstantLeft ? l : r);
        }

        CUFF_NOINLINE static double powerOf(double x, double y, const SourceLocation &loc)
        {
            double r = 0.0;
            switch (arith::power(x, y, r))
            {
            case arith::PowStatus::ZeroToNegative:
                throw DivisionByZeroError("'**' cannot raise 0 to a negative power (division by zero)", loc);
            case arith::PowStatus::NegativeToFraction:
                throw ValueError("'**' cannot raise a negative number to a fractional power", loc);
            case arith::PowStatus::TooLarge: // for the instruction to report
            case arith::PowStatus::Ok:
                break;
            }
            return r;
        }

        static Value compareOrdered(BinOp op, const Value &l, const Value &r, const SourceLocation &loc)
        {
            if (l.isNumber() && r.isNumber())
            {
                double a = l.asNumber(), c = r.asNumber();
                switch (op)
                {
                case BinOp::Greater:
                    return Value::makeBool(a > c);
                case BinOp::Less:
                    return Value::makeBool(a < c);
                case BinOp::GreaterEq:
                    return Value::makeBool(a >= c);
                default:
                    return Value::makeBool(a <= c);
                }
            }
            if (l.isStr() && r.isStr())
            {
                const std::string &a = l.asStr();
                const std::string &c = r.asStr();
                switch (op)
                {
                case BinOp::Greater:
                    return Value::makeBool(a > c);
                case BinOp::Less:
                    return Value::makeBool(a < c);
                case BinOp::GreaterEq:
                    return Value::makeBool(a >= c);
                default:
                    return Value::makeBool(a <= c);
                }
            }
            throw TypeError(std::string("cannot compare ") + typeNameOf(l) + " and " +
                                typeNameOf(r) + " with '" + binOpName(op) + "'",
                            loc, "comparisons work on two numbers or two strings");
        }

        bool isaCheck(const Value &v, const IsaExpr &e)
        {
            const ClassInfo *cls = findClass(e.classNameId);
            if (!cls)
                throwUnknownClass(e.className, e.classLoc);
            return v.isObject() && v.asObject()->cls->isSubclassOf(cls);
        }

        [[noreturn]] CUFF_COLD static void throwAwaitOnNonAsync(const std::string &name, const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::AwaitOnNonAsync,
                                   "'await' can only be used with an async function; '" + name + "' is not declared async", loc,
                                   "declare it with 'async func " + name + "(...) do:', or call it without 'await'");
        }

        static std::string arityText(const FunctionDecl &decl)
        {
            if (decl.requiredParams == decl.params.size())
                return std::to_string(decl.params.size());
            return std::to_string(decl.requiredParams) + "-" + std::to_string(decl.params.size());
        }

        [[noreturn]] CUFF_COLD static void throwArgumentCount(const std::string &name, const FunctionDecl &decl, size_t got,
                                                              const SourceLocation &loc)
        {
            throw ArgumentError(name + "() expects " + arityText(decl) + " argument(s), got " + std::to_string(got), loc);
        }

        [[noreturn]] CUFF_COLD static void throwParamTypeMismatch(const std::string &name, const FunctionDecl &decl, size_t i,
                                                                  const Value &v, const SourceLocation &loc)
        {
            const std::string typeName = decl.paramTypes[i].name();
            CuffRuntimeError e(ErrorCode::ParameterTypeMismatch,
                               name + "(): parameter '" + decl.params[i] + "' expects " + typeName + ", got " + typeNameOf(v), loc,
                               "declared as '" + typeName + " " + decl.params[i] + "' in the parameter list");
            e.argument = static_cast<int>(i + 1);
            throw e;
        }

        // `v`: what it returned, or null for a function that returned without a value.
        [[noreturn]] CUFF_COLD static void throwReturnMismatch(const FunctionDecl &decl, const Value *v, const SourceLocation &loc)
        {
            const std::string type = decl.returnType.name();
            throw CuffRuntimeError(ErrorCode::ReturnTypeMismatch,
                                   decl.name + "() must return " + type + ", " + (v ? "got " + typeNameOf(*v) : std::string("but it ends without a value")), loc,
                                   "declared as `func " + type + " " + decl.name + "(...)`");
        }

        CUFF_NOINLINE void checkReturned(const FunctionDecl &decl, const Value &v, const ReturnStmt &r)
        {
            if (!typeAccepts(decl.returnType, v, decl.returnType.loc))
                throwReturnMismatch(decl, &v, startOf(*r.value));
        }

        [[noreturn]] CUFF_COLD static void throwCallDepth(const FunctionDecl &decl, const SourceLocation &loc)
        {
            throw StackOverflowError("maximum call depth (" + std::to_string(kMaxCallDepth) +
                                         ") exceeded while calling '" + decl.name + "' — check for infinite recursion",
                                     loc);
        }

        // A pure function may call only itself, pure functions and natives; any other helper would bypass `pure`.
        [[noreturn]] CUFF_COLD static void throwPureImpureCall(const std::string &calleeName, const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::PureFunctionImpureCall,
                                   "a pure function cannot call non-pure function '" + calleeName + "'", loc,
                                   "mark '" + calleeName + "' as pure, or remove 'pure' from the caller");
        }

        // Making an Error changes nothing that was there before, although its `init` sets a field: `fail Error("x")` is
        // what `fail "x"` does.
        static bool isPureInit(const ClassInfo::Method &init) { return init.decl->isPure || init.owner->isBuiltin; }

        [[noreturn]] CUFF_COLD static void throwPureInit(const ClassInfo &cls, const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::PureFunctionImpureCall,
                                   "a pure function cannot make a '" + cls.name + "': the init of the class is not pure", loc,
                                   "make the object outside, or remove 'pure' from the caller");
        }

        [[noreturn]] CUFF_COLD static void throwMethodNeedsLibrary(const Value &receiver, const std::string &name,
                                                                   const MethodEntry &entry, const SourceLocation &loc)
        {
            throw CuffRuntimeError(ErrorCode::UnknownMember,
                                   "undefined method '" + name + "' for " + typeNameOf(receiver), loc,
                                   needsLibrary(entry.library));
        }

        [[noreturn]] CUFF_COLD static void throwNoBuiltinMethod(const Value &receiver, const std::string &name,
                                                                const SourceLocation &loc)
        {
            const char *word = hintForWord(name);
            throw CuffRuntimeError(ErrorCode::UnknownMember, typeNameOf(receiver) + " has no method '" + name + "'", loc,
                                   word ? word :
#ifndef CUFF_EXCLUDE_DLC_STRING
                                   "a built-in method is a library function that takes the value first, "
                                   "such as text.upper() for str_upper(text)");
#else
                                   "a built-in method is a library function that takes the value first");
#endif
        }

        void checkFieldAccess(const ClassInfo::Field &f, const ClassInfo *owner, const SourceLocation &loc) const
        {
            if (f.isPrivate && owner != f.declaredIn)
                throwPrivate(*f.declaredIn, f.name, "field", loc);
        }

        Value readField(const ObjectData &o, size_t index, const ClassInfo *owner, const SourceLocation &loc) const
        {
            checkFieldAccess(o.cls->fields[index], owner, loc);
            return o.fields[index];
        }

        size_t fieldIndexOrThrow(const ObjectData &o, uint32_t id, const std::string &name, const SourceLocation &loc) const
        {
            auto it = o.cls->fieldIndex.find(id);
            if (it == o.cls->fieldIndex.end())
                throwNoField(*o.cls, name, id, loc);
            return it->second;
        }

        ObjectData &expectObject(const Value &v, const std::string &name, const SourceLocation &loc) const
        {
            if (!v.isObject())
                throwNotAnObject(name, v, loc);
            return *v.asObject();
        }

        [[noreturn]] CUFF_COLD static void throwConstantField(const std::string &name, const SourceLocation &loc)
        {
            throw ConstantError(ErrorCode::ConstantReassignment, "cannot change constant field '" + name + "'", loc,
                                "a constant field gets its value while the object is being made, and keeps it");
        }

        void writeField(const Value &object, size_t index, Value v, const ClassInfo *owner, const SourceLocation &loc)
        {
            ObjectData &o = *object.asObject();
            const ClassInfo::Field &f = o.cls->fields[index];
            checkFieldAccess(f, owner, loc);
            checkDeclaredType(f.decl->type, v, f.name, loc, "field");
            if (f.isConstant && !o.constructing)
                throwConstantField(f.name, loc);
            checkMayChange(o, object, loc);
            o.fields[index] = std::move(v);
        }

        // A new object is finished when its `init` has returned, or once its fields have their defaults when it has none:
        // from then on its constant fields, and what they hold, stay as they are.
        void finishObject(ObjectData &o)
        {
            o.constructing = false;
            if (CUFF_UNLIKELY(runtimeOf(*o.cls).hasConstantFields))
                for (size_t k = 0; k < o.fields.size(); ++k)
                    if (o.cls->fields[k].isConstant)
                        setConstant(o.fields[k]);
        }

        // Whether the class is the one that has its name in this interpreter, which keeps it for as long as it lives: only
        // then can its address stand for it in a cache. A host can hand in an object of another engine.
        bool isOwnClass(const ClassInfo &cls) const { return cls.nameId < classById_.size() && classById_[cls.nameId].get() == &cls; }

        // target.name, where the instruction's own record of the class did not answer.
        CUFF_NOINLINE void getFieldSlow(Value &out, const Value &target, const MemberAccess &ma, const ClassInfo *owner,
                                        bc::FieldCache &cache)
        {
            if (!target.isObject())
                throwNotAnObject(ma.name, target, ma.loc);
            const ObjectData &o = *target.asObject();
            const size_t index = fieldIndexOrThrow(o, ma.nameId, ma.name, ma.loc);
            Value v = readField(o, index, owner, ma.loc);
            if (isOwnClass(*o.cls))
            {
                cache.cls = o.cls.get();
                cache.index = static_cast<uint32_t>(index);
            }
            out = std::move(v);
        }

        CUFF_NOINLINE void setFieldSlow(const Value &holder, Value v, const PlaceStep &s, const ClassInfo *owner, bc::FieldCache &cache)
        {
            const ObjectData &o = expectObject(holder, s.name, s.loc);
            const size_t index = fieldIndexOrThrow(o, s.nameId, s.name, s.loc);
            writeField(holder, index, std::move(v), owner, s.loc);
            const ClassInfo::Field &f = o.cls->fields[index];
            if (!f.isConstant && isOwnClass(*o.cls))
            {
                cache.cls = o.cls.get();
                cache.index = static_cast<uint32_t>(index);
                cache.type = bc::typeCode(f.decl->type);
            }
        }

        // ---- names the compiler left to the machine ----------------------------------------------------------------

        static Reg &cellAt(const Frame &fr, int32_t offset)
        {
            return *reinterpret_cast<Reg *>(reinterpret_cast<char *>(fr.regs) + offset);
        }

        // What a name stands for: a variable, or a field of a `with` object.
        struct Located
        {
            Reg *var = nullptr;
            const Value *holder = nullptr;
            uint32_t fieldIndex = 0;
        };

        // Each scope is searched from the inside out, its own variables first and then the members of its `with`
        // object; the function's scope ends the search with a bridged global.
        Located locate(Frame &fr, const bc::NameRec &rec)
        {
            Located found;
            Proto &p = *fr.proto;
            const bc::NameStep *step = p.steps.data() + rec.firstStep;
            for (uint32_t k = 0; k < rec.stepCount; ++k, ++step)
            {
                switch (step->kind)
                {
                case bc::NameStep::Local:
                {
                    Reg &r = cellAt(fr, step->a);
                    if (r.meta() & bc::kMetaDeclared)
                    {
                        found.var = &r;
                        return found;
                    }
                    break;
                }
                case bc::NameStep::LocalSure:
                    found.var = &cellAt(fr, step->a);
                    return found;
                case bc::NameStep::With:
                {
                    const Value &holder = cellAt(fr, step->a).v;
                    const ClassInfo &cls = *holder.asObject()->cls;
                    bc::WithCache &cache = p.withCaches[static_cast<size_t>(step->b)];
                    if (cache.serial != cls.serial)
                    {
                        auto it = cls.fieldIndex.find(rec.nameId);
                        cache.index = it == cls.fieldIndex.end() ? -1 : static_cast<int32_t>(it->second);
                        cache.serial = cls.serial;
                    }
                    if (cache.index >= 0)
                    {
                        found.holder = &holder;
                        found.fieldIndex = static_cast<uint32_t>(cache.index);
                        return found;
                    }
                    break;
                }
                case bc::NameStep::Bridge:
                    if (!cellAt(fr, step->a).meta())
                        break;
                    [[fallthrough]];
                case bc::NameStep::BridgeSure:
                case bc::NameStep::Global:
                {
                    Reg *g = p.gcells[static_cast<size_t>(step->b)];
                    if (g->meta() & bc::kMetaDeclared)
                        found.var = g;
                    return found;
                }
                }
            }
            return found;
        }

        // The class of the method that is running, or null: code outside a method can have an owner and has no `self`.
        static const ClassInfo *classOfMethod(const Frame &fr) { return fr.proto->kind == Proto::Kind::Function ? fr.owner : nullptr; }

        // Where a name was not found, as far as the message is concerned.
        struct NameContext
        {
            bool isGlobal = false;             // in a function, and a variable of the top level has the name
            bool isFunction = false;           // a function has it
            bool isPure = false;
            bool fieldDefault = false;
            const ClassInfo *method = nullptr;
            const std::string *module = nullptr; // a module that the file uses and that has such a variable
            bool isModule = false;             // it is the name of such a module
            bool ofProgram = false;            // in a module, and a variable of the program has it
            bool notLoaded = false;            // the file uses modules that have not been loaded
        };

        CUFF_COLD NameContext contextOf(const Frame &fr, uint32_t nameId) const
        {
            NameContext c;
            c.isGlobal = fr.flags.inFunction && fr.proto->home->isDeclared(nameId);
            c.isFunction = findUser(nameId) != nullptr;
            c.isPure = fr.flags.isPure;
            c.fieldDefault = fr.proto->kind == Proto::Kind::Thunk;
            c.method = classOfMethod(fr);
            modulesOf(c, *fr.proto->home, nameId);
            return c;
        }

        CUFF_COLD void modulesOf(NameContext &c, const bc::VarTable &home, uint32_t nameId) const
        {
            for (const bc::VarTable::Module &m : home.modules)
            {
                c.isModule = c.isModule || m.nameId == nameId;
                c.notLoaded = c.notLoaded || !m.vars;
                if (m.vars && !m.ambiguous && m.vars->isDeclared(nameId))
                    c.module = &m.use->name;
            }
            c.ofProgram = &home != &globals_ && globals_.isDeclared(nameId);
        }

        // `module.name`, or in a `with` block the member of a member that it can also be.
        CUFF_NOINLINE void getModuleVariable(Frame &fr, const bc::NameRec &rec, Value &out, const MemberAccess &ma)
        {
            if (const Located l = locate(fr, rec); l.holder)
            {
                const Value member = readField(*l.holder->asObject(), l.fieldIndex, fr.owner, ma.target->location());
                bc::FieldCache unused;
                getFieldSlow(out, member, ma, fr.owner, unused);
                return;
            }
            // The top level of a module that a pure function loads is no part of that function.
            const bool isPure = fr.flags.isPure && fr.flags.kind != bc::FrameKind::TopLevel;
            const bc::VarTable::Module *from = fr.proto->home->module(rec.nameId);
            const Reg *slot = from && from->vars && !from->ambiguous && !isPure ? from->vars->find(ma.nameId) : nullptr;
            if (!slot || !(slot->meta() & bc::kMetaDeclared))
                throwNoModuleVariable(from, isPure, ma);
            out = slot->v;
        }

        [[noreturn]] CUFF_COLD void throwNoModuleVariable(const bc::VarTable::Module *from, bool isPure, const MemberAccess &ma) const
        {
            const IdentifierExpr &module = *moduleOf(ma);
            if (isPure)
                throwPureGlobalAccess(moduleVariableName(ma), module.loc);
            if (!from || !from->vars)
                throw UndefinedVariableError("the module '" + module.name + "' has not been loaded", module.loc, "its `use` has to run first");
            if (from->ambiguous)
                throw UndefinedVariableError("'" + module.name + "' is the name of two modules that this file uses", module.loc,
                                             "rename the file of one of them");
            throw UndefinedVariableError("the module '" + module.name + "' has no variable '" + ma.name + "'", ma.loc,
                                         findUser(ma.nameId)     ? "a function is called by its name alone: `" + ma.name + "(...)`"
                                         : from->vars->complete ? std::string()
                                                                : "it is still running: what it declares further down is not there yet");
        }

        // A global that isn't bridged into the running function resolves to nothing; say why instead of "undefined".
        [[noreturn]] CUFF_COLD static void throwUnresolved(const NameContext &where, uint32_t nameId, const std::string &name,
                                                           const std::string &message, const SourceLocation &loc, const std::string &hint = "")
        {
            if (where.isGlobal)
            {
                if (where.isPure)
                    throwPureGlobalAccess(name, loc);
                throw UndefinedVariableError("global variable '" + name + "' is not visible inside a function unless it is bridged",
                                             loc, "add 'global " + name + "' before using it");
            }
            if (where.fieldDefault)
                throw UndefinedVariableError(message, loc, "the default value of a field can use no variables; give the field its value in `init`");
            if (where.module)
                throw UndefinedVariableError(message, loc, "it belongs to the module '" + *where.module +
                                                               (hint.empty() ? "': read it as `" + *where.module + "." + name + "`" : "', and only the module can change it"));
            if (where.isModule)
                throw UndefinedVariableError(message, loc, "it is a module: its variables are read as `" + name + ".variable`, and its functions are called by their names alone");
            if (where.method && where.method->fieldIndex.count(nameId))
                throw UndefinedVariableError(message, loc, "inside a method a field is written `self." + name + "`");
            if (where.isFunction)
                throw UndefinedVariableError(message, loc, "a function is not a value; call it: `" + name + "(...)`");
            if (where.ofProgram)
                throw UndefinedVariableError(message, loc, "a module sees only its own variables: give the function the value as an argument");
            if (where.notLoaded)
                throw UndefinedVariableError(message, loc, "a variable of a module is read with the name of the module before it: `module." + name + "`");
            const char *word = hintForWord(name, true);
            throw UndefinedVariableError(message, loc, word ? word : hint);
        }

        [[noreturn]] CUFF_COLD static void throwUndefinedVariable(const NameContext &where, uint32_t nameId, const std::string &name,
                                                                  const SourceLocation &loc)
        {
            throwUnresolved(where, nameId, name, "undefined variable '" + name + "'", loc);
        }

        [[noreturn]] CUFF_COLD void throwUndefinedVariable(const Frame &fr, const IdentifierExpr &id) const
        {
            throwUndefinedVariable(contextOf(fr, id.nameId), id.nameId, id.name, id.loc);
        }

        CUFF_NOINLINE void getName(Frame &fr, const bc::NameRec &rec, Value &out, const IdentifierExpr &id)
        {
            const Located l = locate(fr, rec);
            if (l.holder)
            {
                Value v = readField(*l.holder->asObject(), l.fieldIndex, fr.owner, id.loc);
                out = std::move(v);
            }
            else if (l.var)
                out = l.var->v;
            else
                throwUndefinedVariable(fr, id);
        }

        // The variable a call's name stands for, when it is no function: the call then says what it is instead.
        const Reg *variableNamed(Frame &fr, const Instr &ins, uint32_t nameId)
        {
            const Proto &p = *fr.proto;
            auto it = p.callRecs.find(static_cast<uint32_t>(&ins - p.code.data()));
            if (it != p.callRecs.end())
            {
                const Located l = locate(fr, p.names[it->second]);
                if (l.var)
                    return l.var;
            }
            if (fr.vars())
            {
                const Reg *slot = fr.vars()->find(nameId);
                if (slot && (slot->meta() & bc::kMetaDeclared))
                    return slot;
            }
            return nullptr;
        }

        // ---- places: where an assignment, `add` and `remove` write -------------------------------------------------------
        //
        // A place is a root (a variable, `self`, or a member reached through `with`) followed by steps: `.name` and
        // `[index]`. The index values are worked out first, into consecutive registers.

        struct PlaceOp
        {
            bool isIndex;
            const Value *index;
            uint32_t nameId;
            const std::string *name;
            SourceLocation loc;
            const Expr *indexExpr = nullptr; // isIndex: where the index was written
            const PlaceStep *step = nullptr;
        };

        // Where a place starts: a variable, or an object whose field comes first.
        struct PlaceRoot
        {
            Reg *var = nullptr;
            const Value *object = nullptr; // `self`, a `.name`, or a member found through `with`
            bool synthetic = false;        // the first field is the place's own name, not one of its steps
        };

        // The steps of a place in order: a leading field when the place starts at a member, then its own steps.
        struct OpIter
        {
            const Place &place;
            bool synthetic;
            const Reg *indexes;
            size_t total;
            size_t pos = 0;
            size_t indexPos = 0;

            OpIter(const Place &p, bool synth, const Reg *idx)
                : place(p), synthetic(synth), indexes(idx), total(p.steps.size() + (synth ? 1 : 0)) {}

            PlaceOp next()
            {
                if (synthetic && pos == 0)
                {
                    ++pos;
                    return PlaceOp{false, nullptr, place.nameId, &place.name, place.loc};
                }
                const PlaceStep &s = place.steps[pos - (synthetic ? 1 : 0)];
                ++pos;
                if (s.isIndex)
                    return PlaceOp{true, &indexes[indexPos++].v, 0, nullptr, s.loc, s.index.get(), &s};
                return PlaceOp{false, nullptr, s.nameId, &s.name, s.loc, nullptr, &s};
            }
        };

        PlaceRoot placeRoot(Frame &fr, bc::RootKind kind, int32_t operand, const Place &pl, bool collection)
        {
            PlaceRoot r;
            switch (kind)
            {
            case bc::RootKind::Self:
                r.object = &fr.regs[0].v;
                return r;
            case bc::RootKind::WithObj:
                r.object = &cellAt(fr, operand).v;
                r.synthetic = true;
                return r;
            case bc::RootKind::Local:
                r.var = &cellAt(fr, operand);
                return r;
            case bc::RootKind::Global:
                r.var = fr.proto->gcells[static_cast<size_t>(operand)];
                if (!(r.var->meta() & bc::kMetaDeclared))
                    r.var = nullptr;
                break;
            case bc::RootKind::Name:
            {
                const Located l = locate(fr, fr.proto->names[static_cast<size_t>(operand)]);
                if (l.holder)
                {
                    r.object = l.holder;
                    r.synthetic = true;
                    return r;
                }
                r.var = l.var;
                break;
            }
            }
            if (!r.var)
            {
                if (!collection)
                    throwUndefinedTarget(contextOf(fr, pl.nameId), pl);
                throwUndefinedVariable(contextOf(fr, pl.nameId), pl.nameId, pl.name, pl.loc);
            }
            return r;
        }

        [[noreturn]] CUFF_COLD static void throwUndefinedTarget(const NameContext &where, const Place &pl)
        {
            throwUnresolved(where, pl.nameId, pl.name, "cannot assign to undefined variable '" + pl.name + "'", pl.loc,
                            "declare it first, for example 'number " + pl.name + " = 0'");
        }

        static bool touchesField(const Place &pl, const PlaceRoot &root)
        {
            if (!root.var)
                return true;
            for (const auto &s : pl.steps)
                if (!s.isIndex)
                    return true;
            return false;
        }

        [[noreturn]] CUFF_COLD static void throwConstantChange(const std::string &name, const SourceLocation &loc)
        {
            throw ConstantError(ErrorCode::ConstantReassignment, "cannot change constant '" + name + "'", loc);
        }

        // What must hold before the indexes and the value of a place statement are worked out: its first name exists,
        // a constant is not written, a pure function changes no field.
        CUFF_NOINLINE void placeCheck(Frame &fr, const Instr &ins, const void *node)
        {
            const bool collection = (ins.x & bc::kRootCollection) != 0;
            const bc::RootKind kind = static_cast<bc::RootKind>(ins.x & bc::kRootMask);
            const AssignStmt *assign = collection ? nullptr : static_cast<const AssignStmt *>(node);
            const CollectionOpStmt *op = collection ? static_cast<const CollectionOpStmt *>(node) : nullptr;
            const Place &pl = collection ? op->target : assign->target;
            const PlaceRoot root = placeRoot(fr, kind, ins.c, pl, collection);
            // Of a variable of the running code, the compiler knows what it was declared as. What one found by name, or one of
            // the program, was declared as is in its meta.
            if (kind != bc::RootKind::Local && root.var && (root.var->meta() & bc::kMetaConst))
                throwConstantChange(pl.name, collection ? op->loc : assign->loc);
            if (fr.flags.isPure && touchesField(pl, root))
                throwPureFieldWrite(collection ? op->loc : assign->loc);
        }

        // The value a place has reached so far.
        struct Walk
        {
            Value current;
            const ClassInfo *owner = nullptr;
        };

        // The code that a step is written in may read and write this field: from now on it is found without a search.
        void noteField(const PlaceOp &op, const ObjectData &o, size_t index, const ClassInfo::Field &f)
        {
            if (op.step && !f.isConstant && isOwnClass(*o.cls))
                op.step->known = {o.cls.get(), static_cast<uint32_t>(index), bc::typeCode(f.decl->type)};
        }

        // Where the first `count` steps of a place lead, when nothing is in the way that needs a second look: items of
        // lists and maps that are there, and fields noted before. Null otherwise, with nothing changed. `indexes` is
        // moved on.
        Value *followPlace(const PlaceRoot &root, const Place &pl, size_t count, const Reg *&indexes)
        {
            if (root.synthetic)
                return nullptr;
            Value *at = root.var ? &root.var->v : const_cast<Value *>(root.object);
            for (size_t k = 0; k < count && at; ++k)
                at = pl.steps[k].isIndex ? itemOf(*at, (indexes++)->v) : knownField(*at, pl.steps[k]);
            return at;
        }

        static Value *itemOf(const Value &container, const Value &index)
        {
            if (container.isList())
                return index.isNumber() ? itemAt(*container.asList(), index.asNumber()) : nullptr;
            if (container.isMap() && index.isStr())
                return const_cast<Value *>(container.asMap()->get(index.asStrData()));
            return nullptr;
        }

        // The item an assignment to container[index] replaces; null when there is none, or it may not be replaced.
        static Value *replaceableItem(const Value &container, const Value &index)
        {
            return holdsValues(container) && countedOf(container).constant ? nullptr : itemOf(container, index);
        }

        // What an assignment of `v` to a place replaces, when it is found without a second look and the assignment
        // cannot fail; otherwise null.
        Value *replaceableAt(const PlaceRoot &root, const Place &pl, const Reg *indexes, const Value &v)
        {
            if (pl.steps.empty())
                return nullptr;
            const PlaceStep &last = pl.steps.back();
            const Value *holder = followPlace(root, pl, pl.steps.size() - 1, indexes);
            if (!holder)
                return nullptr;
            if (last.isIndex)
                return replaceableItem(*holder, indexes->v);
            Value *field = knownField(*holder, last);
            return field && !holder->asObject()->constant && fits(last.known.type, v) ? field : nullptr;
        }

        static Value *knownField(const Value &object, const PlaceStep &s)
        {
            if (!object.isObject() || object.asObject()->cls.get() != s.known.cls)
                return nullptr;
            return &object.asObject()->fields[s.known.index];
        }

        void readOp(Walk &w, const PlaceOp &op)
        {
            if (op.isIndex)
            {
                w.current = indexInto(w.current, *op.index, op.loc, op.indexExpr);
                return;
            }
            ObjectData &o = expectObject(w.current, *op.name, op.loc);
            const size_t index = fieldIndexOrThrow(o, op.nameId, *op.name, op.loc);
            const ClassInfo::Field &f = o.cls->fields[index];
            checkFieldAccess(f, w.owner, op.loc);
            noteField(op, o, index, f);
            w.current.put(o.fields[index]);
        }

        // container[index] = newVal
        void writeIndex(const Value &container, const Value &index, Value newVal, const SourceLocation &loc, const Expr *at = nullptr)
        {
            if (container.isList())
            {
                checkMayChange(*container.asList(), container, loc);
                if (!index.isNumber())
                    raiseAbout(TypeError("list index must be a number (1-based)", loc), at, 1);
                const size_t real = resolveIndex1Based(expectWholeNumber(index.asNumber(), "list index", loc, at, 1),
                                                       container.asList()->items.size(), loc, at, 1);
                container.asList()->items[real] = std::move(newVal);
                return;
            }
            if (container.isMap())
            {
                ValueMap &map = *container.asMap();
                checkMayChange(map, container, loc);
                if (!index.isStr())
                    raiseAbout(TypeError("map keys are strings — cannot assign with " + withArticle(index), loc), at, 1);
                if (map.size() >= limits::kMaxCollectionItems && !map.has(index.asStrData()))
                    throwSizeLimit("collection", loc);
                map.set(index.asStrData(), std::move(newVal));
                return;
            }
            throw TypeError("cannot index-assign into " + withArticle(container, " value"), loc);
        }

        // Stores `newVal` where the last step of a place points.
        void writeLast(Walk &w, const PlaceOp &op, Value newVal)
        {
            if (!op.isIndex)
            {
                const ObjectData &o = expectObject(w.current, *op.name, op.loc);
                const size_t index = fieldIndexOrThrow(o, op.nameId, *op.name, op.loc);
                writeField(w.current, index, std::move(newVal), w.owner, op.loc);
                noteField(op, o, index, o.cls->fields[index]);
                return;
            }
            writeIndex(w.current, *op.index, std::move(newVal), op.loc, op.indexExpr);
        }

        // place = value, for every place the compiler did not turn into a single instruction.
        CUFF_NOINLINE void placeSet(Frame &fr, const Instr &ins, const AssignStmt &c)
        {
            const Place &pl = c.target;
            const PlaceRoot root = placeRoot(fr, static_cast<bc::RootKind>(ins.x & bc::kRootMask), ins.c, pl, false);
            Value &source = cellAt(fr, ins.b).v;
            if (Value *slot = replaceableAt(root, pl, &cellAt(fr, ins.a), source))
            {
                CUFF_TAKE(*slot, source, ins.x & bc::kMoveSource);
                return;
            }
            Value newVal = (ins.x & bc::kMoveSource) ? std::move(source) : source;

            if (root.var && pl.steps.empty())
            {
                checkAssigned(root.var->meta() >> bc::kMetaTypeShift, newVal, pl.name, pl.loc);
                root.var->v = std::move(newVal);
                return;
            }
            Walk w;
            w.owner = fr.owner;
            w.current = root.var ? root.var->v : *root.object;
            OpIter ops(pl, root.synthetic, &cellAt(fr, ins.a));
            for (size_t k = 0; k + 1 < ops.total; ++k)
                readOp(w, ops.next());
            writeLast(w, ops.next(), std::move(newVal));
        }

        // `add value to target`, `remove value from target`, `remove at position from target`, once the target is known.
        void applyCollectionOp(const CollectionOpStmt &co, Value &target, Value operand)
        {
            if (co.opKind == CollectionOpStmt::OpKind::Add)
            {
                if (!target.isList())
                    throw TypeError("'add ... to' requires a list, got " + typeNameOf(target), co.loc);
                checkMayChange(*target.asList(), target, co.loc);
                checkCollectionSize(target.asList()->items.size() + 1, co.loc);
                target.asList()->items.push_back(std::move(operand));
                return;
            }

            if (target.isList())
            {
                checkMayChange(*target.asList(), target, co.loc);
                auto &items = target.asList()->items;
                if (co.atPosition)
                {
                    if (!operand.isNumber())
                        throw TypeError("'remove at' needs a position (a number), got " + typeNameOf(operand), whereIs(co.value.get(), co.loc),
                                        "to remove an element by its value write `remove value from list`");
                    size_t real = resolveIndex1Based(expectWholeNumber(operand.asNumber(), "list index", co.loc, co.value.get()), items.size(), co.loc, co.value.get());
                    items.erase(items.begin() + static_cast<std::ptrdiff_t>(real));
                }
                else
                {
                    auto it = std::find_if(items.begin(), items.end(), [&](const Value &v)
                                           { return valuesEqual(v, operand, co.loc); });
                    if (it == items.end())
                        throw ElementNotFoundError("value not found in list — nothing to remove", whereIs(co.value.get(), co.loc));
                    items.erase(it);
                }
            }
            else if (target.isMap())
            {
                checkMayChange(*target.asMap(), target, co.loc);
                if (co.atPosition)
                    throw TypeError("'remove at' needs a list, got a map", co.loc, "remove a key with `remove \"key\" from map`");
                if (!operand.isStr())
                    throw TypeError("map keys are strings; cannot remove using " + withArticle(operand), co.loc);
                target.asMap()->remove(operand.asStrData());
            }
            else
            {
                throw TypeError("'remove' requires a list or map, got " + typeNameOf(target), co.loc);
            }
        }

        CUFF_NOINLINE void collectionOp(Frame &fr, const Instr &ins, const CollectionOpStmt &co)
        {
            const Place &pl = co.target;
            const PlaceRoot root = placeRoot(fr, static_cast<bc::RootKind>(ins.x & bc::kRootMask), ins.c, pl, true);
            Value &source = cellAt(fr, ins.b).v;
            if (co.opKind == CollectionOpStmt::OpKind::Add)
            {
                const Reg *indexes = &cellAt(fr, ins.a);
                const Value *target = followPlace(root, pl, pl.steps.size(), indexes);
                if (target && target->isList() && !target->asList()->constant && target->asList()->items.size() < limits::kMaxCollectionItems)
                {
                    target->asList()->items.push_back(source);
                    if (ins.x & bc::kMoveSource)
                        source.clear();
                    return;
                }
            }
            Value operand = (ins.x & bc::kMoveSource) ? std::move(source) : source;

            Walk w;
            w.owner = fr.owner;
            w.current = root.var ? root.var->v : *root.object;
            OpIter ops(pl, root.synthetic, &cellAt(fr, ins.a));
            while (ops.pos < ops.total)
                readOp(w, ops.next());
            applyCollectionOp(co, w.current, std::move(operand));
        }

        // ---- loops ---------------------------------------------------------------------------------------------------

        [[noreturn]] CUFF_COLD static void throwLoopConstant(const LoopStmt &loop)
        {
            throw ConstantError(ErrorCode::ConstantReassignment, "cannot use constant '" + loop.repeatVar + "' as a loop variable", loop.loc);
        }

        CUFF_NOINLINE void checkLoopValue(const LoopStmt &loop, const Value &v)
        {
            checkDeclaredType(loop.varType, v, loop.repeatVar, loop.varType.loc, "loop variable");
        }

        // `loop repeat T name = start ~ end by step`: the three are in as many registers. The first becomes the counter, the
        // second the last number the counter has, and the third is the step, which is 1 or -1 when none is written. Gives
        // false when the step leads away from the end, so that there is no pass at all.
        CUFF_NOINLINE bool forPrepare(Reg *base, const LoopStmt &loop)
        {
            const Value &startV = base[0].v;
            const Value &endV = base[1].v;
            if (!startV.isNumber() || !endV.isNumber())
                throw TypeError("'loop repeat' bounds must be numbers",
                                whereIs(startV.isNumber() ? loop.repeatEnd.get() : loop.repeatStart.get(), loop.loc));
            const long long start = expectWholeNumber(startV.asNumber(), "'loop repeat' start bound", loop.loc, loop.repeatStart.get());
            const long long end = expectWholeNumber(endV.asNumber(), "'loop repeat' end bound", loop.loc, loop.repeatEnd.get());
            long long step = start <= end ? 1 : -1;
            if (loop.repeatStep)
            {
                const Expr *at = loop.repeatStep.get();
                if (!base[2].v.isNumber())
                    throw TypeError("'loop repeat' step must be a number", whereIs(at, loop.loc));
                step = expectWholeNumber(base[2].v.asNumber(), "'loop repeat' step", loop.loc, at);
                if (step == 0)
                    throw ValueError("'loop repeat' step must not be 0", whereIs(at, loop.loc));
            }
            checkDeclaredType(loop.varType, startV, loop.repeatVar, loop.varType.loc, "loop variable");
            if (step > 0 ? start > end : start < end)
                return false;
            base[1].v.setNumber(static_cast<double>(start + (end - start) / step * step));
            base[2].v.setNumber(static_cast<double>(step));
            return true;
        }

        // `loop each`: a list gives its items, a map its keys (in insertion order) and a str its characters. The loop
        // visits what the collection held when it started, so changing it from inside the body is safe. With names in brackets
        // a map gives its values too, which go into a fourth register.
        CUFF_NOINLINE void eachPrepare(Reg *base, const Value &collection, const LoopStmt &loop)
        {
            if (!loop.names.empty())
            {
                base[3].v.clear();
                if (collection.isMap())
                {
                    if (loop.names.size() != 2)
                        throw ValueError(namesText(loop.names) + " does not fit a map, which gives a key and a value", loop.varType.loc,
                                         "write two names: `loop each [str key, any value] in ...`");
                    auto values = makeRef<ValueList>();
                    values->items = collection.asMap()->values();
                    base[3].v = Value::makeList(std::move(values));
                }
                else if (!collection.isList())
                    throw TypeError("'loop each' with names in brackets needs a list or a map, got " + typeNameOf(collection), loop.loc);
            }
            if (collection.isList())
            {
                auto items = makeRef<ValueList>();
                items->items = collection.asList()->items;
                base[0].v = Value::makeList(std::move(items));
            }
            else if (collection.isMap() && collection.asMap()->size() <= kFewKeys)
            {
                auto keys = makeRef<ValueList>();
                keys->items.reserve(collection.asMap()->size());
                for (const std::string &name : collection.asMap()->keys())
                    keys->items.push_back(Value::makeStr(name));
                base[0].v = Value::makeList(std::move(keys));
            }
            else if (collection.isMap())
            {
                auto holder = makeRef<ObjectData>(); // of no class: a register is the only place it is ever in
                holder->origin = std::make_shared<KeyWalk>(collection.asMap());
                base[0].v = Value::makeObject(std::move(holder));
            }
            else if (collection.isStr())
            {
                base[0].v = collection;
            }
            else
            {
                throw TypeError("'loop each' needs a list, map or str, got " + typeNameOf(collection), loop.loc,
                                "use 'loop repeat' to count through a range of numbers");
            }
            base[1].v.setNumber(0);
        }

        // `[low, high]`: names in brackets, as a message shows them.
        static std::string namesText(const std::vector<DeclarationStmt> &names)
        {
            std::string text = "[";
            for (const DeclarationStmt &d : names)
                text += (text.size() > 1 ? ", " : "") + d.name;
            return utf8::clip(text + "]", utf8::kQuotedChars);
        }

        [[noreturn]] CUFF_COLD static void throwNotInParts(const std::vector<DeclarationStmt> &names, const Value &v, const SourceLocation &loc)
        {
            const size_t count = names.size();
            const std::string wanted = namesText(names) + " takes a list of " + std::to_string(count) + (count == 1 ? " item" : " items") + ", got ";
            if (!v.isList())
                throw TypeError(wanted + withArticle(v), loc);
            throw ValueError(wanted + "one of " + std::to_string(v.asList()->items.size()), loc, "there has to be one name for each item");
        }

        // The items of the list in `from` into the registers from `to` on, one for each name. In a loop over a map, `from` holds
        // the key, and the registers around it where the loop is and the values (eachPrepare).
        CUFF_NOINLINE void unpack(Reg *to, Reg *from, const Instr &ins, const void *node)
        {
            const bool inLoop = (ins.x & bc::kEachParts) != 0;
            if (inLoop && from[1].v.isList())
            {
                to[0].v.take(from[0].v);
                to[1].v.take(from[1].v.asList()->items[static_cast<size_t>(from[-1].v.asNumber()) - 1]);
                return;
            }
            const auto &names = inLoop ? static_cast<const LoopStmt *>(node)->names : static_cast<const UnpackStmt *>(node)->names;
            if (!from->v.isList() || from->v.asList()->items.size() != names.size())
                throwNotInParts(names, from->v,
                                inLoop ? static_cast<const LoopStmt *>(node)->varType.loc : startOf(*static_cast<const UnpackStmt *>(node)->value));
            // A list that nothing else holds gives its items away.
            const bool last = (ins.x & bc::kMoveSource) && from->v.asList().use_count() == 1;
            ItemVector<Value> &items = from->v.asList()->items;
            for (size_t k = 0; k < items.size(); ++k)
                CUFF_TAKE(to[k].v, items[k], last);
            if (ins.x & bc::kMoveSource)
                from->v.clear();
        }

        // The next character of a `loop each` over a text, or the next key of one over a map, into `out`; false when there is none.
        CUFF_NOINLINE bool eachOther(Reg *base, Value &out)
        {
            const size_t at = static_cast<size_t>(base[1].v.asNumber());
            if (base[0].v.isObject())
            {
                const std::vector<std::string> &keys = static_cast<const KeyWalk *>(base[0].v.asObject()->origin.get())->keys();
                if (at >= keys.size())
                    return false;
                out = Value::makeStr(keys[at]);
                base[1].v.setNumber(static_cast<double>(at + 1));
                return true;
            }
            const StrData &sd = base[0].v.asStrData();
            if (at >= sd.codepoints())
                return false;
            if (sd.ascii())
            {
                out.put(Value::makeStr(cycles_.asciiText(static_cast<unsigned char>(sd.text()[at]))));
            }
            else
            {
                const size_t start = sd.offsetOf(at), end = sd.offsetOf(at + 1); // in this order: each goes on from the last
                out = Value::makeStr(sd.text().substr(start, end - start));
            }
            base[1].v.setNumber(static_cast<double>(at + 1));
            return true;
        }

        // `fail value`: raises an Error object, or a str as the message of a new one.
        [[noreturn]] CUFF_NOINLINE void failWith(Value v, const FailStmt &f)
        {
            Value error;
            if (v.isStr())
                error = newErrorValue(v.asStr());
            else if (v.isObject() && v.asObject()->cls->isSubclassOf(errorClass_.get()))
                error = std::move(v);
            else
                throw TypeError("'fail' needs an Error or a str, got " + typeNameOf(v), whereIs(f.value.get(), f.loc),
                                "write fail \"message\", or fail Error(\"message\")");

            // What a constant holds stays as it is: the error that is raised, which gets its place and its trace, is a copy.
            if (error.asObject()->constant)
                error = ordinaryCopy(error);
            ObjectData &o = *error.asObject();
            const std::string message = displayText(o.fields[errMessageIdx_]);
            const std::string hint = displayText(o.fields[errHintIdx_]);
            const std::string code = displayText(o.fields[errCodeIdx_]);

            const std::string shown = o.cls.get() == errorClass_.get() ? message : o.cls->name + ": " + message;

            // An error that was caught and is raised again unchanged is the original error. Its backtrace goes on from where
            // it was caught, through the `fail` that raises it again.
            if (o.origin)
            {
                const CuffError &original = *static_cast<const CuffError *>(o.origin.get());
                const bool own = original.code == ErrorCode::ProgramError; // raised by `fail`, which shows the class
                if (original.message == (own ? shown : message) && original.hint == hint && (own || errorCodeTag(original.code) == code))
                {
                    ProgramError again(shown, f.loc, std::move(error), hint);
                    static_cast<CuffError &>(again) = original;
                    again.traceAt = f.loc;
                    again.traceHasAt = true;
                    throw again;
                }
            }

            // An error that has not been raised before records where it was.
            const Value &line = o.fields[errLineIdx_];
            if (!line.isNumber() || line.asNumber() == 0)
            {
                o.fields[errLineIdx_] = Value::makeNumber(f.loc.line);
                o.fields[errColumnIdx_] = Value::makeNumber(f.loc.column);
            }
            throw ProgramError(shown, f.loc, std::move(error), hint);
        }

        // ---- the machine's stack ---------------------------------------------------------------------------------

        Frame *frameAt(size_t index) const
        {
            return &frameBlocks_[index >> frameShift_][index & frameMask_];
        }

        CUFF_NOINLINE Frame *frameBlock(size_t index)
        {
            if (index == frameBlocks_.size())
                frameBlocks_.push_back(std::make_unique<Frame[]>(frameMask_ + 1));
            return frameBlocks_[index].get();
        }

        size_t frameCount() const { return top_ ? top_->number : 0; }

        // A new frame on top of `below`, the running one or null, with its place filled in and nothing else.
        CUFF_ALWAYS_INLINE Frame *pushFrame(Frame *below)
        {
            const uint32_t n = below ? below->number : 0;
            Frame *f = CUFF_LIKELY((n & frameMask_) != 0) ? below + 1 : frameBlock(n >> frameShift_);
            f->number = n + 1;
            f->segment = static_cast<uint16_t>(curSeg_);
            top_ = f;
            return f;
        }

        // Takes `f`, the running frame, off its stack; gives the one below it, or null.
        CUFF_ALWAYS_INLINE Frame *popFrame(Frame *f)
        {
            const uint32_t n = f->number - 1;
            Frame *below = CUFF_LIKELY((n & frameMask_) != 0) ? f - 1 : n ? frameAt(n - 1) : nullptr;
            top_ = below;
            return below;
        }

        Reg *segmentFor(uint32_t index, uint32_t cells)
        {
            if (index == segments_.size())
                segments_.emplace_back();
            Segment &s = segments_[index];
            if (s.size < cells)
            {
                const size_t usual = std::min<size_t>(kMaxSegmentCells, static_cast<size_t>(firstCells_) << std::min<uint32_t>(index, 6));
                s.size = std::max<size_t>(cells, usual);
                s.cells = std::make_unique<Reg[]>(s.size);
            }
            return s.cells.get();
        }

        // The frame being entered does not fit above its caller: it starts the next block of registers, and what the
        // caller put in the first `carry` of them (the receiver and the arguments) moves there.
        CUFF_NOINLINE Reg *startSegment(Reg *from, uint32_t carry, uint32_t cells)
        {
            const uint32_t seg = curSeg_ + 1;
            Reg *base = segmentFor(seg, cells);
            for (uint32_t k = 0; k < carry; ++k)
                base[k].v = std::move(from[k].v);
            curSeg_ = seg;
            segEnd_ = base + segments_[seg].size;
            return base;
        }

        // The first register above everything that is in use.
        Reg *freeCells() const
        {
            if (!top_)
                return segments_[0].cells.get();
            return top_->regs + top_->proto->numCells;
        }

        // A frame with everything filled in. What it is for is a default value, until the caller says something else.
        Frame *openFrame(Proto *p, Reg *regs, Value *ret)
        {
            const Frame *below = top_;
            Frame *f = pushFrame(top_);
            f->depth = below ? below->depth : 0;
            f->ip = p->code.data();
            f->regs = regs;
            f->proto = p;
            f->ret = ret;
            f->owner = nullptr;
            f->extra = nullptr;
            f->argc = 0;
            f->flags = bc::FrameFlags();
            return f;
        }

        // A frame for code that takes no arguments: a statement of the top level, a default value.
        Frame *enterPlain(Proto *p, Value *ret)
        {
            Reg *regs = freeCells();
            if (regs + p->numCells > segEnd_)
                regs = startSegment(nullptr, 0, p->numCells);
            Frame *f = openFrame(p, regs, ret);
            if (p->usesMeta)
                for (uint32_t k = 0; k < p->namedEnd; ++k)
                    regs[k].meta() = 0;
            return f;
        }

        // The parameters that were given are declared; every other variable of the function is not yet.
        void initMeta(Frame &f)
        {
            const Proto &p = *f.proto;
            Reg *cell = f.regs + p.paramBase;
            for (uint32_t k = 0; k < f.argc; ++k, ++cell)
                cell->meta() = p.paramMeta[k];
            for (Reg *end = f.regs + p.namedEnd; cell < end; ++cell)
                cell->meta() = 0;
        }

        static void releaseCells(Reg *cells, uint32_t n)
        {
            for (uint32_t k = 0; k < n; ++k)
                cells[k].v.release();
        }

        // Leaves the top frame: its registers give up what they hold.
        void dropFrame(Frame &f)
        {
            if (ObjectData *made = f.constructing()) // before the registers go: one of them may hold the object alone
            {
                try
                {
                    finishObject(*made); // its `init` failed, but may have handed the object on
                }
                catch (const std::bad_alloc &)
                {
                }
            }
            releaseCells(f.regs, f.proto->numCells);
            popFrame(&f);
            const uint32_t seg = top_ ? top_->segment : 0;
            if (seg != curSeg_)
            {
                curSeg_ = seg;
                segEnd_ = segments_[seg].cells.get() + segments_[seg].size;
            }
        }

        void unwindTo(size_t count)
        {
            while (frameCount() > count)
                dropFrame(*top_);
            if (uncatchable_ != kNoFrame && uncatchable_ >= count)
                uncatchable_ = kNoFrame;
        }

        // handleError for the running loop, from a function it called. A failure while the handler is found leaves the
        // loop's frames, as runLoop's own catch does.
        CUFF_NOINLINE bool catchInLoop(CuffError &e)
        {
            try
            {
                return handleError(e, loopStop_);
            }
            catch (...)
            {
                unwindTo(loopStop_);
                throw;
            }
        }

        // Finds the `or_else` that takes an error among the frames one loop is running, leaving the frames above
        // it. False when none does: the loop's frames are all left, and the error goes on to whoever ran the loop.
        // A frame the error leaves, or is caught in, stamps it with the text its locations point into, unless
        // something nearer the error already has.
        bool handleError(CuffError &e, size_t stopCount)
        {
            pendingWait_.reset(); // a native function that asked to wait and then failed is not waited for
            if (CUFF_UNLIKELY(e.argument != 0) && frameCount() > stopCount)
                pointAtArgument(e, *top_);
            while (frameCount() > stopCount)
            {
                Frame &f = *top_;
                const Proto &p = *f.proto;
                noteTrace(e, f);
                const bool barred = uncatchable_ == f.number - 1;
                if (e.recoverable && !barred)
                {
                    const uint32_t pc = static_cast<uint32_t>(f.ip - p.code.data()) - 1;
                    for (const bc::Handler &h : p.handlers)
                    {
                        if (pc < h.start || pc >= h.end || (h.type != 0 && !handlerTakes(h.type, e)))
                            continue;
                        if (!f.flags.noStamp)
                            e.attachSource(p.source);
                        f.flags.noStamp = false;
                        if (h.errCell != bc::kNoCell)
                        {
                            cellAt(f, h.errCell).v = makeErrorValue(e);
                            setRaisedTrace(cellAt(f, h.errCell).v, e);
                        }
                        f.ip = p.code.data() + h.target;
                        return true;
                    }
                }
                if (barred)
                    uncatchable_ = kNoFrame;
                if (!f.flags.noStamp)
                    e.attachSource(p.source);
                noteCaller(e);
                dropFrame(f);
            }
            return false;
        }

        // Whether the handler of an `or_else as` of this type is for the error. One that names a class that does not exist
        // takes it, and says so (ErrChk).
        CUFF_NOINLINE bool handlerTakes(uint32_t type, const CuffError &e) const
        {
            if (type < bc::kClassTypeBase)
                return type == static_cast<uint32_t>(TypeKind::Object);
            const ClassInfo *wanted = findClass(type - bc::kClassTypeBase);
            const auto *raised = dynamic_cast<const ProgramError *>(&e);
            const ClassInfo *cls = raised ? raised->payload.asObject()->cls.get() : errorClass_.get();
            return !wanted || cls->isSubclassOf(wanted);
        }

        // ---- backtraces ----------------------------------------------------------------------------------------------

        // The name a frame has in a backtrace: its function, `Class.method` for a method, `Class.field` for the default
        // value of a field, and nothing at the top level of a program or a module.
        std::string traceName(const Frame &f) const
        {
            const Proto &p = *f.proto;
            if (p.kind == Proto::Kind::Thunk)
                return fieldOfThunk(p);
            if (p.kind != Proto::Kind::Function || !p.decl)
                return std::string();
            if (p.isMethod && f.owner)
                return f.owner->name + "." + p.decl->name;
            return p.decl->name;
        }

        // `Class.field` for the compiled default value of a field: only an error looks for it, so it is searched for.
        std::string fieldOfThunk(const Proto &p) const
        {
            for (const Ref<ClassInfo> &cls : classById_)
            {
                if (!cls || !cls->runtime)
                    continue;
                const ClassRuntime &rt = runtimeOf(*cls);
                for (size_t k = 0; k < rt.inits.size() && k < cls->fields.size(); ++k)
                    if (rt.inits[k].thunk == &p)
                        return cls->name + "." + cls->fields[k].name;
            }
            return std::string();
        }

        // Adds the frame the error has reached to its backtrace, with where the error is in it: where it was raised,
        // for the frame it was raised in, and the call it came out of for each one after.
        CUFF_NOINLINE void noteTrace(CuffError &e, const Frame &f)
        {
            SourceLocation at;
            bool have = false;
            if (!e.traceStarted)
            {
                e.traceStarted = true;
                at = e.location;
                have = !f.flags.noStamp; // an error that points into the caller's text: the caller's entry has its place
            }
            else if (e.traceHasAt)
            {
                at = e.traceAt;
                have = true;
            }
            else if (f.ip > f.proto->code.data() && static_cast<Op>(f.ip[-1].op) == Op::Await)
            {
                // A task's error, handed to the frame that awaits the task: the place is the `await`.
                at = static_cast<const AwaitExpr *>(f.proto->nodes[static_cast<size_t>(f.ip - f.proto->code.data()) - 1])->loc;
                have = true;
            }
            e.traceHasAt = false;
            if (have && at.line > 0)
                e.addTrace(TraceEntry{traceName(f), at, f.proto->source, 0});
        }

        // Before a frame is left: where the error is in its caller, which is the call that made the frame.
        CUFF_NOINLINE void noteCaller(CuffError &e)
        {
            if (frameCount() < 2)
                return; // the first frame of its stack: the program's, or a task's
            // The caller's instruction, not f.callLoc(): a call the engine makes itself (an object's to_str) records the
            // function's own declaration there. That instruction is a call (to the function, or to one that showed
            // an object, such as print), or the ToStr of an f-string that showed one.
            const Frame &caller = *frameAt(top_->number - 2);
            if (caller.ip <= caller.proto->code.data())
                return;
            const Instr &ins = caller.ip[-1];
            const Op op = static_cast<Op>(ins.op);
            if (bc::isCall(op))
            {
                e.traceAt = *siteOf(*caller.proto, ins).loc;
                e.traceHasAt = true;
            }
            else if (op == Op::ToStr)
            {
                e.traceAt = static_cast<const FStringExpr *>(caller.proto->nodes[static_cast<size_t>(&ins - caller.proto->code.data())])->loc;
                e.traceHasAt = true;
            }
        }

        // An error that was raised with `fail` hands its own object to `or_else`: that object gets the
        // backtrace too, when it is an Error (every object `fail` accepts is), and what a second `fail` needs to raise the
        // same error: a copy without the object, which would hold itself.
        void setRaisedTrace(Value &v, const CuffError &e)
        {
            if (!dynamic_cast<const ProgramError *>(&e) || !v.isObject())
                return;
            ObjectData &o = *v.asObject();
            if (o.cls->isSubclassOf(errorClass_.get()) && errTraceIdx_ < o.fields.size())
            {
                o.fields[errTraceIdx_] = traceValue(e);
                o.origin = std::make_shared<CuffError>(e);
            }
        }

        // ---- calls -------------------------------------------------------------------------------------------------

        struct CallSite
        {
            const std::string *name;
            uint32_t nameId;
            const SourceLocation *loc;
        };

        // The name and the location a call instruction reports with. `await f()` reports at the `await`; a method or
        // `super` call always at its own name.
        static CallSite siteOf(const Proto &p, const Instr &ins)
        {
            const void *node = p.nodes[static_cast<size_t>(&ins - p.code.data())];
            const AwaitExpr *aw = (ins.x & bc::kCallAwaited) ? static_cast<const AwaitExpr *>(node) : nullptr;
            switch (static_cast<Op>(ins.op))
            {
            case Op::Call:
            case Op::CallF:
            case Op::CallN:
            case Op::CallC:
            case Op::CallW:
            {
                const FunctionCall &fc = aw ? *std::get_if<FunctionCall>(&aw->call->data) : *static_cast<const FunctionCall *>(node);
                return CallSite{&fc.functionName, fc.functionNameId, aw ? &aw->loc : &fc.loc};
            }
            case Op::CallM:
            {
                const MethodCall &mc = aw ? *std::get_if<MethodCall>(&aw->call->data) : *static_cast<const MethodCall *>(node);
                return CallSite{&mc.name, mc.nameId, &mc.loc};
            }
            default:
            {
                const SuperCall &sc = aw ? *std::get_if<SuperCall>(&aw->call->data) : *static_cast<const SuperCall *>(node);
                return CallSite{&sc.name, sc.nameId, &sc.loc};
            }
            }
        }

        // Where the call that made the top frame was written.
        const SourceLocation &callLocation(const Frame &f) const
        {
            if (const SourceLocation *loc = f.callLoc())
                return *loc;
            const Frame &caller = *frameAt(top_->number - 2);
            return *siteOf(*caller.proto, caller.ip[-1]).loc;
        }

        CUFF_NOINLINE void paramTypeSlow(const Proto &p, uint32_t k, const Value &v, const std::string &name, const SourceLocation &loc)
        {
            const FunctionDecl &decl = *p.decl;
            if (!typeAccepts(decl.paramTypes[k], v, loc))
                throwParamTypeMismatch(name, decl, k, v, loc);
        }

        // Only run for functions with a parameter that is not `any`, so the others pay nothing.
        template <typename LocFn>
        CUFF_ALWAYS_INLINE void checkParamTypes(const Proto &p, const Reg *args, uint32_t argc, const std::string &name, LocFn &&loc)
        {
            const uint32_t n = std::min(argc, p.nparams);
            for (uint32_t k = 0; k < n; ++k)
            {
                const uint32_t type = p.paramMeta[k] >> bc::kMetaTypeShift;
                if (type != 0 && !isKind(args[k].v, type) &&
                    !(type >= bc::kClassTypeBase && isExactly(args[k].v, type - bc::kClassTypeBase)))
                    paramTypeSlow(p, k, args[k].v, name, loc());
            }
        }

        // An async function called without `await` becomes a task: its receiver and arguments, from `base` on, are
        // kept until it first runs. The call's value, a Task, goes to `ret`; with no `ret` nothing would use it, and
        // the task is one that nothing can wait for. (No more than six arguments: one more would be passed on the
        // stack, and the loop this is called from would then give up a machine register to find its frame.)
        CUFF_NOINLINE void startAsync(const Proto &p, Reg *base, uint32_t argc, const ClassInfo *owner, Value *ret)
        {
            auto task = std::make_shared<Task>();
            task->decl = p.decl;
            Reg *args = base + p.paramBase;
            task->args.reserve(std::max(argc, 1u)); // the result takes the arguments' place
            for (uint32_t k = 0; k < argc; ++k)
                task->args.push_back(std::move(args[k].v));
            if (p.isMethod)
                task->self = base->v;
            task->owner = owner;
            task->detached = ret == nullptr;
            if (ret)
            {
                auto handle = makeRef<ObjectData>();
                handle->cls = taskClass_;
                handle->origin = task;
                handle->held = &task->result;
                *ret = Value::makeObject(std::move(handle));
            }
            link(task.get());
            ready_.push_back(task.get());
            task->keep = std::move(task);
        }

        // Enters a function whose receiver (for a method) and arguments are in consecutive registers from `base`:
        // those registers become the first of the new frame, so nothing is copied. `fr` is the running frame.
        // The new frame's `ip` is left to the caller, which may have it at hand.
        template <typename LocFn>
        CUFF_ALWAYS_INLINE Frame *enterCall(Frame &fr, Proto *p, Reg *base, uint32_t argc, Value *ret, const ClassInfo *owner, LocFn &&loc)
        {
            const uint32_t depth = fr.depth;
            if (CUFF_UNLIKELY(depth >= kMaxCallDepth))
                throwCallDepth(*p->decl, loc());
            if (CUFF_UNLIKELY(--stepsLeft_ == 0))
                stepsRanOut(loc());
            Reg *regs = base;
            if (CUFF_UNLIKELY(base + p->numCells > segEnd_))
                regs = startSegment(base, p->paramBase + argc, p->numCells);
#ifdef CUFF_VM_CHECK
            // The first register is the one that the call gives its value in, and can still hold what the last call there gave.
            for (uint32_t k = std::max(p->paramBase + argc, 1u); k < p->numCells; ++k)
                if (!regs[k].v.isPlain())
                    throw InternalEngineError("a call began with a counted value in a register", loc());
#endif
            Frame *f = pushFrame(&fr);
            f->regs = regs;
            f->proto = p;
            f->ret = ret;
            f->owner = owner;
            f->argc = argc;
            f->depth = static_cast<uint16_t>(depth + 1);
            f->flags = p->callFlags;
            if (CUFF_UNLIKELY(p->usesMeta))
                initMeta(*f);
            return f;
        }

        // Whether every call like this one passes the checks that `invoke` makes before it enters `p`, except for the types
        // of the arguments: `types` says whether those have to be looked at each time, `proven` what is known of them.
        // Whether the running code is pure is the same each time, except for a default value, which is worked out for
        // functions of both kinds.
        static bool settledCall(const Frame &fr, const Proto &p, uint32_t argc, uint16_t flags, uint32_t proven, bool &types)
        {
            types = needTypeChecks(*p.decl, argc, proven);
            return argc >= p.required && argc <= p.nparams && (!p.isAsync || (flags & bc::kCallAwaited)) &&
                   (p.isPure || (!fr.flags.isPure && fr.proto->kind != Proto::Kind::Thunk));
        }

        // What the compiler could prove of the arguments of a Call (kProvenArgs).
        static uint32_t provenArguments(const Proto &caller, const Instr &ins)
        {
            const uint32_t pc = static_cast<uint32_t>(&ins - caller.code.data());
            const auto &told = caller.provenArgs;
            const auto at = std::lower_bound(told.begin(), told.end(), std::make_pair(pc, uint32_t(0)));
            return at != told.end() && at->first == pc ? at->second : 0;
        }

        // Whether arguments of which that much is known have to be looked at in every call.
        static bool needTypeChecks(const FunctionDecl &decl, uint32_t argc, uint32_t proven)
        {
            for (uint32_t k = 0; k < argc && k < decl.paramTypes.size(); ++k)
            {
                const uint32_t type = bc::typeCode(decl.paramTypes[k]);
                if (type != 0 && (k >= bc::kProvenArgs || ((proven >> (4 * k)) & 15) != type))
                    return true;
            }
            return false;
        }

        // A Call that found a function of the program becomes a CallF, which goes straight to it, if every later one would
        // pass the same checks.
        CUFF_NOINLINE void settleCall(const Frame &fr, Instr &ins, UserFn &fn)
        {
            if (fn.replaced)
                return;
            const Proto &p = *fn.proto;
            const uint32_t proven = provenArguments(*fr.proto, ins);
            bool types = false;
            if (!settledCall(fr, p, static_cast<uint32_t>(ins.b), ins.x, proven, types))
                return;
            if (types)
                ins.x |= bc::kCallTypes;
            fn.settled = fn.proto;
            become(ins, Op::CallF);
        }

        // The compiled form for the settled calls to a function whose code went out of date or that was declared again.
        CUFF_NOINLINE Proto *settledAgain(UserFn &fn)
        {
            if (fn.replaced || !fn.decl)
                return nullptr;
            fn.proto = protoOf(*fn.decl);
            fn.settled = fn.proto;
            return fn.proto;
        }

        void become(Instr &ins, Op op)
        {
            ins.op = static_cast<uint16_t>(op);
            ins.code = compiler_.machineCode(op);
        }

        // A name of a library function that the program gives to a function or a class of its own.
        void nameTaken(uint32_t id)
        {
            if (id < freeNatives_.size())
                freeNatives_[id] = nullptr;
        }

        // A call to a user function or method: checked, then entered. Null when it became a task instead (an async
        // function that is not awaited); its result, the Task, is then already in place. `flags` is the `x` of the
        // call instruction.
        template <typename LocFn>
        CUFF_ALWAYS_INLINE Frame *invoke(Frame &fr, Proto *p, Reg *base, uint32_t argc, Value *ret, const ClassInfo *owner,
                                       const std::string &name, uint16_t flags, LocFn &&loc)
        {
            if (CUFF_UNLIKELY(fr.flags.isPure && !p->isPure))
                throwPureImpureCall(name, loc());
            Reg *args = base + p->paramBase;
            if (p->typedParams)
                checkParamTypes(*p, args, argc, name, loc);
            if (CUFF_UNLIKELY(p->isAsync && !(flags & bc::kCallAwaited)))
            {
                if (argc < p->required || argc > p->nparams)
                    throwArgumentCount(name, *p->decl, argc, loc());
                if (liveTasks_ >= limits::kMaxTasks)
                    throwSizeLimit("the number of tasks", loc());
                const bool discard = (flags & bc::kCallDiscard) != 0;
                startAsync(*p, base, argc, owner, discard ? nullptr : ret);
                if (discard)
                    ret->clear();
                return nullptr;
            }
            if (CUFF_UNLIKELY(argc < p->required || argc > p->nparams))
                throwArgumentCount(p->decl->name, *p->decl, argc, loc());
            Frame *f = enterCall(fr, p, base, argc, ret, owner, loc);
            f->ip = p->code.data();
            return f;
        }

        // A call of a library function that works on numbers with as many of them: its value takes the place of the first
        // argument. False when it has to be made in the ordinary way.
        CUFF_ALWAYS_INLINE static bool callOfNumbers(const NativeFn::OfNumbers &f, Reg *args, uint32_t argc)
        {
            if (f.count != argc || !f.fn)
                return false;
            double numbers[NativeFn::OfNumbers::kMost] = {};
            double sum = 0; // not finite if an argument is not; when it only got too large, the ordinary way is right too
            for (uint32_t k = 0; k < argc; ++k)
            {
                if (CUFF_UNLIKELY(!args[k].v.isNumber()))
                    return false;
                numbers[k] = args[k].v.asNumber();
                sum += numbers[k];
            }
            const double result = f.fn(numbers);
            if (CUFF_UNLIKELY(arith::notFinite(result) || arith::notFinite(sum)))
                return false;
            args->v.setNumber(result);
            return true;
        }

        // Runs a library function whose arguments are in the registers from `args` on; its value goes to `ret`. True when it
        // failed and an `or_else` of a frame that the loop is running took the error, false when the loop goes on.
        CUFF_NOINLINE bool callLibrary(const NativeFn &fn, Reg *args, uint32_t argc, Value *ret, const SourceLocation &loc)
        {
            Arguments arguments(&args->v, argc);
            try
            {
                Value out = fn(arguments, loc);
                releaseCells(args, argc);
                ret->take(out);
            }
            catch (CuffError &e)
            {
                releaseCells(args, argc);
                // Offered to the handlers here rather than in runLoop: unwinding a frame as large as runLoop's is
                // most of what an error costs. True, as for a frame entered, has the loop load the handler's frame.
                if (catchInLoop(e))
                {
                    if (kHoldsCheck)
                        runningNode_ = nullptr;
                    return true;
                }
                throw;
            }
            if (CUFF_UNLIKELY(pendingWait_ != nullptr))
                beginWait(ret, loc);
            return false;
        }

        // Whether it is the first position of something empty that was not found, and the position is the variable of a
        // `loop repeat` without a step: `1 ~ length(xs)`, most likely.
        CUFF_COLD static bool countsPositionsOfNothing(const CuffError &e, const Expr &index, const Proto &p)
        {
            const auto *name = std::get_if<IdentifierExpr>(&index.data);
            if (!name || e.message != "index 1 is out of range (length 0)")
                return false;
            for (size_t k = 0; k < p.code.size(); ++k)
                if (static_cast<Op>(p.code[k].op) == Op::ForPrep)
                    if (const auto &loop = *static_cast<const LoopStmt *>(p.nodes[k]); loop.repeatVarId == name->nameId && !loop.repeatStep)
                        return true;
            return false;
        }

        // An error about one argument of the call being made (CuffError::argument) is reported at that argument, and one
        // about a value in the brackets of an index or a slice at that value. Only an error that is still where the
        // instruction reports (not one from deeper inside) is moved.
        CUFF_COLD static void pointAtArgument(CuffError &e, const Frame &f)
        {
            const int which = e.argument;
            e.argument = 0;
            const Proto &p = *f.proto;
            const size_t pc = static_cast<size_t>(f.ip - p.code.data()) - 1;
            if (pc >= p.code.size() || pc >= p.nodes.size() || !p.nodes[pc])
                return;
            const Instr &ins = p.code[pc];
            const Op op = static_cast<Op>(ins.op);
            const void *node = p.nodes[pc];
            if (op == Op::Index || op == Op::IndexK || op == Op::Slice || op == Op::SetIndex)
            {
                const SourceLocation *at = nullptr;
                const Expr *part = nullptr;
                if (op == Op::Index || op == Op::IndexK)
                {
                    const IndexAccess &n = *static_cast<const IndexAccess *>(node);
                    at = &n.loc;
                    part = n.index.get();
                }
                else if (op == Op::Slice)
                {
                    const SliceAccess &n = *static_cast<const SliceAccess *>(node);
                    at = &n.loc;
                    part = which == 1 ? n.start.get() : n.end.get();
                }
                else
                {
                    const PlaceStep &n = *static_cast<const PlaceStep *>(node);
                    at = &n.loc;
                    part = n.index.get();
                }
                if (part && e.location.offset == at->offset && e.location.line == at->line)
                {
                    e.relocate(startOf(*part));
                    if (op != Op::Slice && e.code == ErrorCode::IndexOutOfRange && countsPositionsOfNothing(e, *part, p))
                        e.hint = "there is nothing to count, and `1 ~ 0` counts down: a loop over the positions ends with `by 1`, as in `1 ~ length(xs) by 1`";
                }
                return;
            }
            if (!bc::isCall(op))
                return;
            const AwaitExpr *aw = (ins.x & bc::kCallAwaited) ? static_cast<const AwaitExpr *>(node) : nullptr;
            const Expr *receiver = nullptr;
            const std::vector<std::unique_ptr<Expr>> *args = nullptr;
            if (bc::isCallByName(op))
            {
                const FunctionCall &fc = aw ? *std::get_if<FunctionCall>(&aw->call->data) : *static_cast<const FunctionCall *>(node);
                args = &fc.args;
            }
            else if (op == Op::CallM)
            {
                const MethodCall &mc = aw ? *std::get_if<MethodCall>(&aw->call->data) : *static_cast<const MethodCall *>(node);
                receiver = mc.target.get();
                args = &mc.args;
            }
            else
            {
                const SuperCall &sc = aw ? *std::get_if<SuperCall>(&aw->call->data) : *static_cast<const SuperCall *>(node);
                args = &sc.args;
            }
            const SourceLocation &site = *siteOf(p, ins).loc;
            if (e.location.offset != site.offset || e.location.line != site.line)
                return;
            // A native function reached as a method counts the value before the dot as its argument 1; the program's own
            // methods (the only ones that report ParameterTypeMismatch) count from the first argument in the brackets.
            size_t n = static_cast<size_t>(which);
            if (receiver && e.code != ErrorCode::ParameterTypeMismatch && n-- == 1)
            {
                e.relocate(startOf(*receiver));
                return;
            }
            const Expr *arg = n >= 1 && n <= args->size() ? (*args)[n - 1].get() : nullptr;
            if (arg)
                e.relocate(startOf(*arg));
        }

        // A call by a name that is no user function: a class, a native function, or nothing that can be called. True
        // when a frame was entered (a class with an `init`).
        CUFF_NOINLINE bool callOther(Frame &fr, const Instr &ins, uint32_t nameId, Reg *args, Value *ret)
        {
            const uint32_t argc = static_cast<uint32_t>(ins.b);
            if (const Ref<ClassInfo> *handle = classHandle(nameId))
            {
                if (ins.x & bc::kCallAwaited)
                {
                    const CallSite site = siteOf(*fr.proto, ins);
                    throwAwaitOnNonAsync(*site.name, *site.loc);
                }
                // A name that a class has is never a function's again.
                if (static_cast<Op>(ins.op) == Op::Call)
                {
                    Instr &here = const_cast<Instr &>(ins);
                    if (!(*handle)->init || needTypeChecks(*(*handle)->init->decl, argc, provenArguments(*fr.proto, ins)))
                        here.x |= bc::kCallTypes;
                    become(here, Op::CallC);
                    return construct(fr, ins, args);
                }
                return instantiate(fr, ins, *handle, args - 1, argc, ret); // a call inside `with` kept a register free
            }
            const CallSite site = siteOf(*fr.proto, ins);
            const SourceLocation &loc = *site.loc;
            if (const NativeFn *native = findNative(*site.name, nameId))
            {
                // The name is neither a function nor a class of the program, and until it becomes one (nameTaken) the
                // instruction can go straight to the library function.
                if (static_cast<Op>(ins.op) == Op::Call && !(ins.x & bc::kCallAwaited))
                {
                    if (nameId >= freeNatives_.size())
                        freeNatives_.resize(nameId + 1, nullptr);
                    freeNatives_[nameId] = native;
                    become(const_cast<Instr &>(ins), Op::CallN);
                }
                return callLibrary(*native, args, argc, ret, loc);
            }
            if (const Reg *var = variableNamed(fr, ins, nameId))
                throwNotCallable(*site.name, var->v, loc);
            throwUndefinedFunction(*site.name, loc, classOfMethod(fr));
        }

        // `await name(args)`: settled before the arguments are worked out.
        CUFF_NOINLINE void awaitCheck(Frame &fr, const Instr &ins, const AwaitExpr &aw)
        {
            const FunctionCall &call = *std::get_if<FunctionCall>(&aw.call->data);
            if (ins.x)
                for (int32_t holderCell : fr.proto->withLists[static_cast<size_t>(ins.c)])
                    if (const ClassInfo::Method *m = cellAt(fr, holderCell).v.asObject()->cls->findMethod(call.functionNameId))
                    {
                        if (!m->decl->isAsync)
                            throwAwaitOnNonAsync(call.functionName, aw.loc);
                        return;
                    }
            const FunctionDecl *user = findUser(call.functionNameId);
            if (user && !user->isAsync)
                throwAwaitOnNonAsync(call.functionName, aw.loc);
            if (!user && classHandle(call.functionNameId))
                throwAwaitOnNonAsync(call.functionName, aw.loc);
            if (user && fr.flags.isPure && !user->isPure)
                throwPureImpureCall(call.functionName, aw.loc);
        }

        const ClassInfo &parentOf(const Frame &fr, const SourceLocation &loc) const
        {
            if (!fr.owner || !fr.owner->parent)
                throw InternalEngineError("'super' used outside a method of a class with a parent", loc);
            return *fr.owner->parent;
        }

        // name(args) inside a `with` block: a method of the nearest `with` object that has one of that name, else an
        // ordinary call. `slot` is the register in front of the arguments, where the receiver and the result go.
        CUFF_NOINLINE bool callWith(Frame &fr, const Instr &ins, Reg *slot, uint32_t argc)
        {
            const CallSite site = siteOf(*fr.proto, ins);
            auto at = [&]() -> const SourceLocation & { return *site.loc; };
            for (int32_t holderCell : fr.proto->withLists[static_cast<size_t>(ins.c)])
            {
                const Value &holder = cellAt(fr, holderCell).v;
                const ClassInfo::Method *m = holder.asObject()->cls->findMethod(site.nameId);
                if (!m)
                    continue;
                slot->v = holder;
                if (m->decl->isPrivate && m->owner != fr.owner)
                    throwPrivate(*m->owner, *site.name, "method", *site.loc);
                return nullptr != invoke(fr, protoOf(*m->decl), slot, argc, &slot->v, m->owner, m->decl->name, ins.x, at);
            }
            if (const FunctionDecl *user = findUser(site.nameId))
                return nullptr != invoke(fr, protoOf(*user), slot + 1, argc, &slot->v, nullptr, user->name, ins.x, at);
            return callOther(fr, ins, site.nameId, slot + 1, &slot->v);
        }

        // super.name(args): `self` is in `base`, the arguments after it.
        CUFF_NOINLINE bool callSuper(Frame &fr, const Instr &ins, Reg *base, uint32_t argc)
        {
            const CallSite site = siteOf(*fr.proto, ins);
            const ClassInfo &parent = parentOf(fr, *site.loc);
            const ClassInfo::Method *m = parent.findMethod(site.nameId);
            if (!m)
                throwNoMethod(parent, *site.name, site.nameId, *site.loc);
            if (m->decl->isPrivate && m->owner != fr.owner)
                throwPrivate(*m->owner, *site.name, "method", *site.loc);
            auto at = [&]() -> const SourceLocation & { return *site.loc; };
            return nullptr != invoke(fr, protoOf(*m->decl), base, argc, &base->v, m->owner, m->decl->name, ins.x, at);
        }

        Proto *protoEntry(const FunctionDecl &decl)
        {
            std::unique_ptr<Proto> &slot = protos_[&decl];
            if (!slot)
                slot = std::make_unique<Proto>();
            return slot.get();
        }

        // receiver.name(args) for an object whose class the instruction has no record of: the method, which is recorded,
        // or null when the class has none of that name.
        CUFF_NOINLINE const ClassInfo::Method *findMethodFor(Frame &fr, const Instr &ins, const Value &receiver, bc::MethodCache &cache)
        {
            if (!receiver.isObject())
                return nullptr;
            const ClassInfo *cls = receiver.asObject()->cls.get();
            const ClassInfo::Method *m = cls->findMethod(siteOf(*fr.proto, ins).nameId);
            if (!m)
                return nullptr;
            if (m->decl->isPrivate && m->owner != fr.owner)
                throwPrivateMethod(fr, ins, *m);
            cache.cls = isOwnClass(*cls) ? cls : nullptr;
            cache.method = m;
            cache.proto = protoEntry(*m->decl);
            return m;
        }

        // The same where the method is no class's: a library function that takes the receiver first. It is run here, and
        // the result is that of callLibrary.
        CUFF_NOINLINE bool callBuiltinMethod(Frame &fr, const Instr &ins, Reg *base, uint32_t argc, bc::MethodCache &cache)
        {
            const Value &receiver = base->v;
            const uint32_t kind = static_cast<uint32_t>(receiver.type()) + 1;
            const NativeFn *const known = cache.receiver == kind ? static_cast<const NativeFn *>(cache.library) : nullptr;
            if (known && callOfNumbers(known->ofNumbers, base, argc + 1))
                return false;
            const CallSite site = siteOf(*fr.proto, ins);
            if (CUFF_LIKELY(known != nullptr))
                return callLibrary(*known, base, argc + 1, &base->v, *site.loc);
            auto it = builtinMethods_.find(site.nameId);
            if (it != builtinMethods_.end())
            {
                const unsigned bit = receiverBit(receiver.type()) | (taskOf(receiver) ? unsigned(RecvTask) : 0u);
                for (const BoundMethod &b : it->second)
                {
                    if (!(b.entry->receivers & bit))
                        continue;
                    const NativeFn *fn = findNative(b.entry->function, b.functionId);
                    if (!fn)
                        throwMethodNeedsLibrary(receiver, *site.name, *b.entry, *site.loc);
                    if (!receiver.isObject()) // what an object takes depends on more than its being one
                    {
                        cache.receiver = kind;
                        cache.library = fn;
                    }
                    return callLibrary(*fn, base, argc + 1, &base->v, *site.loc);
                }
            }
            if (receiver.isObject())
                throwNoMethod(*receiver.asObject()->cls, *site.name, site.nameId, *site.loc);
            throwNoBuiltinMethod(receiver, *site.name, *site.loc);
        }

        [[noreturn]] CUFF_COLD void throwPrivateMethod(const Frame &fr, const Instr &ins, const ClassInfo::Method &m)
        {
            const CallSite site = siteOf(*fr.proto, ins);
            throwPrivate(*m.owner, *site.name, "method", *site.loc);
        }

        // ---- making objects ----------------------------------------------------------------------------------------

        static bool literalFits(TypeKind declared, TypeKind actual)
        {
            return declared == TypeKind::Any || declared == actual;
        }

        // How each field of a class gets its first value, worked out the first time the class is used.
        CUFF_COLD void buildRuntime(const ClassInfo &cls)
        {
            auto rt = std::make_shared<ClassRuntime>();
            rt->inits.resize(cls.fields.size());
            for (size_t k = 0; k < cls.fields.size(); ++k)
            {
                const ClassInfo::Field &f = cls.fields[k];
                const Expr &e = *f.decl->defaultValue;
                const TypeKind declared = f.decl->type.kind;
                FieldInit &init = rt->inits[k];
                switch (e.kind)
                {
                case ExprKind::Number:
                    init.constant = Value::makeNumber(std::get_if<NumberLiteral>(&e.data)->value);
                    init.fits = literalFits(declared, TypeKind::Number);
                    continue;
                case ExprKind::String:
                    init.constant = Value::makeStr(std::get_if<StringLiteral>(&e.data)->shared);
                    init.fits = literalFits(declared, TypeKind::Str);
                    continue;
                case ExprKind::Bool:
                    init.constant = Value::makeBool(std::get_if<BoolLiteral>(&e.data)->value);
                    init.fits = literalFits(declared, TypeKind::Boolean);
                    continue;
                case ExprKind::Empty:
                    init.fits = literalFits(declared, TypeKind::Empty);
                    continue;
                case ExprKind::List:
                    if (std::get_if<ListLiteral>(&e.data)->elements.empty())
                    {
                        init.kind = FieldInit::NewList;
                        init.fits = literalFits(declared, TypeKind::List);
                        continue;
                    }
                    break;
                case ExprKind::Map:
                    if (std::get_if<MapLiteral>(&e.data)->pairs.empty())
                    {
                        init.kind = FieldInit::NewMap;
                        init.fits = literalFits(declared, TypeKind::Map);
                        continue;
                    }
                    break;
                default:
                    break;
                }
                std::unique_ptr<Proto> &thunk = protos_[f.decl];
                if (!thunk)
                    thunk = std::make_unique<Proto>();
                if (!thunk->ready)
                {
                    compiler_.compileThunk(e, homeOf(f.declaredIn->source), f.declaredIn->source, *thunk);
                    if (config_.onCompiled)
                        config_.onCompiled(*thunk);
                }
                init.kind = FieldInit::Thunk;
                init.thunk = thunk.get();
                init.fits = declared == TypeKind::Any;
            }
            rt->plain = std::all_of(rt->inits.begin(), rt->inits.end(),
                                    [](const FieldInit &init) { return init.kind == FieldInit::Constant && init.fits; });
            if (rt->plain)
                for (const FieldInit &init : rt->inits)
                    rt->defaults.push_back(init.constant);
            rt->hasConstantFields = std::any_of(cls.fields.begin(), cls.fields.end(), [](const ClassInfo::Field &f) { return f.isConstant; });
            cls.runtime = std::move(rt);
        }

        // A field's default value is worked out outside any method: no `self`, no private access, and no variables of
        // the code that happens to be creating the object.
        Value runThunk(Frame &fr, Proto &thunk, const Expr &value)
        {
            guardNative(value.location(), thunk.source);
            Value out;
            Frame *f = enterPlain(&thunk, &out);
            f->flags.isPure = fr.flags.isPure;
            runToEnd(top_->number - 1);
            return out;
        }

        static ClassRuntime &runtimeOf(const ClassInfo &cls)
        {
            return *static_cast<ClassRuntime *>(cls.runtime.get());
        }

        // Gives each field of a new object its default, the oldest class's fields first. The object is not reachable
        // from the program until this has finished, so a default never sees it half made.
        void fillDefaults(Frame &fr, const ClassInfo &cls, ObjectData &obj)
        {
            const ClassRuntime &rt = runtimeOf(cls);
            obj.fields.reserve(rt.inits.size());
            for (size_t k = 0; k < rt.inits.size(); ++k)
            {
                const FieldInit &init = rt.inits[k];
                const ClassInfo::Field &f = cls.fields[k];
                Value v;
                switch (init.kind)
                {
                case FieldInit::Constant:
                    v = init.constant;
                    break;
                case FieldInit::NewList:
                    v = Value::makeList(makeRef<ValueList>());
                    break;
                case FieldInit::NewMap:
                    v = Value::makeMap(makeRef<ValueMap>());
                    break;
                case FieldInit::Thunk:
                    v = runThunk(fr, *init.thunk, *f.decl->defaultValue);
                    break;
                }
                if (!init.fits)
                    checkFieldDefault(f, v);
                obj.fields.push_back(std::move(v));
            }
        }

        CUFF_NOINLINE void checkFieldDefault(const ClassInfo::Field &f, const Value &v)
        {
            try
            {
                checkDeclaredType(f.decl->type, v, f.name, f.decl->loc, "field");
            }
            catch (CuffError &e)
            {
                e.attachSource(f.declaredIn->source);
                throw;
            }
        }

        // `ClassName(args)`: make the object, give each field its default from the oldest class down, then run the
        // nearest `init` with the arguments. `self` is the register in front of the arguments. True when `init` was
        // entered: the object is the call's result once it returns, and only then does it exist for the program.
        // False when there is no `init`, and the object is already in `*ret`.
        CUFF_NOINLINE bool instantiate(Frame &fr, const Instr &ins, const Ref<ClassInfo> &handle, Reg *self, uint32_t argc,
                                       Value *ret)
        {
            auto at = [&]() -> const SourceLocation & { return *siteOf(*fr.proto, ins).loc; };
            if (CUFF_UNLIKELY(--stepsLeft_ == 0))
                stepsRanOut(at());
            const ClassInfo &cls = *handle;
            if (CUFF_UNLIKELY(!cls.runtime))
                buildRuntime(cls);
            ClassRuntime &rt = runtimeOf(cls);
            // The object keeps its class alive from here on, whatever a default value or `init` goes on to declare. The
            // defaults of a class with others than literals are worked out one by one.
            ObjectData *const obj = new ObjectData(handle, rt.defaults);
            Value object = Value::makeObject(Ref<ObjectData>(obj));
            if (!rt.plain)
                fillDefaults(fr, cls, *obj);

            const ClassInfo::Method *init = cls.init;
            if (!init)
            {
                if (argc != 0)
                    throwNoInit(cls, argc, at());
                finishObject(*obj);
                *ret = std::move(object);
                return false;
            }
            const FunctionDecl &decl = *init->decl;
            if (decl.isPrivate && init->owner != fr.owner)
                throwPrivate(*init->owner, "init", "constructor", at());
            if (fr.flags.isPure && !isPureInit(*init))
                throwPureInit(cls, at());
            Proto *p = rt.init;
            if (CUFF_UNLIKELY(!p || !p->ready))
                p = rt.init = protoOf(decl);
            // (What a CallC knows of the types is about the class that had the name first.)
            if (p->typedParams && ((ins.x & bc::kCallTypes) || static_cast<Op>(ins.op) != Op::CallC || !replacedClasses_.empty()))
                checkParamTypes(*p, self + 1, argc, cls.name, at);
            self->v.take(object);
            if (CUFF_UNLIKELY(argc < p->required || argc > p->nparams))
                throwArgumentCount(cls.name, *p->decl, argc, at());
            Frame *f = enterCall(fr, p, self, argc, ret, init->owner, at);
            f->ip = p->code.data();
            f->extra = obj;
            f->flags.kind = bc::FrameKind::Construct;
            obj->constructing = true;
            return true;
        }

        [[noreturn]] CUFF_COLD static void throwNoInit(const ClassInfo &cls, size_t argc, const SourceLocation &loc)
        {
            throw ArgumentError(cls.name + "() expects 0 argument(s), got " + std::to_string(argc), loc,
                                "the class has no 'init' method to take arguments");
        }

        // A call by the name of a class. The object is the receiver of `init`, so it goes in front of the arguments, which
        // make room (the frame has a spare register for it).
        CUFF_NOINLINE bool construct(Frame &fr, const Instr &ins, Reg *args)
        {
            const uint32_t argc = static_cast<uint32_t>(ins.b);
            for (uint32_t k = argc; k > 0; --k)
                args[k].v.take(args[k - 1].v);
            // An error leaves the arguments where they were moved to, in registers that the compiler may know to hold numbers
            // only (RegisterKinds): what is there would be written over without being let go of.
            struct Moved
            {
                Reg *args;
                uint32_t count;
                ~Moved()
                {
                    for (; count > 0; --count)
                        args[count].v.clear();
                }
            } moved{args, argc};
            const bool entered = instantiate(fr, ins, classById_[static_cast<size_t>(ins.c)], args, argc, &args->v);
            moved.count = 0;
            return entered;
        }

        // Calls a function from the engine itself (an object's `to_str`, a call a host asked for) and runs it to its end.
        void callFunction(const FunctionDecl &decl, std::vector<Value> *args, const Value *self, const ClassInfo *owner,
                          const SourceLocation &loc, Value &out)
        {
            guardNative(loc);
            Proto *p = protoOf(decl);
            const uint32_t argc = args ? static_cast<uint32_t>(args->size()) : 0;
            if (argc < p->required || argc > p->nparams)
                throwArgumentCount(decl.name, decl, argc, loc);
            if (top_ && top_->depth >= kMaxCallDepth)
                throwCallDepth(decl, loc);
            tick(loc);
            Reg *regs = freeCells();
            if (regs + p->numCells > segEnd_)
                regs = startSegment(nullptr, 0, p->numCells);
            if (self)
                regs[0].v = *self;
            for (uint32_t k = 0; k < argc; ++k)
                regs[p->paramBase + k].v = std::move((*args)[k]);
            Frame *f = openFrame(p, regs, &out);
            f->owner = owner;
            f->argc = argc;
            f->flags = p->callFlags;
            f->flags.kind = bc::FrameKind::HostCall;
            ++f->depth;
            f->extra = const_cast<SourceLocation *>(&loc);
            if (p->usesMeta)
                initMeta(*f);
            runToEnd(top_->number - 1);
        }

        // Printing an object (print, an f-string, to_str) uses its `to_str` method when the class has one.
        void display(const Value &object, std::string &out) override
        {
            const ObjectData &o = *object.asObject();
            const ClassInfo::Method *m = o.cls->toStr;
            if (!m)
            {
                out += '<';
                out += o.cls->name;
                out += '>';
                return;
            }
            const FunctionDecl &decl = *m->decl;
            try
            {
                Value text;
                callFunction(decl, nullptr, &object, m->owner, decl.loc, text);
                if (!text.isStr())
                    throw TypeError("to_str() of class '" + o.cls->name + "' must return a str, got " + typeNameOf(text), decl.loc);
                out += text.asStr();
            }
            catch (CuffError &e)
            {
                e.attachSource(decl.source);
                throw;
            }
        }

        // ---- tasks -------------------------------------------------------------------------------------------------
        //
        // One task runs at a time, and it runs until it waits: for another task (`await`), or inside a library
        // function that hands the machine a Wait (time_sleep, a network request). It is then set aside with its
        // stack, the next task that can run is taken up, and when none can the machine waits for the earliest thing
        // a waiting task waits for. Nothing here uses a thread.
        //
        // Setting a task aside means returning from runLoop with its frames left in place. That works when the
        // scheduler itself made the call (resume). When the loop was entered from C++ for something else (a
        // statement of the top level, a module, a default value, a `to_str` run by a native function), that C++ is
        // still on the native stack and has to get its answer, so the wait happens right there (waitHere): the
        // other tasks run from inside it until the task can go on. Such a task is `pinned`.

        void saveStack(Stack &s)
        {
            s.frameBlocks = std::move(frameBlocks_);
            s.top = top_;
            s.segments = std::move(segments_);
            s.curSeg = curSeg_;
            s.segEnd = segEnd_;
            s.uncatchable = uncatchable_;
            s.firstCells = firstCells_;
            s.frameShift = frameShift_;
        }

        void loadStack(Stack &s)
        {
            frameBlocks_ = std::move(s.frameBlocks);
            top_ = s.top;
            segments_ = std::move(s.segments);
            curSeg_ = s.curSeg;
            segEnd_ = s.segEnd;
            uncatchable_ = s.uncatchable;
            firstCells_ = s.firstCells;
            frameShift_ = s.frameShift;
            frameMask_ = (size_t(1) << frameShift_) - 1;
        }

        void switchTo(Task *task)
        {
            if (task == current_)
                return;
            saveStack(current_->stack);
            loadStack(task->stack);
            current_ = task;
        }

        void link(Task *task)
        {
            task->next = liveHead_;
            task->prev = nullptr;
            if (liveHead_)
                liveHead_->prev = task;
            liveHead_ = task;
            ++liveTasks_;
        }

        void unlink(Task *task)
        {
            if (task->prev)
                task->prev->next = task->next;
            else
                liveHead_ = task->next;
            if (task->next)
                task->next->prev = task->prev;
            task->prev = task->next = nullptr;
            --liveTasks_;
        }

        // The task behind a Task value, or null when the value is not one.
        Task *taskOf(const Value &v) const
        {
            if (!v.isObject())
                return nullptr;
            const ObjectData &o = *v.asObject();
            if (!o.origin || !o.cls->isSubclassOf(taskClass_.get()))
                return nullptr;
            return static_cast<Task *>(o.origin.get());
        }

        // The text the frame that is running on the loaded stack was written in.
        SourceRef runningSource() const
        {
            return top_ ? top_->proto->source : SourceRef();
        }

        // The running task is about to wait. A task of its own is set aside; there may only be so many of those.
        // What can fail comes first (the limit here, then the caller's entries in the lists that waiting goes by),
        // and noteWaiting, which cannot, last: a failure halfway leaves no task that waits for nothing.
        void checkMayWait(const SourceLocation &loc) const
        {
            if (current_ != &mainTask_ && waitingTasks_ >= limits::kMaxWaitingTasks)
                throwSizeLimit("the number of tasks that are waiting", loc);
        }

        void noteWaiting(const SourceLocation &loc) noexcept
        {
            Task *me = current_;
            me->waitLoc = &loc;
            me->waitSource = runningSource();
            me->state = Task::State::Waiting;
            if (me != &mainTask_)
                ++waitingTasks_;
            suspend_ = true;
        }

        // `await value`: the value must be a task. False when the task has finished and its result is in `slot`;
        // true when the running task has to wait for it.
        CUFF_NOINLINE bool awaitTask(Value &slot, const AwaitExpr &aw)
        {
            Task *task = taskOf(slot);
            if (!task)
                throw CuffRuntimeError(ErrorCode::AwaitOnNonAsync,
                                       "'await' cannot wait for " + withArticle(slot, " value") + ": it needs a task, or a call of an async function",
                                       aw.loc, "a task is what a call of an async function gives when it is written without 'await'");
            switch (task->state)
            {
            case Task::State::Done:
            {
                Value result = task->result[0]; // the slot may hold the last Task value, which keeps the task
                slot = std::move(result);
                return false;
            }
            case Task::State::Failed:
                task->observed = true;
                raiseCopy(task->error);
            default:
                break;
            }
            if (task == current_)
                throw CuffRuntimeError(ErrorCode::TaskDeadlock, "a task cannot wait for itself", aw.loc);
            checkMayWait(aw.loc);
            task->waiters.push_back(current_);
            noteWaiting(aw.loc);
            current_->resumeSlot = &slot;
            current_->awaiting = task;
            return true;
        }

        // A native function handed over something to wait for. When it is over already the call simply has its
        // value; otherwise the running task waits, and the value goes to `ret` when it is taken up again.
        CUFF_NOINLINE void beginWait(Value *ret, const SourceLocation &loc)
        {
            std::unique_ptr<Wait> wait = std::move(pendingWait_);
            const bool admitted = !wait->usesSocket() || socketWaits_.size() < limits::kMaxOpenRequests;
            if (admitted && wait->advance())
            {
                *ret = wait->finish(loc);
                return;
            }
            checkMayWait(loc);
            Task *me = current_;
            me->wait = std::move(wait);
            try
            {
                if (admitted)
                    watch(me);
                else
                    socketQueue_.push_back(me);
            }
            catch (...)
            {
                me->wait.reset();
                throw;
            }
            me->resumeSlot = ret;
            noteWaiting(loc);
        }

        // Enters a waiting task's Wait in the lists the machine waits by.
        void watch(Task *task)
        {
            // Both lists or neither: a task that is in one of them only would be looked for in the other.
            const Wait &wait = *task->wait;
            const bool socket = wait.usesSocket() && !task->socketOpen;
            if (socket)
                socketWaits_.push_back(task);
            try
            {
                task->timer = timers_.emplace(wait.wakeAt(), task);
            }
            catch (...)
            {
                if (socket)
                    socketWaits_.pop_back();
                throw;
            }
            task->timed = true;
            if (socket)
                task->socketOpen = true;
        }

        void unwatch(Task *task)
        {
            if (task->timed)
            {
                timers_.erase(task->timer);
                task->timed = false;
            }
            if (task->socketOpen)
            {
                task->socketOpen = false;
                auto open = std::find(socketWaits_.begin(), socketWaits_.end(), task);
                if (open != socketWaits_.end())
                    socketWaits_.erase(open);
            }
            else
            {
                auto queued = std::find(socketQueue_.begin(), socketQueue_.end(), task);
                if (queued != socketQueue_.end())
                    socketQueue_.erase(queued);
            }
        }

        // What `task` waited for has happened (its value or its error is in place): it can go on.
        void wake(Task *task)
        {
            task->awaiting = nullptr;
            if (task != &mainTask_)
                --waitingTasks_;
            if (task->pinned)
            {
                task->woken = true;
                task->state = Task::State::Running; // it goes on as soon as the run that waits for it gets its turn
                return;
            }
            task->state = Task::State::Ready;
            ready_.push_back(task);
        }

        void advanceWait(Task *task)
        {
            while (task)
                task = advanceOnce(task);
        }

        // Tries a waiting task's Wait again. When it is over, its value or its error is handed to the task, and the next one
        // that has been waiting for room for its socket is given, to be tried in turn.
        Task *advanceOnce(Task *task)
        {
            bool over = true;
            try
            {
                over = task->wait->advance();
                if (over)
                    *task->resumeSlot = task->wait->finish(*task->waitLoc);
            }
            catch (CuffError &e)
            {
                e.attachSource(task->waitSource);
                task->resumeError = std::current_exception();
            }
            if (!over)
            {
                // What it waits on may have changed: another socket, a later time.
                if (task->timed)
                {
                    timers_.erase(task->timer);
                    task->timed = false;
                }
                task->timer = timers_.emplace(task->wait->wakeAt(), task);
                task->timed = true;
                return nullptr;
            }
            const bool hadSocket = task->socketOpen;
            unwatch(task);
            task->wait.reset();
            wake(task);
            if (!hadSocket || socketQueue_.empty())
                return nullptr;
            Task *next = socketQueue_.front();
            socketQueue_.pop_front();
            watch(next);
            return next;
        }

        // The stack a task starts on. Finished tasks leave theirs for the next, so a program whose tasks run one
        // after another allocates one.
        void giveStack(Task &task)
        {
            if (spareStacks_.empty())
                return;
            task.stack = std::move(spareStacks_.back());
            spareStacks_.pop_back();
        }

        void takeStackBack(Task &task)
        {
            if (spareStacks_.size() < 8 && !task.stack.top && !task.stack.segments.empty())
            {
                task.stack.uncatchable = kNoFrame;
                task.stack.curSeg = 0;
                task.stack.segEnd = task.stack.segments[0].cells.get() + task.stack.segments[0].size;
                spareStacks_.push_back(std::move(task.stack));
            }
            task.stack = Stack();
        }

        // Enters the function of a task that runs for the first time. Its stack is the loaded one.
        void enterTask(Task &task)
        {
            const FunctionDecl &decl = *task.decl;
            try
            {
                if (segments_.empty())
                {
                    segmentFor(0, firstCells_);
                    segEnd_ = segments_[0].cells.get() + segments_[0].size;
                }
                Proto *p = protoOf(decl);
                tick(decl.loc);
                Reg *regs = segments_[0].cells.get();
                if (regs + p->numCells > segEnd_)
                {
                    segments_[0] = Segment();
                    regs = segmentFor(0, p->numCells);
                    segEnd_ = regs + segments_[0].size;
                }
                const uint32_t argc = static_cast<uint32_t>(task.args.size());
                if (decl.isMethod)
                    regs[0].v = std::move(task.self);
                for (uint32_t k = 0; k < argc; ++k)
                    regs[p->paramBase + k].v = std::move(task.args[k]);
                task.result = std::move(task.args);
                task.result.clear();
                task.result.resize(1);
                Frame *f = openFrame(p, regs, task.result.data());
                f->owner = task.owner;
                f->extra = const_cast<SourceLocation *>(&decl.loc);
                f->argc = argc;
                f->flags = p->callFlags;
                f->flags.kind = bc::FrameKind::HostCall;
                f->depth = 1;
                if (p->usesMeta)
                    initMeta(*f);
            }
            catch (CuffError &e)
            {
                e.attachSource(decl.source);
                throw;
            }
        }

        // Runs `task` until it finishes or waits again. An error that ends the whole program is thrown on.
        void resume(Task *task)
        {
            Task *const previous = current_;
            const bool first = task->state == Task::State::Queued;
            if (first)
                giveStack(*task);
            switchTo(task);
            task->state = Task::State::Running;
            bool finished = false;
            try
            {
                if (first)
                    enterTask(*task);
                resumeError_ = std::exchange(task->resumeError, nullptr);
                finished = runLoop(0);
            }
            catch (CuffError &e)
            {
                resumeError_ = nullptr;
                unwindTo(0);
                switchTo(previous);
                if (taskFailed(task, e))
                    throw;
                return;
            }
            catch (...)
            {
                resumeError_ = nullptr;
                unwindTo(0);
                switchTo(previous);
                throw;
            }
            switchTo(previous);
            if (finished)
                taskFinished(task);
        }

        void taskFinished(Task *task)
        {
            task->state = Task::State::Done;
            for (Task *waiter : task->waiters)
            {
                *waiter->resumeSlot = task->result[0];
                wake(waiter);
            }
            task->waiters = std::vector<Task *>();
            retire(task);
        }

        // True when the error must end the program: it is one no `or_else` may catch (a budget), or it happened in
        // a task that has no Task value, so that nothing could ever receive it.
        bool taskFailed(Task *task, CuffError &e)
        {
            task->state = Task::State::Failed;
            task->error = std::current_exception();
            bool fatal = !e.recoverable;
            if (!fatal && task->waiters.empty())
            {
                if (task->detached)
                {
                    e.recoverable = false;
                    fatal = true;
                }
                else
                {
                    unobserved_.push_back(task->keep);
                }
            }
            if (!fatal)
            {
                for (Task *waiter : task->waiters)
                {
                    task->observed = true;
                    waiter->resumeError = task->error;
                    wake(waiter);
                }
            }
            task->waiters = std::vector<Task *>();
            retire(task);
            return fatal;
        }

        // A task that has finished gives up its stack and its place among the live ones. This may be the end of it,
        // when no Task value refers to it.
        void retire(Task *task)
        {
            takeStackBack(*task);
            unlink(task);
            std::shared_ptr<Task> last = std::move(task->keep);
        }

        // Does one thing: runs the next task that can run, or waits for the earliest thing a waiting task waits
        // for. False when there is neither, so nothing more can happen until the caller itself goes on.
        bool runOnce()
        {
            if (!ready_.empty())
            {
                Task *task = ready_.front();
                ready_.pop_front();
                resume(task);
                return true;
            }
            if (timers_.empty())
                return false;

            using Clock = Wait::Clock;
            Clock::time_point until = timers_.begin()->first;
            if (timed_ && deadline_ < until)
                until = deadline_;
            const Clock::time_point now = Clock::now();
            int ms = 0;
            if (until > now)
            {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - now).count() + 1;
                ms = static_cast<int>(std::min<long long>(left, 60000));
            }

            pollItems_.clear();
            SocketPoller poller = nullptr;
            for (Task *task : socketWaits_)
            {
                const Wait &wait = *task->wait;
                if (wait.socket() < 0)
                    continue;
                pollItems_.push_back(SocketWait{wait.socket(), wait.wantsWrite(), false});
                poller = wait.poller();
            }
            if (poller)
                poller(pollItems_.data(), pollItems_.size(), ms);
            else if (ms > 0)
                sleepMilliseconds(ms);

            const Clock::time_point after = Clock::now();
            if (timed_ && after > deadline_)
            {
                // Reported where the program is waiting: in the task that waits here, else in the one that waits longest.
                const Task *at = current_->state == Task::State::Waiting ? current_ : timers_.begin()->second;
                try
                {
                    checkDeadline(*at->waitLoc);
                }
                catch (CuffError &e)
                {
                    e.attachSource(at->waitSource);
                    throw;
                }
            }

            // The tasks to look at: those whose socket is ready, and those whose time has come. They are gathered
            // first, because looking at one changes the lists.
            std::vector<Task *> due;
            size_t item = 0;
            for (Task *task : socketWaits_)
            {
                if (task->wait->socket() < 0)
                    continue;
                if (item < pollItems_.size() && pollItems_[item].ready)
                    due.push_back(task);
                ++item;
            }
            for (auto it = timers_.begin(); it != timers_.end() && it->first <= after; ++it)
                if (std::find(due.begin(), due.end(), it->second) == due.end())
                    due.push_back(it->second);
            for (Task *task : due)
                if (task->wait)
                    advanceWait(task);
            return true;
        }

        // The running task has to wait, and it is pinned: the other tasks run from here until it can go on. An error
        // that is the task's own (nothing it waits for can happen any more) is left for the loop to raise at the
        // instruction that waits, where an `or_else` around it can catch it; what is thrown from here ends the program.
        CUFF_NOINLINE void waitHere()
        {
            Task *const me = current_;
            me->pinned = true;
            try
            {
                if (stackPointer() < stackLimit_)
                {
                    cancelWait(me);
                    resumeError_ = std::make_exception_ptr(
                        StackOverflowError("native stack budget exhausted — calls and blocks are nested too deeply", *me->waitLoc));
                }
                else
                {
                    while (!me->woken)
                    {
                        if (runOnce())
                            continue;
                        cancelWait(me);
                        resumeError_ = std::make_exception_ptr(
                            CuffRuntimeError(ErrorCode::TaskDeadlock, "this waits for something that cannot happen: every task is waiting",
                                             *me->waitLoc, "a task that waits for another, which waits for it in turn, never finishes"));
                        break;
                    }
                    if (me->woken)
                        resumeError_ = std::exchange(me->resumeError, nullptr);
                }
            }
            catch (CuffError &e)
            {
                e.attachSource(me->waitSource);
                me->pinned = me->woken = false;
                cancelWait(me);
                throw;
            }
            catch (...)
            {
                me->pinned = me->woken = false;
                cancelWait(me);
                throw;
            }
            me->pinned = me->woken = false;
            me->state = Task::State::Running;
            me->waitLoc = nullptr;
            me->waitSource.reset();
        }

        // Takes a task that will not go on waiting out of what it waited for.
        void cancelWait(Task *task)
        {
            if (task->state != Task::State::Waiting)
                return;
            if (task->awaiting)
            {
                std::vector<Task *> &waiters = task->awaiting->waiters;
                waiters.erase(std::remove(waiters.begin(), waiters.end(), task), waiters.end());
                task->awaiting = nullptr;
            }
            if (task->wait)
            {
                unwatch(task);
                task->wait.reset();
            }
            task->resumeError = nullptr;
            task->state = Task::State::Running;
            if (task != &mainTask_)
                --waitingTasks_;
        }

        // Runs the loop for the top frame until that frame has finished, however often the task has to wait on
        // the way. For a run of the loop that C++ needs the result of.
        void runToEnd(size_t stopCount)
        {
#if defined(__EMSCRIPTEN__)
            struct Nesting
            {
                size_t &count;
                explicit Nesting(size_t &c) : count(c) { ++count; }
                ~Nesting() { --count; }
            } nesting(nestedRuns_);
#endif
#if defined(_MSC_VER)
            // MSVC runs a catch block on top of the frames the exception came from and frees them only when the
            // block ends, so each nested run's catch that throws again would keep every deeper run's frames: an
            // E4-017 from deep in to_str or default values overflowed the stack on its way out. Taking it here and
            // throwing it again after the catch block lets the frames go at each level.
            std::exception_ptr failed;
            try
            {
                runNested(stopCount);
            }
            catch (...)
            {
                failed = std::current_exception();
            }
            if (failed)
                std::rethrow_exception(failed);
#else
            runNested(stopCount);
#endif
        }

        void runNested(size_t stopCount)
        {
            while (!runLoop(stopCount))
            {
                try
                {
                    waitHere();
                }
                catch (...)
                {
                    unwindTo(stopCount);
                    throw;
                }
            }
        }

        // The end of a program: every task that is still alive runs to its end. Then an error that a task ended
        // with and that no `await` received is the program's error.
        void finishTasks()
        {
            while (liveTasks_ != 0)
            {
                if (runOnce())
                    continue;
                // Nothing can run and nothing is being waited for, yet tasks remain: each waits for another.
                const Task *stuck = liveHead_;
                while (stuck->next)
                    stuck = stuck->next; // the oldest
                CuffRuntimeError e(ErrorCode::TaskDeadlock, "the program ended while a task was still waiting for a task that cannot finish",
                                   stuck->waitLoc ? *stuck->waitLoc : stuck->decl->loc,
                                   "a task that waits for another, which waits for it in turn, never finishes");
                e.attachSource(stuck->waitLoc ? stuck->waitSource : stuck->decl->source);
                throw e;
            }
            for (const std::shared_ptr<Task> &task : unobserved_)
                if (!task->observed)
                {
                    const std::exception_ptr error = task->error;
                    unobserved_.clear();
                    std::rethrow_exception(error);
                }
            unobserved_.clear();
        }

        // After an error has ended the run: what is left of the tasks is cleared away. Nothing of them runs again.
        void abandonTasks()
        {
            switchTo(&mainTask_);
            pendingWait_.reset();
            resumeError_ = nullptr;
            suspend_ = false;
            ready_.clear();
            timers_.clear();
            socketWaits_.clear();
            socketQueue_.clear();
            unobserved_.clear();
            while (liveHead_)
            {
                Task *task = liveHead_;
                // Its frames are left the way an error leaves them, so that an object whose `init` was running is
                // not kept marked as being made.
                if (task->stack.top != 0)
                {
                    switchTo(task);
                    unwindTo(0);
                    switchTo(&mainTask_);
                }
                task->waiters.clear();
                task->wait.reset();
                task->stack = Stack();
                // What it holds goes while the tasks among that are still kept here: a row of tasks, each an argument of
                // the next, would otherwise be let go one inside the other.
                task->args.clear();
                task->self = Value();
                unlink(task);
                std::shared_ptr<Task> last = std::move(task->keep);
            }
            waitingTasks_ = 0;
            mainTask_.pinned = mainTask_.woken = false;
            mainTask_.state = Task::State::Running;
            mainTask_.awaiting = nullptr;
            mainTask_.wait.reset();
            mainTask_.waiters.clear();
            mainTask_.resumeError = nullptr;
            mainTask_.timed = mainTask_.socketOpen = false;
        }

        void waitFor(std::unique_ptr<Wait> wait) override
        {
            pendingWait_ = std::move(wait);
        }

        // ---- statements that are not worth an instruction of their own ----------------------------------------------

        [[noreturn]] CUFF_COLD void raise(Frame &fr, bc::RaiseKind kind, const void *node)
        {
            switch (kind)
            {
            case bc::RaiseKind::ConstantName:
            {
                const auto &d = *static_cast<const DeclarationStmt *>(node);
                throwConstantName(d.name, d.nameLoc);
            }
            case bc::RaiseKind::ConstantAssign:
            {
                const auto &as = *static_cast<const AssignStmt *>(node);
                throwConstantChange(as.target.name, as.loc);
            }
            case bc::RaiseKind::ConstantCollection:
            {
                const auto &co = *static_cast<const CollectionOpStmt *>(node);
                throwConstantChange(co.target.name, co.loc);
            }
            case bc::RaiseKind::PureFieldWrite:
                throwPureFieldWrite(static_cast<const AssignStmt *>(node)->loc);
            case bc::RaiseKind::PureFieldWriteCollection:
                throwPureFieldWrite(static_cast<const CollectionOpStmt *>(node)->loc);
            case bc::RaiseKind::LoopConstant:
                throwLoopConstant(*static_cast<const LoopStmt *>(node));
            case bc::RaiseKind::NothingReturned:
            {
                const FunctionDecl &decl = *fr.proto->decl;
                throwReturnMismatch(decl, nullptr, node ? static_cast<const ReturnStmt *>(node)->loc : decl.nameLoc);
            }
            case bc::RaiseKind::StopOutsideLoop:
            case bc::RaiseKind::SkipOutsideLoop:
            case bc::RaiseKind::ReturnOutsideFunction:
                break;
            }
            // `return`, `stop` or `skip` with no function or loop to take it ends the function or program it is in:
            // an `or_else` of that same code does not catch it, one around the call does.
            uncatchable_ = top_->number - 1;
            if (kind == bc::RaiseKind::ReturnOutsideFunction)
                throwOutsideOf(ErrorCode::ReturnOutsideFunction, kReturnOutsideFunction, static_cast<const ReturnStmt *>(node)->loc);
            if (kind == bc::RaiseKind::SkipOutsideLoop)
                throwOutsideOf(ErrorCode::StopOutsideLoop, kSkipOutsideLoop, static_cast<const SkipStmt *>(node)->loc);
            throwOutsideOf(ErrorCode::StopOutsideLoop, kStopOutsideLoop, static_cast<const StopStmt *>(node)->loc);
        }

        static constexpr const char *kReturnOutsideFunction = "'return' cannot be used outside of a function";
        static constexpr const char *kStopOutsideLoop = "'stop' cannot be used outside of a loop";
        static constexpr const char *kSkipOutsideLoop = "'skip' cannot be used outside of a loop";

        [[noreturn]] CUFF_COLD static void throwOutsideOf(ErrorCode code, const char *message, const SourceLocation &loc)
        {
            throw CuffRuntimeError(code, message, loc);
        }

        CUFF_NOINLINE static void globalCheck(bool inFunction, bool isPure, const GlobalStmt &g)
        {
            if (!inFunction)
                throw CuffRuntimeError(ErrorCode::InvalidGlobalDeclaration, "'global' can only be used inside a function body", g.loc,
                                       "at the top level, every variable is already global");
            if (isPure)
                throwPureGlobalAccess(g.names.front().name, g.names.front().loc);
        }

        // A parameter's default value, once worked out, is checked against the parameter's type. The error is the
        // caller's: it is reported at the call.
        CUFF_NOINLINE void checkDefault(Frame &fr, uint32_t index, const Value &v)
        {
            const FunctionDecl &decl = *fr.proto->decl;
            fr.flags.noStamp = true;
            const SourceLocation &loc = callLocation(fr);
            if (!typeAccepts(decl.paramTypes[index], v, loc))
                throwParamTypeMismatch(decl.name, decl, index, v, loc);
            fr.flags.noStamp = false;
        }

        // ---- the loop ----------------------------------------------------------------------------------------------

        CUFF_ALWAYS_INLINE static bool truthy(const Value &v)
        {
            return v.isBool() ? v.asBool() : v.truthy();
        }

        // The value that the statement `at` is part of overwrites next with the value in register `out`, when that is a
        // global, a field or an item, and the write cannot fail; otherwise null. `value` is of the type to be written.
        const Value *placeOverwritten(const Instr *at, const Value &out, const Value &value)
        {
            Frame &f = *top_;
            const Instr *n = at + 1;
            // A function reads the global whose field or item it writes just before the write.
            const Instr *load = static_cast<Op>(n->op) == Op::GetG ? n++ : nullptr;
            const auto reg = [&](int32_t off) -> const Value &
            { return load && load->a == off ? f.proto->gcells[static_cast<size_t>(load->b)]->v : cellAt(f, off).v; };
            switch (static_cast<Op>(n->op))
            {
            case Op::SetG:
            case Op::SetGU:
                // The value fits SetG's type: the global holds one like it.
                return &reg(n->b) == &out ? &f.proto->gcells[static_cast<size_t>(n->a)]->v : nullptr;
            case Op::SetField:
            {
                const Value &holder = reg(n->a);
                if (&reg(n->b) != &out || !holder.isObject())
                    return nullptr;
                const ObjectData &o = *holder.asObject();
                const bc::FieldCache &cache = f.proto->fieldCaches[static_cast<size_t>(n->c)];
                return o.cls.get() == cache.cls && !o.constant && fits(cache.type, value) ? &o.fields[cache.index] : nullptr;
            }
            case Op::SetIndex:
                return &reg(n->c) == &out ? replaceableItem(reg(n->a), reg(n->b)) : nullptr;
            case Op::PlaceSet:
            {
                if (&reg(n->b) != &out)
                    return nullptr;
                const Place &pl = static_cast<const AssignStmt *>(f.proto->nodes[static_cast<size_t>(n - f.proto->code.data())])->target;
                // An error here is the one that the instruction itself would raise.
                const PlaceRoot root = placeRoot(f, static_cast<bc::RootKind>(n->x & bc::kRootMask), n->c, pl, false);
                return replaceableAt(root, pl, &cellAt(f, n->a), value);
            }
            default:
                return nullptr;
            }
        }

        // Whether `x = x + more` may add to the value of `x` where it is: `l` is the only holder (`holders` is 1) and is
        // overwritten or used up here, or there is one more holder, which is about to be overwritten with the result.
        // That one is `out`, or a global, a field or an item that `l` was read from and the next instruction writes.
        // An `l` that lives on is a variable of the program (`b.items = xs + more`), which must keep what it holds.
        // `r` is what is added to it.
        bool soleHolder(long holders, const Value &out, const Value &l, const Value &r, const Instr *at)
        {
            const bool usedUp = (at->x & bc::kMoveSource) != 0;
            if (&out != &l && !usedUp)
                return false;
            if (holders == 1)
                return true;
            if (holders != 2)
                return false;
            const auto same = [&l](const Value &v)
            { return v.type() == l.type() && (l.isStr() ? v.asStrPtr() == l.asStrPtr() : v.asList() == l.asList()); };
            if (usedUp && same(out))
                return true;
            const Value *place = placeOverwritten(at, out, l);
            if (!place || place == &r || !same(*place))
                return false;
            // `g[1] = g[1] + g`: what is added holds the place, and with it `l`, whose old value it has to keep.
            return !r.isList() || std::none_of(r.asList()->items.begin(), r.asList()->items.end(), same);
        }

        CUFF_NOINLINE void binarySlow(Value &out, const BinaryOp &b, const Value &l, const Value &r, const Instr *at)
        {
            // `t = t + more` and `xs = xs + more`, where nothing else holds the str or the list of `t` or `xs`: it is
            // added to where it is, so a loop that builds one piece by piece copies it once and not once per piece. Any
            // other value holding it (another variable, an element, a loop over it, a constant of the program, a caller's
            // argument) makes a new one, so what such a holder sees never changes.
            if (b.op == BinOp::Add && &l != &r)
            {
                if (l.isStr() && r.isStr() && l.asStrPtr() != r.asStrPtr() && soleHolder(l.asStrPtr().use_count(), out, l, r, at))
                {
                    checkStringSize(l.asStr().size() + r.asStr().size(), b.loc);
                    const_cast<StrData &>(l.asStrData()).append(r.asStr()); // made by makeStr: not a const object
                    if (&out != &l)
                        CUFF_TAKE(out, const_cast<Value &>(l), at->x & bc::kMoveSource);
                    return;
                }
                if (l.isList() && r.isList() && l.asList() != r.asList() && !l.asList()->constant &&
                    soleHolder(l.asList().use_count(), out, l, r, at))
                {
                    ItemVector<Value> &items = l.asList()->items;
                    const ItemVector<Value> &more = r.asList()->items;
                    checkCollectionSize(items.size() + more.size(), b.loc);
                    items.insert(items.end(), more.begin(), more.end());
                    if (&out != &l)
                        CUFF_TAKE(out, const_cast<Value &>(l), at->x & bc::kMoveSource);
                    return;
                }
            }
            const bool turned = (at->x & bc::kConstantLeft) != 0;
            Value v = evalBinaryOpSlow(b, turned ? r : l, turned ? l : r);
            out = std::move(v);
        }

        // Below these sizes a copy is as quick as what saves it. The checking build has none, so that every test goes the way
        // of the large ones.
#ifdef CUFF_VM_CHECK
        static constexpr size_t kShortText = 0, kShortList = 0, kFewKeys = 0;
#else
        static constexpr size_t kShortText = 256, kShortList = 16, kFewKeys = 16;
#endif

        // Whether JoinPart puts the parts of `x + a + b` together before `x` is added to: when `x` is a text, or a list and
        // the instruction says that lists can wait. A short `x` is copied sooner than the parts are put together. The answer
        // is the same until JoinEnd, since `x` is.
        CUFF_ALWAYS_INLINE static bool joinsParts(const Value &x, const Instr &ins)
        {
            if (x.isStr())
                return x.asStr().size() >= kShortText;
            return x.isList() && (ins.x & bc::kJoinLists) && x.asList()->items.size() >= kShortList;
        }

        // Adds `part` to those already in `joined`. It fails where, and as, `x + ... + part` would.
        CUFF_NOINLINE void joinPart(Value &joined, const BinaryOp &b, const Value &x, Value &part, const Instr &ins)
        {
            if (part.type() != x.type())
                evalBinaryOpSlow(b, x, part); // an error
            const bool first = (ins.x & bc::kJoinFirst) != 0;
            if (x.isStr())
            {
                const std::string &more = part.asStr();
                checkStringSize(x.asStr().size() + (first ? 0 : joined.asStr().size()) + more.size(), b.loc);
                if (!first)
                {
                    if (joined.asStrPtr().use_count() == 1)
                    {
                        const_cast<StrData &>(joined.asStrData()).append(more);
                        return;
                    }
                    std::string text;
                    text.reserve(joined.asStr().size() + more.size());
                    text.append(joined.asStr()).append(more);
                    joined = Value::makeStr(std::move(text));
                    return;
                }
            }
            else
            {
                const ItemVector<Value> &more = part.asList()->items;
                checkCollectionSize(x.asList()->items.size() + (first ? 0 : joined.asList()->items.size()) + more.size(), b.loc);
                if (!first)
                {
                    if (joined.asList().use_count() != 1)
                    {
                        auto own = makeRef<ValueList>();
                        own->items = joined.asList()->items;
                        joined = Value::makeList(std::move(own));
                    }
                    ItemVector<Value> &items = joined.asList()->items;
                    items.insert(items.end(), more.begin(), more.end());
                    return;
                }
            }
            CUFF_TAKE(joined, part, ins.x & bc::kJoinTake);
        }

        CUFF_NOINLINE static bool orderedSlow(const BinaryOp &b, const Value &l, const Value &r)
        {
            return compareOrdered(b.op, l, r, b.loc).asBool();
        }

        [[noreturn]] CUFF_COLD static void throwMapKey(const SourceLocation &loc) { throw TypeError("map keys must be strings", loc); }

        [[noreturn]] CUFF_COLD static void throwNegate(const Value &v, const UnaryOp &u)
        {
            throw TypeError("unary '-' requires a number, got " + typeNameOf(v), u.loc);
        }

        [[noreturn]] CUFF_COLD static void throwWithNeedsObject(const Value &v, const WithStmt &w)
        {
            throw CuffRuntimeError(ErrorCode::NotAnObject, "'with' needs an object, got " + withArticle(v, " value"), whereIs(w.object.get(), w.loc),
                                   "only objects made from a class can be used with 'with'");
        }

        // An f-string, once each of its expressions is a str or a number, boolean or empty in consecutive registers
        // (ToStr leaves those three as they are: their text is written here, with no str made for each).
        CUFF_NOINLINE void concat(Value &out, Reg *parts, const FStringExpr &fs, const Instr *ins)
        {
            // The pieces whose size is known, checked after each: a sum of many large pieces could wrap around a 32-bit
            // size_t. A number, boolean or empty is at most 24 characters.
            size_t known = 0;
            size_t plain = 0;
            size_t k = 0;
            for (const auto &seg : fs.segments)
            {
                if (!seg.isExpression)
                    known += seg.text.size();
                else if (parts[k].v.isStr())
                    known += parts[k++].v.asStr().size();
                else
                {
                    ++plain;
                    ++k;
                }
                checkStringSize(known, fs.loc);
            }
            k = 0;
            // Most are short, and are put together in place.
            char small[256];
            if (kShortText != 0 && known + plain * 24 <= sizeof small - 16)
            {
                char *at = small;
                for (const auto &seg : fs.segments)
                {
                    if (seg.isExpression && !parts[k].v.isStr())
                    {
                        at += plainText(parts[k++].v, at);
                        continue;
                    }
                    const std::string &piece = seg.isExpression ? parts[k++].v.asStr() : seg.text;
                    std::memcpy(at, piece.data(), piece.size());
                    at += piece.size();
                }
                out = Value::makeStr(std::string(small, static_cast<size_t>(at - small)));
                return;
            }
            // `t = f"{t}..."` adds to the text of `t` where it is, as `t = t + ...` does (binarySlow).
            const size_t start = fs.segments[0].isExpression || !fs.segments[0].text.empty() ? 0 : 1;
            Value &front = parts[0].v;
            const bool grows = fs.segments[start].isExpression && front.isStr() && plain * 24 <= limits::kMaxStringBytes - known &&
                               soleHolder(front.asStrPtr().use_count(), out, front, front, ins);
            if (grows)
            {
                known -= front.asStr().size();
                ++k;
            }
            std::string text;
            text.reserve(known + std::min(plain * 24, limits::kMaxStringBytes - known));
            char buf[40];
            for (size_t s = start + (grows ? 1 : 0); s < fs.segments.size(); ++s)
            {
                const auto &seg = fs.segments[s];
                if (!seg.isExpression)
                {
                    text += seg.text;
                    continue;
                }
                const Value &v = parts[k++].v;
                if (v.isStr())
                {
                    text += v.asStr();
                    continue;
                }
                const size_t n = plainText(v, buf);
                checkStringSize(text.size() + n, fs.loc);
                text.append(buf, n);
            }
            if (grows)
            {
                const_cast<StrData &>(front.asStrData()).append(text);
                if (&out != &front)
                    out.take(front);
                return;
            }
            out = Value::makeStr(std::move(text));
        }

        // The text of a number, boolean or empty, as appendDisplay writes it, into `buf` (40 bytes).
        static size_t plainText(const Value &v, char *buf)
        {
            if (v.isNumber())
                return cuffNumberText(buf, v.asNumber());
            const char *word = v.isBool() ? (v.asBool() ? "true" : "false") : "empty";
            const size_t n = std::strlen(word);
            std::memcpy(buf, word, n);
            return n;
        }

        // What an f-string shows for a value: the value itself if it is a str.
        CUFF_NOINLINE void toStr(Value &v, const FStringExpr &fs)
        {
            std::string text;
            if (!v.appendDisplay(text))
                throwSizeLimit("string", fs.loc);
            checkStringSize(text.size(), fs.loc);
            v = Value::makeStr(std::move(text));
        }

        [[noreturn]] CUFF_COLD void raiseResumeError() { raiseCopy(std::exchange(resumeError_, nullptr)); }

        // What a task ended with, as an error of its own: every `await` of the task receives it, and each adds the calls
        // it goes out through to the backtrace.
        [[noreturn]] static CUFF_COLD void raiseCopy(const std::exception_ptr &error)
        {
            try
            {
                std::rethrow_exception(error);
            }
            catch (const ProgramError &e)
            {
                throw ProgramError(e);
            }
            catch (const CuffError &e)
            {
                throw CuffError(e);
            }
        }

        // A new map with room for `count` entries, made out of the loop. Inlined, making it (an allocation, a table of
        // positions, an entry in the books of the cycle search) took registers that the loop keeps for every
        // instruction: GCC then kept `fr` on the stack, and every instruction paid for that (3% more on calls).
        static CUFF_NOINLINE Value emptyMap(int32_t count)
        {
            auto map = makeRef<ValueMap>();
            map->reserve(static_cast<size_t>(count));
            return Value::makeMap(std::move(map));
        }

        // Runs the frames above `stopCount` on the loaded stack, and every frame they call. True when the frame it was
        // started for has finished; false when the task has to be set aside, with its frames left as they are: the same
        // call, made again once what the task waits for has happened, carries on from there. An error is offered to the
        // `or_else` handlers of those frames (handleError), here or, for one from a library function, where it was
        // called (catchInLoop); with none to take it, the frames are left and the error goes to the caller.
        //
        // The catch blocks read nothing that the loop keeps in a local: where the frame stands is written to it before
        // anything that can fail (CUFF_SAVE), and the running frame is `top_`. A local that a catch block read would have to live
        // in memory across every call that can throw, which is nearly every instruction; this way the instruction
        // pointer and the register base stay in machine registers.
        static constexpr size_t kTellMachineCode = static_cast<size_t>(-2); // for `stopCount`: only fill in the compiler's table
        bool runLoop(const size_t stopCount)
        {
            struct LoopStop
            {
                size_t &at;
                const size_t saved;
                ~LoopStop() { at = saved; }
            } loopStop{loopStop_, std::exchange(loopStop_, stopCount)};
            Frame *fr;
            const Instr *ip;
            Reg *regs;
            const Value *consts;
            Proto *P;
            const Instr *i = nullptr;

#define CUFF_LOAD_FRAME()                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        fr = top_;                                                                                                     \
        ip = fr->ip;                                                                                                   \
        regs = fr->regs;                                                                                               \
        P = fr->proto;                                                                                                 \
        consts = P->consts.data();                                                                                     \
    } while (0)
// The same for a call that has just been entered, from what is at hand.
#define CUFF_ENTER_FRAME(ENTERED, PROTO)                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        fr = (ENTERED);                                                                                                \
        P = (PROTO);                                                                                                   \
        ip = P->code.data();                                                                                           \
        regs = fr->regs;                                                                                               \
        consts = P->consts.data();                                                                                     \
    } while (0)
#define CUFF_REG(off) (*reinterpret_cast<Reg *>(reinterpret_cast<char *>(regs) + (off)))
#define CUFF_RA CUFF_REG(i->a)
#define CUFF_RB CUFF_REG(i->b)
#define CUFF_RC CUFF_REG(i->c)
#define CUFF_KB (*reinterpret_cast<const Value *>(reinterpret_cast<const char *>(consts) + i->b))
#define CUFF_KC (*reinterpret_cast<const Value *>(reinterpret_cast<const char *>(consts) + i->c))
#define CUFF_NODE(T) (static_cast<const T *>(P->nodes[static_cast<size_t>(i - P->code.data())]))
// By value: a local that a lambda holds by reference lives in memory, and these are used by every instruction.
#define CUFF_SITE_LOC [P, i]() -> const SourceLocation & { return *siteOf(*P, *i).loc; }
// Where the frame is, for everything that asks a frame: errors, backtraces, a task that is set aside. Written before
// anything that can fail or run other code, and not by the instructions' fast paths (see CUFF_VM_CASE).
#define CUFF_SAVE() (fr->ip = ip)
#define CUFF_TICK(LOC)                                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        if (CUFF_UNLIKELY(--stepsLeft_ == 0))                                                                          \
        {                                                                                                              \
            CUFF_SAVE();                                                                                               \
            stepsRanOut(LOC);                                                                                          \
        }                                                                                                              \
    } while (0)

#if CUFF_VM_LABELS
            static const void *const kLabels[] = {
#define CUFF_OP_LABEL(name, operands) &&L_##name,
                CUFF_OPCODES(CUFF_OP_LABEL)
#undef CUFF_OP_LABEL
            };
            if (CUFF_UNLIKELY(stopCount == kTellMachineCode))
            {
                compiler_.setMachineCode(kLabels);
                return true;
            }
// An instruction holds the address of its code, and that code finds its instruction just behind `ip`, so that `ip` is all
// that has to survive the jump. The jump runs no destructor, so nothing that has one may still be in scope where
// CUFF_VM_NEXT is written: a Value or a Ref an instruction needs lives in an inner block that ends before it. Clang
// refuses code that breaks this; GCC would compile it and skip the destructor.
#define CUFF_VM_LABEL(name)                                                                                            \
    L_##name : i = ip - 1;                                                                                             \
    CUFF_VM_NOTE()
#define CUFF_VM_NEXT()                                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        CUFF_VM_FORGET();                                                                                              \
        const void *const target = ip->code;                                                                           \
        ++ip;                                                                                                          \
        goto *target;                                                                                                  \
    } while (0)
#else
            if (stopCount == kTellMachineCode)
                return true;
#define CUFF_VM_LABEL(name)                                                                                            \
    case Op::name:                                                                                                     \
        CUFF_VM_NOTE()
#define CUFF_VM_NEXT()                                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        CUFF_VM_FORGET();                                                                                              \
        goto dispatch;                                                                                                 \
    } while (0)
#endif
// CUFF_VM_CASE begins an instruction; CUFF_VM_FAST one that does CUFF_SAVE itself, on the ways that need it. A build with
// CUFF_VM_CHECK leaves no old place in the frame, so a way that needed one and did not save it shows itself.
#define CUFF_VM_CASE(name) CUFF_VM_LABEL(name) CUFF_SAVE();
#define CUFF_VM_FAST(name) CUFF_VM_LABEL(name)
// It also asks about each instruction that did its work (refusedWorks), except for one that is to be done again. An
// instruction that only looks at the target of a statement, or at the function of an `await`, before the rest is worked out
// goes by guardOf its node.
#ifdef CUFF_VM_CHECK
#define CUFF_VM_NOTE() runningNode_ = P->nodes[static_cast<size_t>(i - P->code.data())];
#define CUFF_VM_AGAIN() (runningNode_ = nullptr)
#define CUFF_VM_GUARDS() (runningNode_ = guardOf(runningNode_))
#define CUFF_VM_FORGET() (refusedWorks(), fr->ip = nullptr)
#else
#define CUFF_VM_NOTE()
#define CUFF_VM_AGAIN() ((void)0)
#define CUFF_VM_GUARDS() ((void)0)
#define CUFF_VM_FORGET() ((void)0)
#endif

#define CUFF_CLEAR_LITTER()                                                                                            \
    if (i->x & bc::kCallLitter)                                                                                        \
        for (Reg *cell = regs + Proto::firstAboveArguments(*i), *end = regs + P->heldEnd; cell < end; ++cell)          \
    cell->v.release()
#define CUFF_ARITH(NAME, RIGHT, RIGHT_IS_NUMBER, RESULT)                                                               \
    CUFF_VM_FAST(NAME)                                                                                                 \
    {                                                                                                                  \
        const Value &l = CUFF_RB.v;                                                                                    \
        const Value &r = RIGHT;                                                                                        \
        if (CUFF_LIKELY(l.isNumber() && (RIGHT_IS_NUMBER)))                                                            \
        {                                                                                                              \
            const double x = l.asNumber(), y = r.asNumber();                                                           \
            const double result = RESULT;                                                                              \
            if (CUFF_UNLIKELY(arith::notFinite(result)))                                                               \
            {                                                                                                          \
                CUFF_SAVE();                                                                                           \
                throwNotFiniteAt(*i, *CUFF_NODE(BinaryOp), l, r);                                                      \
            }                                                                                                          \
            CUFF_RA.v.setNumber(result);                                                                               \
            CUFF_VM_NEXT();                                                                                            \
        }                                                                                                              \
        CUFF_SAVE();                                                                                                   \
        binarySlow(CUFF_RA.v, *CUFF_NODE(BinaryOp), l, r, i);                                                          \
        CUFF_VM_NEXT();                                                                                                \
    }
// The same for operands and a destination that RegisterKinds has settled.
#define CUFF_ARITH_N(NAME, RIGHT, RESULT)                                                                              \
    CUFF_VM_FAST(NAME)                                                                                                 \
    {                                                                                                                  \
        const double x = CUFF_RB.v.asNumber(), y = RIGHT.asNumber();                                                   \
        const double result = RESULT;                                                                                  \
        if (CUFF_UNLIKELY(arith::notFinite(result)))                                                                   \
        {                                                                                                              \
            CUFF_SAVE();                                                                                               \
            throwNotFiniteAt(*i, *CUFF_NODE(BinaryOp), CUFF_RB.v, RIGHT);                                              \
        }                                                                                                              \
        CUFF_RA.v.setNumberOverPlain(result);                                                                          \
        CUFF_VM_NEXT();                                                                                                \
    }
#define CUFF_COMPARE(NAME, OP)                                                                                         \
    CUFF_VM_CASE(NAME)                                                                                                 \
    {                                                                                                                  \
        const Value &l = CUFF_RB.v;                                                                                    \
        const Value &r = CUFF_RC.v;                                                                                    \
        const bool t = CUFF_LIKELY(l.isNumber() && r.isNumber()) ? l.asNumber() OP r.asNumber()                        \
                                                                 : orderedSlow(*CUFF_NODE(BinaryOp), l, r);            \
        CUFF_RA.v.setBool(t);                                                                                          \
        CUFF_VM_NEXT();                                                                                                \
    }
#define CUFF_JUMP_IF(TEST)                                                                                             \
    if (TEST)                                                                                                          \
    {                                                                                                                  \
        if (i->x & bc::kJumpTicks)                                                                                     \
            CUFF_TICK(*P->tickLocs.at(static_cast<uint32_t>(i - P->code.data())));                                     \
        ip += i->c;                                                                                                    \
    }                                                                                                                  \
    CUFF_VM_NEXT();
// A comparison and a jump: NAME jumps when it holds, NOT_NAME when it does not.
#define CUFF_JUMP_ORDERED(NAME, NOT_NAME, RIGHT, RIGHT_IS_NUMBER, OP)                                                  \
    CUFF_VM_FAST(NAME)                                                                                                 \
    {                                                                                                                  \
        const Value &l = CUFF_RA.v;                                                                                    \
        const Value &r = RIGHT;                                                                                        \
        if (CUFF_LIKELY(l.isNumber() && (RIGHT_IS_NUMBER)))                                                            \
        {                                                                                                              \
            CUFF_JUMP_IF(l.asNumber() OP r.asNumber())                                                                 \
        }                                                                                                              \
        CUFF_SAVE();                                                                                                   \
        CUFF_JUMP_IF(orderedSlow(*CUFF_NODE(BinaryOp), l, r))                                                          \
    }                                                                                                                  \
    CUFF_VM_FAST(NOT_NAME)                                                                                             \
    {                                                                                                                  \
        const Value &l = CUFF_RA.v;                                                                                    \
        const Value &r = RIGHT;                                                                                        \
        if (CUFF_LIKELY(l.isNumber() && (RIGHT_IS_NUMBER)))                                                            \
        {                                                                                                              \
            CUFF_JUMP_IF(!(l.asNumber() OP r.asNumber()))                                                              \
        }                                                                                                              \
        CUFF_SAVE();                                                                                                   \
        CUFF_JUMP_IF(!orderedSlow(*CUFF_NODE(BinaryOp), l, r))                                                         \
    }
#define CUFF_JUMP_N(NAME, NOT_NAME, RIGHT, OP)                                                                         \
    CUFF_VM_FAST(NAME)                                                                                                 \
    {                                                                                                                  \
        CUFF_JUMP_IF(CUFF_RA.v.asNumber() OP RIGHT.asNumber())                                                         \
    }                                                                                                                  \
    CUFF_VM_FAST(NOT_NAME)                                                                                             \
    {                                                                                                                  \
        CUFF_JUMP_IF(!(CUFF_RA.v.asNumber() OP RIGHT.asNumber()))                                                      \
    }
#define CUFF_JUMP_EQUAL(NAME, NOT_NAME, RIGHT)                                                                         \
    CUFF_VM_FAST(NAME)                                                                                                 \
    {                                                                                                                  \
        const Value &l = CUFF_RA.v;                                                                                    \
        const Value &r = RIGHT;                                                                                        \
        if (CUFF_LIKELY(l.isNumber() && r.isNumber()))                                                                 \
        {                                                                                                              \
            CUFF_JUMP_IF(l.asNumber() == r.asNumber())                                                                 \
        }                                                                                                              \
        CUFF_SAVE();                                                                                                   \
        CUFF_JUMP_IF(l.type() == r.type() && l.strictEquals(r))                                                        \
    }                                                                                                                  \
    CUFF_VM_FAST(NOT_NAME)                                                                                             \
    {                                                                                                                  \
        const Value &l = CUFF_RA.v;                                                                                    \
        const Value &r = RIGHT;                                                                                        \
        if (CUFF_LIKELY(l.isNumber() && r.isNumber()))                                                                 \
        {                                                                                                              \
            CUFF_JUMP_IF(l.asNumber() != r.asNumber())                                                                 \
        }                                                                                                              \
        CUFF_SAVE();                                                                                                   \
        CUFF_JUMP_IF(l.type() != r.type() || !l.strictEquals(r))                                                       \
    }
// One pass of a `loop each`: the next item in the loop's variable, then AT_ITEM; or AT_END when there is none.
#define CUFF_EACH(AT_END, AT_ITEM)                                                                                     \
    {                                                                                                                  \
        Reg *base = &CUFF_RA;                                                                                          \
        if (CUFF_LIKELY(base[0].v.isList()))                                                                           \
        {                                                                                                              \
            auto &items = base[0].v.asList()->items;                                                                   \
            const size_t at = static_cast<size_t>(base[1].v.asNumber());                                               \
            if (at < items.size())                                                                                     \
            {                                                                                                          \
                CUFF_TICK(CUFF_NODE(LoopStmt)->loc);                                                                   \
                if (i->x != 0 && CUFF_UNLIKELY(!isKind(items[at], i->x)))                                              \
                {                                                                                                      \
                    CUFF_SAVE();                                                                                       \
                    checkLoopValue(*CUFF_NODE(LoopStmt), items[at]);                                                   \
                }                                                                                                      \
                base[1].v.setNumber(static_cast<double>(at + 1));                                                      \
                CUFF_RB.v.take(items[at]);                                                                             \
                AT_ITEM;                                                                                               \
                CUFF_VM_NEXT();                                                                                        \
            }                                                                                                          \
        }                                                                                                              \
        else if (CUFF_SAVE(), eachOther(base, base[2].v))                                                              \
        {                                                                                                              \
            CUFF_TICK(CUFF_NODE(LoopStmt)->loc);                                                                       \
            if (i->x != 0 && CUFF_UNLIKELY(!isKind(base[2].v, i->x)))                                                  \
                checkLoopValue(*CUFF_NODE(LoopStmt), base[2].v);                                                       \
            CUFF_RB.v.take(base[2].v);                                                                                 \
            AT_ITEM;                                                                                                   \
            CUFF_VM_NEXT();                                                                                            \
        }                                                                                                              \
        base[0].v.clear();                                                                                             \
        AT_END;                                                                                                        \
        CUFF_VM_NEXT();                                                                                                \
    }
#define CUFF_INDEX(NAME, RIGHT)                                                                                        \
    CUFF_VM_FAST(NAME)                                                                                                 \
    {                                                                                                                  \
        const Value &target = CUFF_RB.v;                                                                               \
        const Value &index = RIGHT;                                                                                    \
        if (CUFF_LIKELY(target.isList() && index.isNumber()))                                                          \
            if (const Value *item = itemAt(*target.asList(), index.asNumber()); CUFF_LIKELY(item != nullptr))          \
            {                                                                                                          \
                CUFF_RA.v.put(*item);                                                                                  \
                CUFF_VM_NEXT();                                                                                        \
            }                                                                                                          \
        CUFF_SAVE();                                                                                                   \
        indexOther(CUFF_RA.v, target, index, CUFF_NODE(IndexAccess)->loc);                                             \
        CUFF_VM_NEXT();                                                                                                \
    }

            CUFF_LOAD_FRAME();
            for (;;)
            {
                try
                {
                    // What a task waited for ended in an error: it is raised here, at the instruction that waited.
                    CUFF_SAVE();
                    if (CUFF_UNLIKELY(resumeError_ != nullptr))
                        raiseResumeError();
                    CUFF_VM_AGAIN();
#if CUFF_VM_LABELS
                    CUFF_VM_NEXT();
#else
                dispatch:
                    i = ip++;
                    switch (static_cast<Op>(i->op))
                    {
#endif
                    // ---- values ----
                    CUFF_VM_FAST(LoadK)
                    {
                        CUFF_RA.v.put(CUFF_KB);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(LoadNil)
                    {
                        CUFF_RA.v.clear();
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(LoadBool)
                    {
                        CUFF_RA.v.setBool(i->x != 0);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(Move)
                    {
                        if (CUFF_LIKELY(i->a != i->b))
                            CUFF_RA.v.put(CUFF_RB.v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(MoveN)
                    {
                        CUFF_RA.v.putPlain(CUFF_RB.v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(Take)
                    {
                        if (CUFF_LIKELY(i->a != i->b))
                            CUFF_RA.v.take(CUFF_RB.v);
                        CUFF_VM_NEXT();
                    }

                    // ---- variables of the top level ----
                    CUFF_VM_FAST(GetG)
                    {
                        CUFF_RA.v.put(P->gcells[static_cast<size_t>(i->b)]->v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(GetGC)
                    {
                        const Reg *g = P->gcells[static_cast<size_t>(i->b)];
                        if (CUFF_UNLIKELY(!(g->meta() & bc::kMetaDeclared)))
                            throwUndefinedVariable(*fr, *CUFF_NODE(IdentifierExpr));
                        CUFF_RA.v.put(g->v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(SetG)
                    {
                        Reg *g = P->gcells[static_cast<size_t>(i->a)];
                        Value &src = CUFF_RB.v;
                        const uint32_t type = g->meta() >> bc::kMetaTypeShift;
                        if (CUFF_UNLIKELY(!fits(type, src)))
                        {
                            const Place &pl = CUFF_NODE(AssignStmt)->target;
                            throwAssignedMismatch(type, src, pl.name, pl.loc);
                        }
                        CUFF_TAKE(g->v, src, i->x & bc::kMoveSource);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(SetGU)
                    {
                        Reg *g = P->gcells[static_cast<size_t>(i->a)];
                        CUFF_TAKE(g->v, CUFF_RB.v, i->x & bc::kMoveSource);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CheckG)
                    {
                        CUFF_VM_GUARDS();
                        const Reg *g = P->gcells[static_cast<size_t>(i->a)];
                        const AssignStmt &c = *CUFF_NODE(AssignStmt);
                        if (!(g->meta() & bc::kMetaDeclared))
                            throwUndefinedTarget(contextOf(*fr, c.target.nameId), c.target);
                        if (g->meta() & bc::kMetaConst)
                            throwConstantChange(c.target.name, c.loc);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(DeclG)
                    {
                        Reg *g = P->gcells[static_cast<size_t>(i->a)];
                        CUFF_TAKE(g->v, CUFF_RB.v, i->x & bc::kMoveSource);
                        setSlotMeta(*g, static_cast<uint32_t>(i->c));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(PlaceholdG)
                    {
                        Reg *g = P->gcells[static_cast<size_t>(i->a)];
                        g->v.clear();
                        setSlotMeta(*g, static_cast<uint32_t>(i->c));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(GetName)
                    {
                        getName(*fr, P->names[static_cast<size_t>(i->b)], CUFF_RA.v, *CUFF_NODE(IdentifierExpr));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(GetModule)
                    {
                        getModuleVariable(*fr, P->names[static_cast<size_t>(i->b)], CUFF_RA.v, *CUFF_NODE(MemberAccess));
                        CUFF_VM_NEXT();
                    }

                    // ---- variables of a function ----
                    CUFF_VM_CASE(Store)
                    {
                        Value &src = CUFF_RB.v;
                        const uint32_t type = static_cast<uint32_t>(i->c);
                        if (CUFF_UNLIKELY(!isKind(src, i->x & bc::kKindMask)) && !fits(type, src))
                        {
                            const Place &pl = CUFF_NODE(AssignStmt)->target;
                            throwAssignedMismatch(type, src, pl.name, pl.loc);
                        }
                        CUFF_TAKE(CUFF_RA.v, src, i->x & bc::kMoveSource);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Decl)
                    {
                        Reg &dst = CUFF_RA;
                        CUFF_TAKE(dst.v, CUFF_RB.v, i->x & bc::kMoveSource);
                        dst.meta() = static_cast<uint32_t>(i->c);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(SetMeta)
                    {
                        CUFF_RA.meta() = static_cast<uint32_t>(i->c);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Undecl)
                    {
                        Reg *cell = &CUFF_RA;
                        for (int32_t k = 0; k < i->b; ++k)
                            cell[k].meta() = 0;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ChkDecl)
                    {
                        Value &v = CUFF_RA.v;
                        if (CUFF_UNLIKELY(!isKind(v, i->x)))
                            checkDeclaration(*CUFF_NODE(DeclarationStmt), v);
                        if (i->b != bc::kNoCell)
                            CUFF_RB.v.take(v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Freeze)
                    {
                        setConstant(CUFF_RA.v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(PlaceholdL)
                    {
                        Reg &cell = CUFF_RA;
                        cell.v.clear();
                        cell.meta() = static_cast<uint32_t>(i->c);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(BindL)
                    {
                        Reg &cell = CUFF_RA;
                        if (CUFF_UNLIKELY(cell.meta() & bc::kMetaConst))
                            throwLoopConstant(*CUFF_NODE(LoopStmt));
                        cell.v.put(CUFF_RB.v);
                        cell.meta() = static_cast<uint32_t>(i->c);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(BindG)
                    {
                        Reg *g = P->gcells[static_cast<size_t>(i->a)];
                        if (CUFF_UNLIKELY(g->meta() & bc::kMetaConst))
                            throwLoopConstant(*CUFF_NODE(LoopStmt));
                        g->v.put(CUFF_RB.v);
                        setSlotMeta(*g, static_cast<uint32_t>(i->c));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ChkLoop)
                    {
                        const Value &v = CUFF_RA.v;
                        if (CUFF_UNLIKELY(!isKind(v, i->x)))
                            checkLoopValue(*CUFF_NODE(LoopStmt), v);
                        CUFF_VM_NEXT();
                    }

                    // ---- operators ----
                    CUFF_ARITH(Add, CUFF_RC.v, r.isNumber(), x + y)
                    CUFF_ARITH(Sub, CUFF_RC.v, r.isNumber(), x - y)
                    CUFF_ARITH(Mul, CUFF_RC.v, r.isNumber(), x * y)
                    CUFF_ARITH(Div, CUFF_RC.v, r.isNumber(), x / y)
                    CUFF_ARITH(Mod, CUFF_RC.v, r.isNumber(), arith::floorMod(x, y))
                    CUFF_ARITH(Pow, CUFF_RC.v, r.isNumber(), (CUFF_SAVE(), powerOf(x, y, CUFF_NODE(BinaryOp)->loc)))
                    CUFF_ARITH(AddK, CUFF_KC, true, x + y)
                    CUFF_ARITH(SubK, CUFF_KC, true, x - y)
                    CUFF_ARITH(MulK, CUFF_KC, true, x * y)
                    CUFF_ARITH(DivK, CUFF_KC, true, x / y)
                    CUFF_ARITH(ModK, CUFF_KC, true, arith::floorModWhole(x, y))
                    CUFF_ARITH(PowK, CUFF_KC, true, (CUFF_SAVE(), powerOf(x, y, CUFF_NODE(BinaryOp)->loc)))
                    CUFF_ARITH(KSub, CUFF_KC, true, y - x)
                    CUFF_ARITH(KDiv, CUFF_KC, true, y / x)
                    CUFF_ARITH_N(AddN, CUFF_RC.v, x + y)
                    CUFF_ARITH_N(SubN, CUFF_RC.v, x - y)
                    CUFF_ARITH_N(MulN, CUFF_RC.v, x * y)
                    CUFF_ARITH_N(DivN, CUFF_RC.v, x / y)
                    CUFF_ARITH_N(ModN, CUFF_RC.v, arith::floorMod(x, y))
                    CUFF_ARITH_N(AddNK, CUFF_KC, x + y)
                    CUFF_ARITH_N(SubNK, CUFF_KC, x - y)
                    CUFF_ARITH_N(MulNK, CUFF_KC, x * y)
                    CUFF_ARITH_N(DivNK, CUFF_KC, x / y)
                    CUFF_ARITH_N(ModNK, CUFF_KC, arith::floorModWhole(x, y))
                    CUFF_ARITH_N(KSubN, CUFF_KC, y - x)
                    CUFF_ARITH_N(KDivN, CUFF_KC, y / x)
                    CUFF_VM_CASE(Neg)
                    {
                        const Value &v = CUFF_RB.v;
                        if (CUFF_UNLIKELY(!v.isNumber()))
                            throwNegate(v, *CUFF_NODE(UnaryOp));
                        CUFF_RA.v.setNumber(-v.asNumber());
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(Not)
                    {
                        CUFF_RA.v.setBool(!truthy(CUFF_RB.v));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(ToBool)
                    {
                        CUFF_RA.v.setBool(truthy(CUFF_RB.v));
                        CUFF_VM_NEXT();
                    }
                    CUFF_COMPARE(Lt, <)
                    CUFF_COMPARE(Le, <=)
                    CUFF_COMPARE(Gt, >)
                    CUFF_COMPARE(Ge, >=)
                    CUFF_VM_CASE(Eq)
                    {
                        const Value &l = CUFF_RB.v;
                        const Value &r = CUFF_RC.v;
                        const bool t = CUFF_LIKELY(l.isNumber() && r.isNumber()) ? l.asNumber() == r.asNumber() : l.strictEquals(r);
                        CUFF_RA.v.setBool(t);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Ne)
                    {
                        const Value &l = CUFF_RB.v;
                        const Value &r = CUFF_RC.v;
                        const bool t = CUFF_LIKELY(l.isNumber() && r.isNumber()) ? l.asNumber() != r.asNumber() : !l.strictEquals(r);
                        CUFF_RA.v.setBool(t);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Matches)
                    {
                        {
                            Value v = matchesOp(*CUFF_NODE(BinaryOp), CUFF_RB.v, CUFF_RC.v);
                            CUFF_RA.v = std::move(v);
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Isa)
                    {
                        const bool t = isaCheck(CUFF_RB.v, *CUFF_NODE(IsaExpr));
                        CUFF_RA.v.setBool(t);
                        CUFF_VM_NEXT();
                    }

                    // ---- jumps ----
                    CUFF_VM_FAST(Jmp)
                    {
                        ip += i->c;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(JmpIf)
                    {
                        CUFF_JUMP_IF(truthy(CUFF_RA.v))
                    }
                    CUFF_VM_FAST(JNotIf)
                    {
                        CUFF_JUMP_IF(!truthy(CUFF_RA.v))
                    }
                    CUFF_JUMP_ORDERED(JLt, JNotLt, CUFF_RB.v, r.isNumber(), <)
                    CUFF_JUMP_ORDERED(JLe, JNotLe, CUFF_RB.v, r.isNumber(), <=)
                    CUFF_JUMP_ORDERED(JGt, JNotGt, CUFF_RB.v, r.isNumber(), >)
                    CUFF_JUMP_ORDERED(JGe, JNotGe, CUFF_RB.v, r.isNumber(), >=)
                    CUFF_JUMP_EQUAL(JEq, JNotEq, CUFF_RB.v)
                    CUFF_JUMP_ORDERED(JLtK, JNotLtK, CUFF_KB, true, <)
                    CUFF_JUMP_ORDERED(JLeK, JNotLeK, CUFF_KB, true, <=)
                    CUFF_JUMP_ORDERED(JGtK, JNotGtK, CUFF_KB, true, >)
                    CUFF_JUMP_ORDERED(JGeK, JNotGeK, CUFF_KB, true, >=)
                    CUFF_JUMP_EQUAL(JEqK, JNotEqK, CUFF_KB)
                    CUFF_JUMP_N(JLtN, JNotLtN, CUFF_RB.v, <)
                    CUFF_JUMP_N(JLeN, JNotLeN, CUFF_RB.v, <=)
                    CUFF_JUMP_N(JGtN, JNotGtN, CUFF_RB.v, >)
                    CUFF_JUMP_N(JGeN, JNotGeN, CUFF_RB.v, >=)
                    CUFF_JUMP_N(JEqN, JNotEqN, CUFF_RB.v, ==)
                    CUFF_JUMP_N(JLtNK, JNotLtNK, CUFF_KB, <)
                    CUFF_JUMP_N(JLeNK, JNotLeNK, CUFF_KB, <=)
                    CUFF_JUMP_N(JGtNK, JNotGtNK, CUFF_KB, >)
                    CUFF_JUMP_N(JGeNK, JNotGeNK, CUFF_KB, >=)
                    CUFF_JUMP_N(JEqNK, JNotEqNK, CUFF_KB, ==)
                    CUFF_VM_FAST(JAnd)
                    {
                        if (!truthy(CUFF_RB.v))
                        {
                            CUFF_RA.v.setBool(false);
                            ip += i->c;
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(JOr)
                    {
                        if (truthy(CUFF_RB.v))
                        {
                            CUFF_RA.v.setBool(true);
                            ip += i->c;
                        }
                        CUFF_VM_NEXT();
                    }

                    // ---- lists, maps, text ----
                    CUFF_VM_CASE(NewList)
                    {
                        {
                            auto list = makeRef<ValueList>();
                            Reg *from = &CUFF_RB;
                            list->items.reserve(static_cast<size_t>(i->c));
                            for (int32_t k = 0; k < i->c; ++k)
                                list->items.push_back(std::move(from[k].v));
                            CUFF_RA.v = Value::makeList(std::move(list));
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ListAdd)
                    {
                        auto &items = CUFF_RA.v.asList()->items;
                        if (i->x & bc::kMoveSource)
                            items.push_back(std::move(CUFF_RB.v));
                        else
                            items.push_back(CUFF_RB.v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(NewMap)
                    {
                        CUFF_RA.v = emptyMap(i->c);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(MapSet)
                    {
                        ValueMap &map = *CUFF_RA.v.asMap();
                        if (i->x & bc::kMoveSource)
                            map.set(CUFF_RB.v.asStr(), std::move(CUFF_RC.v));
                        else
                            map.set(CUFF_RB.v.asStr(), CUFF_RC.v);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ChkKey)
                    {
                        if (CUFF_UNLIKELY(!CUFF_RA.v.isStr()))
                            throwMapKey(CUFF_NODE(MapLiteral)->loc);
                        CUFF_VM_NEXT();
                    }
                    CUFF_INDEX(Index, CUFF_RC.v)
                    CUFF_INDEX(IndexK, CUFF_KC)
                    CUFF_VM_FAST(Index2)
                    {
                        const Value &target = CUFF_RB.v;
                        const Value &first = CUFF_RC.v;
                        const Value &second = regs[i->x].v;
                        if (CUFF_LIKELY(target.isList() && first.isNumber() && second.isNumber()))
                            if (const Value *row = itemAt(*target.asList(), first.asNumber()); CUFF_LIKELY(row != nullptr && row->isList()))
                                if (const Value *item = itemAt(*row->asList(), second.asNumber()); CUFF_LIKELY(item != nullptr))
                                {
                                    CUFF_RA.v.put(*item);
                                    CUFF_VM_NEXT();
                                }
                        CUFF_SAVE();
                        indexTwice(CUFF_RA.v, target, first, second, *CUFF_NODE(IndexAccess));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Slice)
                    {
                        {
                            const Reg *bounds = &CUFF_RC;
                            Value v = sliceInto(CUFF_RB.v, bounds[0].v, bounds[1].v, CUFF_NODE(SliceAccess)->loc);
                            CUFF_RA.v = std::move(v);
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ToStr)
                    {
                        // A str, number, boolean or empty is written by Concat as it is (ValueType puts them first).
                        Value &v = CUFF_RA.v;
                        if (v.type() > ValueType::Str)
                        {
                            toStr(v, *CUFF_NODE(FStringExpr));
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Concat)
                    {
                        concat(CUFF_RA.v, &CUFF_RB, *CUFF_NODE(FStringExpr), i);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(JoinPart)
                    {
                        const Value &x = CUFF_RB.v;
                        const Value &l = i->x & bc::kJoinFirst ? x : CUFF_RA.v;
                        const Value &r = CUFF_RC.v;
                        if (l.isNumber() && r.isNumber())
                        {
                            const double sum = l.asNumber() + r.asNumber();
                            if (CUFF_UNLIKELY(arith::notFinite(sum)))
                            {
                                CUFF_SAVE();
                                throwNotFinite(*CUFF_NODE(BinaryOp), r);
                            }
                            CUFF_RA.v.setNumber(sum);
                            CUFF_VM_NEXT();
                        }
                        CUFF_SAVE();
                        if (joinsParts(x, *i))
                            joinPart(CUFF_RA.v, *CUFF_NODE(BinaryOp), x, CUFF_RC.v, *i);
                        else
                            binarySlow(CUFF_RA.v, *CUFF_NODE(BinaryOp), l, r, i);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(JoinEnd)
                    {
                        if (joinsParts(CUFF_RB.v, *i))
                        {
                            CUFF_SAVE();
                            binarySlow(CUFF_RA.v, *CUFF_NODE(BinaryOp), CUFF_RB.v, CUFF_RC.v, i);
                        }
                        else if (&CUFF_RA != &CUFF_RC)
                            CUFF_RA.v.take(CUFF_RC.v);
                        CUFF_VM_NEXT();
                    }

                    // ---- objects ----
                    CUFF_VM_FAST(GetField)
                    {
                        const Value &target = CUFF_RB.v;
                        bc::FieldCache &cache = P->fieldCaches[static_cast<size_t>(i->c)];
                        if (CUFF_LIKELY(target.isObject()))
                        {
                            const ObjectData &o = *target.asObject();
                            if (CUFF_LIKELY(o.cls.get() == cache.cls))
                            {
                                CUFF_RA.v.put(o.fields[cache.index]);
                                CUFF_VM_NEXT();
                            }
                        }
                        CUFF_SAVE();
                        getFieldSlow(CUFF_RA.v, target, *CUFF_NODE(MemberAccess), fr->owner, cache);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(SetField)
                    {
                        const Value &holder = CUFF_RA.v;
                        Value &src = CUFF_RB.v;
                        bc::FieldCache &cache = P->fieldCaches[static_cast<size_t>(i->c)];
                        if (CUFF_LIKELY(holder.isObject()))
                        {
                            ObjectData &o = *holder.asObject();
                            if (CUFF_LIKELY(o.cls.get() == cache.cls && !o.constant && fits(cache.type, src)))
                            {
                                CUFF_TAKE(o.fields[cache.index], src, i->x & bc::kMoveSource);
                                CUFF_VM_NEXT();
                            }
                        }
                        CUFF_SAVE();
                        {
                            Value v;
                            CUFF_TAKE(v, src, i->x & bc::kMoveSource);
                            setFieldSlow(holder, std::move(v), *CUFF_NODE(PlaceStep), fr->owner, cache);
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(With)
                    {
                        const Value &object = CUFF_RB.v;
                        if (CUFF_UNLIKELY(!object.isObject()))
                            throwWithNeedsObject(object, *CUFF_NODE(WithStmt));
                        CUFF_RA.v = object;
                        CUFF_VM_NEXT();
                    }

                    // ---- calls ----
                    CUFF_VM_CASE(Call)
                    {
                        const uint32_t id = static_cast<uint32_t>(i->c);
                        Reg *base = &CUFF_RA;
                        CUFF_CLEAR_LITTER();
                        if (CUFF_LIKELY(id < userById_.size() && userById_[id].decl != nullptr))
                        {
                            UserFn &fn = userById_[id];
                            Proto *p = fn.proto;
                            if (CUFF_UNLIKELY(!p || !p->ready))
                                p = fn.proto = protoOf(*fn.decl);
                            Instr *const here = const_cast<Instr *>(i);
                            const uint32_t argc = static_cast<uint32_t>(i->b);
                            const Frame &caller = *fr;
                            if (Frame *entered = invoke(*fr, p, base, argc, &base->v, nullptr, fn.decl->name, i->x, CUFF_SITE_LOC))
                            {
                                settleCall(caller, *here, fn);
                                CUFF_ENTER_FRAME(entered, p);
                            }
                            CUFF_VM_NEXT();
                        }
                        if (callOther(*fr, *i, id, base, &base->v))
                            CUFF_LOAD_FRAME();
                        else if (CUFF_UNLIKELY(suspend_))
                            goto suspend;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CallF)
                    {
                        Reg *base = &CUFF_RA;
                        Proto *p = userById_[static_cast<size_t>(i->c)].settled;
                        if (CUFF_UNLIKELY(!p || !p->ready))
                        {
                            p = settledAgain(userById_[static_cast<size_t>(i->c)]);
                            if (!p) // another function has the name: the call is looked at anew, by the instruction it began as
                            {
                                become(const_cast<Instr &>(*i), Op::Call);
                                ip = i;
                                CUFF_VM_AGAIN();
                                CUFF_VM_NEXT();
                            }
                        }
                        CUFF_CLEAR_LITTER();
                        if (i->x & bc::kCallTypes)
                            checkParamTypes(*p, base, static_cast<uint32_t>(i->b), p->decl->name, CUFF_SITE_LOC);
                        Frame *entered = enterCall(*fr, p, base, static_cast<uint32_t>(i->b), &base->v, nullptr, CUFF_SITE_LOC);
                        CUFF_ENTER_FRAME(entered, p);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(CallN)
                    {
                        const NativeFn *fn = freeNatives_[static_cast<size_t>(i->c)];
                        if (CUFF_LIKELY(fn != nullptr) && callOfNumbers(fn->ofNumbers, &CUFF_RA, static_cast<uint32_t>(i->b)))
                            CUFF_VM_NEXT();
                        CUFF_SAVE();
                        if (CUFF_UNLIKELY(!fn))
                        {
                            become(const_cast<Instr &>(*i), Op::Call);
                            ip = i;
                            CUFF_VM_AGAIN();
                            CUFF_VM_NEXT();
                        }
                        if (callLibrary(*fn, &CUFF_RA, static_cast<uint32_t>(i->b), &CUFF_RA.v, CUFF_NODE(FunctionCall)->loc))
                            CUFF_LOAD_FRAME();
                        else if (CUFF_UNLIKELY(suspend_))
                            goto suspend;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CallC)
                    {
                        CUFF_CLEAR_LITTER();
                        if (construct(*fr, *i, &CUFF_RA))
                            CUFF_LOAD_FRAME();
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CallW)
                    {
                        CUFF_CLEAR_LITTER();
                        if (callWith(*fr, *i, &CUFF_RA, static_cast<uint32_t>(i->b)))
                            CUFF_LOAD_FRAME();
                        else if (CUFF_UNLIKELY(suspend_))
                            goto suspend;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CallM)
                    {
                        Reg *base = &CUFF_RA;
                        const uint32_t argc = static_cast<uint32_t>(i->b);
                        bc::MethodCache &cache = P->methodCaches[static_cast<size_t>(i->c)];
                        CUFF_CLEAR_LITTER();
                        if (CUFF_LIKELY(base->v.isObject() && base->v.asObject()->cls.get() == cache.cls && cache.proto->ready))
                        {
                            Proto *p = cache.proto;
                            const ClassInfo *owner = static_cast<const ClassInfo::Method *>(cache.method)->owner;
                            if (cache.checkTypes)
                                checkParamTypes(*p, base + 1, argc, p->decl->name, CUFF_SITE_LOC);
                            Frame *entered = enterCall(*fr, p, base, argc, &base->v, owner, CUFF_SITE_LOC);
                            CUFF_ENTER_FRAME(entered, p);
                            CUFF_VM_NEXT();
                        }
                        const ClassInfo::Method *m = findMethodFor(*fr, *i, base->v, cache);
                        if (!m)
                        {
                            if (callBuiltinMethod(*fr, *i, base, argc, cache))
                                CUFF_LOAD_FRAME();
                            else if (CUFF_UNLIKELY(suspend_))
                                goto suspend;
                            CUFF_VM_NEXT();
                        }
                        Proto *p = cache.proto;
                        if (CUFF_UNLIKELY(!p->ready))
                            p = cache.proto = protoOf(*m->decl);
                        if (!settledCall(*fr, *p, argc, i->x, cache.proven, cache.checkTypes))
                            cache.cls = nullptr;
                        if (Frame *entered = invoke(*fr, p, base, argc, &base->v, m->owner, m->decl->name, i->x, CUFF_SITE_LOC))
                            CUFF_ENTER_FRAME(entered, p);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CallS)
                    {
                        CUFF_CLEAR_LITTER();
                        if (callSuper(*fr, *i, &CUFF_RA, static_cast<uint32_t>(i->b)))
                            CUFF_LOAD_FRAME();
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(AwaitF)
                    {
                        CUFF_VM_GUARDS();
                        awaitCheck(*fr, *i, *CUFF_NODE(AwaitExpr));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(AwaitM)
                    {
                        CUFF_VM_GUARDS();
                        const MethodCall &mc = *std::get_if<MethodCall>(&CUFF_NODE(AwaitExpr)->call->data);
                        const Value &receiver = CUFF_RA.v;
                        const ClassInfo::Method *m = receiver.isObject() ? receiver.asObject()->cls->findMethod(mc.nameId) : nullptr;
                        if (!m || !m->decl->isAsync)
                            throwAwaitOnNonAsync(mc.name, mc.loc);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(AwaitS)
                    {
                        CUFF_VM_GUARDS();
                        const SuperCall &sc = *std::get_if<SuperCall>(&CUFF_NODE(AwaitExpr)->call->data);
                        const ClassInfo::Method *m = parentOf(*fr, sc.loc).findMethod(sc.nameId);
                        if (m && !m->decl->isAsync)
                            throwAwaitOnNonAsync(sc.name, sc.loc);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Await)
                    {
                        if (awaitTask(CUFF_RA.v, *CUFF_NODE(AwaitExpr)))
                            goto suspend;
                        CUFF_VM_NEXT();
                    }
                    // A frame's result is left in its first register, which is released last. What an `init` returns
                    // is not used: its call gives the object, and that is in the first register already.
                    CUFF_VM_FAST(Ret)
                    {
                        if (CUFF_LIKELY(fr->flags.kind != bc::FrameKind::Construct))
                        {
                            Value &result = CUFF_RA.v;
                            if (&result != &regs[0].v)
                                regs[0].v.take(result);
                        }
                        goto do_return;
                    }
                    CUFF_VM_FAST(RetNil)
                    {
                        if (CUFF_LIKELY(fr->flags.kind != bc::FrameKind::Construct))
                            regs[0].v.clear();
                        goto do_return;
                    }
                    CUFF_VM_CASE(ArgJmp)
                    {
                        if (fr->argc > static_cast<uint32_t>(i->a))
                            ip += i->c;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(DefChk)
                    {
                        Reg &cell = CUFF_RA;
                        if (P->typedParams && i->x != 0 && CUFF_UNLIKELY(!isKind(cell.v, i->x)))
                            checkDefault(*fr, static_cast<uint32_t>(i->b), cell.v);
                        if (i->c)
                            cell.meta() = static_cast<uint32_t>(i->c);
                        CUFF_VM_NEXT();
                    }

                    // ---- loops ----
                    CUFF_VM_CASE(ForPrep)
                    {
                        Reg *base = &CUFF_RA;
                        const LoopStmt &loop = *CUFF_NODE(LoopStmt);
                        if (forPrepare(base, loop))
                        {
                            CUFF_TICK(loop.loc);
                            if (i->b != bc::kNoCell)
                                CUFF_RB.v.setNumber(base[0].v.asNumber());
                        }
                        else
                            ip += i->c;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(ForNext)
                    {
                        Reg *base = &CUFF_RA;
                        const double at = base[0].v.asNumber();
                        if (at != base[1].v.asNumber())
                        {
                            const double next = at + base[2].v.asNumber();
                            base[0].v.setNumber(next);
                            CUFF_TICK(CUFF_NODE(LoopStmt)->loc);
                            if (i->b != bc::kNoCell)
                                CUFF_RB.v.setNumber(next);
                            ip += i->c;
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(EachPrep)
                    {
                        eachPrepare(&CUFF_RA, CUFF_RB.v, *CUFF_NODE(LoopStmt));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(EachNext)
                    CUFF_EACH(ip += i->c, )
                    CUFF_VM_FAST(EachLoop)
                    CUFF_EACH(, ip += i->c)

                    // ---- statements ----
                    CUFF_VM_CASE(GlobalChk)
                    {
                        globalCheck(fr->flags.inFunction, fr->flags.isPure, *CUFF_NODE(GlobalStmt));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Bridge)
                    {
                        CUFF_RA.meta() = bc::kMetaDeclared;
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(DefFunc)
                    {
                        const FunctionDecl &decl = *CUFF_NODE(FunctionDecl);
                        if (fr->flags.inFunction)
                            throwNestedFunction(decl);
                        registerFunction(decl);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Use)
                    {
                        useStatement(*fr, *CUFF_NODE(UseStmt));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Fail)
                    {
                        failWith(CUFF_RA.v, *CUFF_NODE(FailStmt));
                    }
                    CUFF_VM_CASE(PlaceChk)
                    {
                        CUFF_VM_GUARDS();
                        placeCheck(*fr, *i, P->nodes[static_cast<size_t>(i - P->code.data())]);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(PlaceSet)
                    {
                        placeSet(*fr, *i, *CUFF_NODE(AssignStmt));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(CollOp)
                    {
                        collectionOp(*fr, *i, *CUFF_NODE(CollectionOpStmt));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(ListPush)
                    {
                        CUFF_SAVE(); // making room can run out of memory
                        if (CUFF_LIKELY(CUFF_RA.v.isList()))
                        {
                            ValueList &list = *CUFF_RA.v.asList();
                            if (CUFF_LIKELY(!list.constant && list.items.size() < limits::kMaxCollectionItems))
                            {
                                if (i->x & bc::kMoveSource)
                                    list.items.push_back(std::move(CUFF_RB.v));
                                else
                                    list.items.push_back(CUFF_RB.v);
                                CUFF_VM_NEXT();
                            }
                        }
                        {
                            Value v;
                            CUFF_TAKE(v, CUFF_RB.v, i->x & bc::kMoveSource);
                            applyCollectionOp(*CUFF_NODE(CollectionOpStmt), CUFF_RA.v, std::move(v));
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_FAST(SetIndex)
                    {
                        const Value &target = CUFF_RA.v;
                        const Value &index = CUFF_RB.v;
                        if (CUFF_LIKELY(target.isList() && index.isNumber() && !target.asList()->constant))
                            if (Value *item = itemAt(*target.asList(), index.asNumber()); CUFF_LIKELY(item != nullptr))
                            {
                                CUFF_TAKE(*item, CUFF_RC.v, i->x & bc::kMoveSource);
                                CUFF_VM_NEXT();
                            }
                        CUFF_SAVE();
                        {
                            Value v;
                            CUFF_TAKE(v, CUFF_RC.v, i->x & bc::kMoveSource);
                            writeIndex(target, index, std::move(v), CUFF_NODE(PlaceStep)->loc);
                        }
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ErrChk)
                    {
                        const OrElseStmt &oe = *CUFF_NODE(OrElseStmt);
                        checkDeclaredType(oe.errorType, CUFF_RA.v, oe.errorName, oe.errorType.loc);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(ChkRet)
                    {
                        if (!isKind(CUFF_RA.v, i->x))
                            checkReturned(*P->decl, CUFF_RA.v, *CUFF_NODE(ReturnStmt));
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(RetChk)
                    {
                        if (!fr->flags.inFunction)
                            throwReturnValueOutsideFunction(CUFF_NODE(ReturnStmt)->loc);
                        CUFF_VM_NEXT();
                    }
                    CUFF_VM_CASE(Raise)
                    {
                        raise(*fr, static_cast<bc::RaiseKind>(i->x), P->nodes[static_cast<size_t>(i - P->code.data())]);
                    }
                    CUFF_VM_CASE(Unpack)
                    {
                        unpack(&CUFF_RA, &CUFF_RB, *i, P->nodes[static_cast<size_t>(i - P->code.data())]);
                        CUFF_VM_NEXT();
                    }
#if !CUFF_VM_LABELS
                    case Op::Count:
                        break;
                    }
                    throw InternalEngineError("unknown instruction");
#endif

                do_return:
                {
                    if (CUFF_UNLIKELY(fr->flags.kind == bc::FrameKind::Construct))
                    {
                        CUFF_SAVE();
                        finishObject(*static_cast<ObjectData *>(fr->extra));
                    }
#ifdef CUFF_VM_CHECK
                    for (uint32_t k = 1; k < P->numCells; ++k)
                        if ((k < P->heldBegin || k >= P->heldEnd) && !regs[k].v.isPlain())
                            throw InternalEngineError("a register that is not looked at holds a counted value");
#endif
                    for (Reg *cell = regs + P->heldBegin, *end = regs + P->heldEnd; cell < end; ++cell)
                        cell->v.release();
                    Value *ret = fr->ret;
                    const uint32_t segment = fr->segment;
                    const uint32_t left = fr->number - 1;
                    fr = popFrame(fr);
                    const uint32_t below = left != 0 ? fr->segment : 0;
                    if (CUFF_UNLIKELY(below != segment))
                    {
                        curSeg_ = below;
                        segEnd_ = segments_[below].cells.get() + segments_[below].size;
                    }
                    // Most calls ask for the result in the very register it is in.
                    if (ret != &regs[0].v)
                        ret->take(regs[0].v);
                    if (left == stopCount)
                        return true;
                    ip = fr->ip;
                    regs = fr->regs;
                    P = fr->proto;
                    consts = P->consts.data();
                    CUFF_VM_NEXT();
                }
                suspend:
                    suspend_ = false;
                    return false;
                }
                catch (CuffError &e)
                {
                    // Finding the handler can fail in turn (no memory for the Error value it hands over). That
                    // failure leaves this handler, not the try above, so the `catch (...)` below would not see it.
                    bool handled;
                    try
                    {
                        handled = handleError(e, stopCount);
                    }
                    catch (...)
                    {
                        unwindTo(stopCount);
                        throw;
                    }
                    if (!handled)
                        throw;
                    CUFF_LOAD_FRAME();
                }
                catch (...)
                {
                    unwindTo(stopCount);
                    throw;
                }
            }

#undef CUFF_LOAD_FRAME
#undef CUFF_ENTER_FRAME
#undef CUFF_REG
#undef CUFF_RA
#undef CUFF_RB
#undef CUFF_RC
#undef CUFF_KB
#undef CUFF_KC
#undef CUFF_NODE
#undef CUFF_SITE_LOC
#undef CUFF_TICK
#undef CUFF_SAVE
#undef CUFF_VM_LABEL
#undef CUFF_VM_CASE
#undef CUFF_VM_FAST
#undef CUFF_VM_FORGET
#undef CUFF_VM_NOTE
#undef CUFF_VM_AGAIN
#undef CUFF_VM_GUARDS
#undef CUFF_VM_NEXT
#undef CUFF_CLEAR_LITTER
#undef CUFF_ARITH
#undef CUFF_ARITH_N
#undef CUFF_JUMP_N
#undef CUFF_COMPARE
#undef CUFF_JUMP_IF
#undef CUFF_JUMP_ORDERED
#undef CUFF_JUMP_EQUAL
#undef CUFF_EACH
#undef CUFF_INDEX
        }
#undef CUFF_TAKE

        CUFF_COLD void initModuleRoot()
        {
            moduleRoot_ = realPath(hostPath(config_.rootDir.empty() ? scriptDir_ : config_.rootDir)).path;
            // Worked out once, so that what is allowed stays what the host named even if the process changes its folder.
            fileGrants_.clear();
            for (const bool write : {false, true})
                for (const std::string &given : write ? config_.allowWrite : config_.allowRead)
                {
                    if (given.empty())
                        continue;
                    RealPath real = realPath(hostPath(given));
                    if (real.valid && !real.dangling)
                        fileGrants_.push_back({std::move(real.path), real.named.root_name(), write});
                }
        }

        // A module that is being loaded. When that fails, its file can be loaded again, another class can have the name of one
        // of its classes, and its name stands for what it did before.
        struct ImportMark
        {
            Interpreter &in;
            Module &module;
            bc::VarTable &home;
            const bc::VarTable::Module before;
            bool committed = false;

            ImportMark(Interpreter &i, Module &l, bc::VarTable &h, const bc::VarTable::Module &m) : in(i), module(l), home(h), before(m) {}
            ImportMark(const ImportMark &) = delete;
            ImportMark &operator=(const ImportMark &) = delete;
            ~ImportMark()
            {
                if (!committed)
                    takeBack();
            }
            CUFF_COLD void takeBack()
            {
                bc::VarTable::Module &m = *home.module(before.nameId);
                m.vars = before.vars;
                m.ambiguous = before.ambiguous;
                module.vars.failed = true;
                in.forEachClassOf(*module.program, [](Ref<ClassInfo> &cls) { cls->abandoned = true; });
            }
        };

        struct ImportDepthGuard
        {
            int &depth;
            explicit ImportDepthGuard(int &d) : depth(d) { ++depth; }
            ~ImportDepthGuard() { --depth; }
        };

        // ---- programs and modules ----------------------------------------------------------------------------------

        // Runs the top level of a program against `vars`: the main program against the interpreter's own variables, a
        // module against a table of its own. Each statement is compiled just before it runs, so the compiler knows
        // which variables the statements before it have declared, and a statement that is never reached costs
        // nothing. `pure`: a pure function asked for the module.
        void execProgram(const Program &program, bc::VarTable &vars, bool pure)
        {
            // A program that loads modules is checked once the last of them is there, when it is known what they declare.
            const bool checks = config_.check || kHoldsCheck;
            addModules(program, vars);
            declare(program, checks && program.afterModules == 0 ? &vars : nullptr);

            Proto proto;
            size_t done = 0;
            for (const auto &s : program.statements)
            {
                if (CUFF_UNLIKELY(done == program.afterModules) && done != 0 && checks)
                    check(program, vars, done);
                ++done;
                if (s->kind == StmtKind::FunctionDecl || s->kind == StmtKind::ClassDecl)
                    continue;
                const Reg *frame = freeCells();
                compiler_.compileStatement(*s, vars, program.source, proto, frame);
                if (CUFF_UNLIKELY(frame + proto.numCells > segEnd_)) // enterPlain starts another block of registers for it
                    compiler_.compileStatement(*s, vars, program.source, proto, nullptr);
                if (CUFF_UNLIKELY(config_.onCompiled != nullptr))
                    config_.onCompiled(proto);
                Value ignored;
                Frame *f = enterPlain(&proto, &ignored);
                f->extra = &vars;
                f->flags.kind = bc::FrameKind::TopLevel;
                f->flags.isPure = pure;
                runToEnd(top_->number - 1);
            }
        }

        // `use DLC:name` adds a library's functions; `use name from path` runs a module once and lets the file that the
        // statement is in read its variables as `name.variable`.
        CUFF_NOINLINE void useStatement(Frame &fr, const UseStmt &use)
        {
            if (use.isDLC)
            {
                DLCOptions dlcOpts;
                dlcOpts.network.enabled = config_.networkEnabled;
                dlcOpts.network.allowPrivateTargets = config_.allowPrivateNetworkTargets;
                dlcOpts.filesystem.enabled = config_.filesystemEnabled;
                dlcOpts.hardware.hardware = &config_.hardware;
                dlcOpts.filesystem.root = moduleRoot_;
                dlcOpts.filesystem.grants = fileGrants_;
                for (const auto &lib : use.dlcs)
                    registerDLC(lib.name, natives_, lib.loc, dlcOpts);
                for (const auto &host : hostNatives_)
                    natives_[host.first] = host.second;
                return;
            }
            loadCustomModule(fr, use.name, use.path, use.loc);
        }

        // The names that the text of `home` can read modules by. One that may stand for two modules from now on is one that the
        // functions compiled so far did not have to ask about.
        CUFF_COLD void addModules(const Program &program, bc::VarTable &home)
        {
            bool changed = false;
            for (const UseStmt *use : program.modules)
                changed = home.addModule(*use) || changed;
            if (changed)
                snapshotsChanged();
        }

        // From now on the text of `home` reads the variables of a module by this name.
        static void nameModule(bc::VarTable::Module &m, bc::VarTable *vars)
        {
            m.ambiguous = m.ambiguous || (m.vars && m.vars != vars);
            m.vars = vars;
        }

        // A module that was loaded while another one ran that then failed may read that one, which has now been loaded again.
        CUFF_COLD void renameModules(const bc::VarTable *from, bc::VarTable *to)
        {
            for (const auto &loaded : loadedModules_)
                for (bc::VarTable::Module &m : loaded->vars.modules)
                    if (m.vars == from)
                        m.vars = to;
        }

        CUFF_COLD void loadCustomModule(Frame &fr, const std::string &moduleName, const std::string &relPath, const SourceLocation &loc)
        {
            namespace fs = std::filesystem;
            const std::string shown = (relPath.empty() ? std::string() : relPath + "/") + moduleName + ".cuff";

            fs::path rel = pathOfUtf8(relPath);  // plain construction would read it as ANSI on Windows
            if (rel.has_root_name() || rel.has_root_directory())
                throw ModuleError(ErrorCode::ModuleAccessDenied,
                                  "absolute module paths are not allowed ('use " + moduleName + " from " + relPath + "')", loc,
                                  "use a path relative to the running script, e.g. ./lib");

            fs::path full = hostPath(scriptDir_) / rel / pathOfUtf8(moduleName + ".cuff");
            std::error_code ec;
            const RealPath real = realPath(full);
            const fs::path &canon = real.path;

            if (!real.valid || !isInsideRoot(canon, moduleRoot_))
                throw ModuleError(ErrorCode::ModuleAccessDenied,
                                  "module '" + shown + "' resolves outside the allowed directory", loc,
                                  "keep imported modules inside the script's directory, or run with --root <dir> to widen it");

            const std::string key = utf8OfPath(canon);  // string() throws on Windows for a name outside the ANSI code page

            bc::VarTable &home = *fr.proto->home;
            bc::VarTable::Module &named = *home.module(internName(moduleName));
            if (moduleVars_.empty() && !config_.scriptFile.empty())
                importedPaths_.emplace(utf8OfPath(realPath(hostPath(config_.scriptFile)).path), &globals_);
            const auto known = importedPaths_.find(key);
            bc::VarTable *const earlier = known == importedPaths_.end() ? nullptr : known->second;
            if (earlier && !earlier->failed)
            {
                nameModule(named, earlier);
                return;
            }

            if (moduleDepth_ >= limits::kMaxImportDepth)
                throw ModuleError(ErrorCode::ModuleLimitExceeded,
                                  "modules are imported too deeply (maximum is " + std::to_string(limits::kMaxImportDepth) + " levels)", loc);

            if (!fs::exists(canon, ec))
                throw ModuleError(ErrorCode::ModuleNotFound,
                                  "could not find module file '" + shown + "' for 'use " + moduleName + " from " + relPath + "'",
                                  loc, "paths are resolved relative to the running script's directory");
            if (!fs::is_regular_file(canon, ec))
                throw ModuleError(ErrorCode::ModuleAccessDenied, "module '" + shown + "' is not a regular file", loc);
            const auto size = fs::file_size(canon, ec);
            if (ec || size > limits::kMaxSourceBytes)
                throw ModuleError(ErrorCode::ModuleLimitExceeded,
                                  "module '" + shown + "' is larger than the source limit of " + limits::formatBytes(limits::kMaxSourceBytes), loc);

            std::ifstream file(canon, std::ios::binary);
            if (!file)
                throw ModuleError(ErrorCode::ModuleNotFound,
                                  "could not read module file '" + shown + "' for 'use " + moduleName + " from " + relPath + "'", loc);
            std::string text(static_cast<size_t>(size), '\0');
            file.read(text.data(), static_cast<std::streamsize>(size));
            text.resize(static_cast<size_t>(file.gcount()));
            const SourceRef source = makeSourceRef(std::move(text), shown);

            std::unique_ptr<Program> modProgram;
            try
            {
                modProgram = parseProgram(source);
            }
            catch (const CuffError &e)
            {
                // Reported at the `use` statement, with the module's own line shown beneath it.
                ModuleError err(ErrorCode::ModuleParseFailed, "failed to parse module '" + shown + "': " + e.message, loc);
                err.related = "  in '" + shown + "' [" + errorCodeTag(e.code) + "] at " + e.location.toString() + ":";
                Snippet snippet;
                if (buildSnippet(source->text, e.location, snippet))
                    err.related += "\n" + formatSnippet(snippet, e.message, "  ");
                else
                    err.related += " " + e.message;
                throw err;
            }

            // The module's AST must outlive its functions, which stay registered even if the module body fails.
            loadedModules_.push_back(std::make_unique<Module>());
            Module &module = *loadedModules_.back();
            module.program = std::move(modProgram);
            const Program &program = *module.program;
            moduleVars_.emplace(source.get(), &module.vars);
            importedPaths_[key] = &module.vars;
            if (earlier)
                renameModules(earlier, &module.vars);
            ImportMark mark(*this, module, home, named);
            nameModule(named, &module.vars);

            ImportDepthGuard depthGuard(moduleDepth_);
            guardNative(loc);
            try
            {
                execProgram(program, module.vars, fr.flags.isPure);
            }
            catch (CuffError &e)
            {
                e.attachSource(program.source);
                throw;
            }
            module.vars.complete = true;
            mark.committed = true;
        }

    };

}

#include "../check/Checker.h"
