#pragma once

#include "../common/NameInterner.h"
#include "../common/SourceText.h"
#include "../interpreter/Value.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cuff
{
    struct FunctionDecl;
}

namespace cuff::bc
{

    // One place a value can be: a register of a running function, or a variable of a program's top level. `meta` says
    // what a variable was declared as; the machine reads it only where the compiler could not work the answer out.
    // It is laid out as a Value, so the registers with the arguments of a call are an array of values (Arguments).
    struct Reg
    {
        Value v;

        Reg() { v.note_ = 0; }
        Reg(const Value &value, uint32_t meta) : v(value) { v.note_ = meta; }
        Reg(const Reg &o) : v(o.v) { v.note_ = o.v.note_; }
        Reg &operator=(const Reg &o)
        {
            v = o.v;
            v.note_ = o.v.note_;
            return *this;
        }

        uint32_t &meta() { return v.note_; }
        uint32_t meta() const { return v.note_; }
    };
    static_assert(sizeof(Reg) == sizeof(Value), "registers are values side by side");

    // meta: bit 0 declared, bit 1 constant, bit 2 the value may not be of the declared type (a declaration that failed
    // and was recovered by `or_else` holds `empty`), bit 3 compiled code has assumed something about this variable,
    // and the declared type above them (0 accepts every value; see Compiler::typeCode).
    constexpr uint32_t kMetaDeclared = 1u << 0;
    constexpr uint32_t kMetaConst = 1u << 1;
    constexpr uint32_t kMetaLoose = 1u << 2;
    constexpr uint32_t kMetaWatched = 1u << 3;
    constexpr uint32_t kMetaTypeShift = 4;
    constexpr uint32_t kMetaAttrs = ~(kMetaLoose | kMetaWatched);

    constexpr uint32_t makeMeta(uint32_t typeCode, bool isConstant)
    {
        return (typeCode << kMetaTypeShift) | (isConstant ? kMetaConst : 0u) | kMetaDeclared;
    }

    // A class as a declared type is its name's number above this; below it is a TypeKind.
    constexpr uint32_t kClassTypeBase = 16;

    constexpr int32_t kCellBytes = static_cast<int32_t>(sizeof(Reg));
    constexpr int32_t kConstBytes = static_cast<int32_t>(sizeof(Value));
    constexpr int32_t kNoCell = -1;

    // The instruction set, with what each instruction's operands `a`, `b` and `c` are: `r` a register, `k` a constant,
    // `g` a variable of the top level, `j` a jump, `n` a name to look up, `m` a variable's meta, `t` a declared type,
    // `o` the root of a place (what it is depends on the root's kind in `x`), `c` an inline cache, `f` the name of a
    // function or class, `i` a plain number, `-` not used.
    // docs/internals/bytecode.md describes each instruction, and debug/BytecodePrinter.h prints them.
#define CUFF_OPCODES(X)                                                                                                \
    X(LoadK, "rk-") X(LoadNil, "r--") X(LoadBool, "r--") X(Move, "rr-") X(Take, "rr-") X(GetG, "rg-")                  \
    X(GetGC, "rg-") X(SetG, "gr-") X(SetGU, "gr-") X(CheckG, "g--") X(DeclG, "grm") X(PlaceholdG, "g-m")               \
    X(GetName, "rn-") X(GetModule, "rn-") X(Store, "rrt") X(Decl, "rrm") X(SetMeta, "r-m") X(Undecl, "ri-") X(ChkDecl, "rr-")              \
    X(Freeze, "r--") X(PlaceholdL, "r-m") X(BindL, "rrm") X(BindG, "grm") X(ChkLoop, "r--") X(Add, "rrr")              \
    X(Sub, "rrr") X(Mul, "rrr") X(Div, "rrr") X(Mod, "rrr") X(Pow, "rrr") X(AddK, "rrk") X(SubK, "rrk")                \
    X(MulK, "rrk") X(DivK, "rrk") X(ModK, "rrk") X(PowK, "rrk") X(KSub, "rrk") X(KDiv, "rrk") X(Neg, "rr-") X(Not, "rr-") X(ToBool, "rr-") \
    X(Lt, "rrr") X(Le, "rrr") X(Gt, "rrr") X(Ge, "rrr") X(Eq, "rrr") X(Ne, "rrr") X(Matches, "rrr") X(Isa, "rr-")      \
    X(Jmp, "--j")                                                                                                      \
    X(JmpIf, "r-j") X(JLt, "rrj") X(JLe, "rrj") X(JGt, "rrj") X(JGe, "rrj") X(JEq, "rrj")                              \
    X(JLtK, "rkj") X(JLeK, "rkj") X(JGtK, "rkj") X(JGeK, "rkj") X(JEqK, "rkj")                                         \
    X(JNotIf, "r-j") X(JNotLt, "rrj") X(JNotLe, "rrj") X(JNotGt, "rrj") X(JNotGe, "rrj") X(JNotEq, "rrj")              \
    X(JNotLtK, "rkj") X(JNotLeK, "rkj") X(JNotGtK, "rkj") X(JNotGeK, "rkj") X(JNotEqK, "rkj")                          \
    X(MoveN, "rr-") X(AddN, "rrr") X(SubN, "rrr") X(MulN, "rrr") X(DivN, "rrr") X(ModN, "rrr")                         \
    X(AddNK, "rrk") X(SubNK, "rrk") X(MulNK, "rrk") X(DivNK, "rrk") X(ModNK, "rrk") X(KSubN, "rrk") X(KDivN, "rrk")    \
    X(JLtN, "rrj") X(JLeN, "rrj") X(JGtN, "rrj") X(JGeN, "rrj") X(JEqN, "rrj")                                         \
    X(JLtNK, "rkj") X(JLeNK, "rkj") X(JGtNK, "rkj") X(JGeNK, "rkj") X(JEqNK, "rkj")                                    \
    X(JNotLtN, "rrj") X(JNotLeN, "rrj") X(JNotGtN, "rrj") X(JNotGeN, "rrj") X(JNotEqN, "rrj")                          \
    X(JNotLtNK, "rkj") X(JNotLeNK, "rkj") X(JNotGtNK, "rkj") X(JNotGeNK, "rkj") X(JNotEqNK, "rkj")                     \
    X(JAnd, "rrj") X(JOr, "rrj")                                                                                       \
    X(NewList, "rri") X(ListAdd, "rr-") X(NewMap, "r-i") X(MapSet, "rrr") X(ChkKey, "r--") X(Index, "rrr") X(IndexK, "rrk") X(Index2, "rrr")             \
    X(Slice, "rrr") X(ToStr, "r--") X(Concat, "rr-") X(JoinPart, "rrr") X(JoinEnd, "rrr") X(GetField, "rrc") X(SetField, "rrc") X(With, "rr-")              \
    X(Call, "rif") X(CallF, "rif") X(CallN, "rif") X(CallC, "rif") X(CallW, "rii") X(CallM, "ric") X(CallS, "ri-") X(AwaitF, "--i") X(AwaitM, "r--")                   \
    X(AwaitS, "---") X(Await, "r--") X(Ret, "r--") X(RetNil, "---") X(ArgJmp, "i-j") X(DefChk, "rim") X(ForPrep, "rrj")                \
    X(ForNext, "rrj") X(EachPrep, "rr-") X(EachNext, "rrj") X(EachLoop, "rrj") X(GlobalChk, "---") X(Bridge, "r--") X(DefFunc, "---")     \
    X(Use, "---") X(Fail, "r--") X(PlaceChk, "--o") X(PlaceSet, "rro") X(CollOp, "rro") X(ListPush, "rr-")             \
    X(SetIndex, "rrr") X(ErrChk, "r--") X(ChkRet, "r--") X(RetChk, "---") X(Raise, "---") X(Unpack, "rri")

    enum class Op : uint16_t
    {
#define CUFF_OP_ENUM(name, operands) name,
        CUFF_OPCODES(CUFF_OP_ENUM)
#undef CUFF_OP_ENUM
        Count
    };

    // Registers and constants are byte offsets (from the frame's first register, from the first constant), so that
    // reaching one is an addition; a jump is counted in instructions from the instruction after it.
    struct Instr
    {
        const void *code; // where the machine does this instruction (not where it goes through a switch)
        uint16_t op;
        uint16_t x;
        int32_t a;
        int32_t b;
        int32_t c;
    };

    // A call by a name, whose syntax tree node is a FunctionCall, and a call of any kind.
    constexpr bool isCallByName(Op op) { return op >= Op::Call && op <= Op::CallW; }
    constexpr bool isCall(Op op) { return op >= Op::Call && op <= Op::CallS; }

    // The jump that is taken when the test of `op` (JmpIf to JEqK) does not hold.
    constexpr Op jumpUnless(Op op)
    {
        return static_cast<Op>(static_cast<int>(op) + static_cast<int>(Op::JNotIf) - static_cast<int>(Op::JmpIf));
    }

    // `x` of a conditional jump.
    constexpr uint16_t kJumpTicks = 1; // taking the jump is one pass of a loop: count it against the step budget

    // `x` of Store, of Add and of the instructions that take a value out of a register.
    constexpr uint16_t kKindMask = 0xFF;
    constexpr uint16_t kMoveSource = 0x100; // the source is a temporary: take it instead of copying it (Add: the left one)

    // `x` of an operator with a number constant: the constant is what stands on the left.
    constexpr uint16_t kConstantLeft = 0x200;

    // `x` of JoinPart. JoinEnd has kJoinLists as well, with kMoveSource for its left operand as Add has it.
    constexpr uint16_t kJoinFirst = 1; // `a` holds nothing yet
    constexpr uint16_t kJoinTake = 2;  // the part is a temporary: take it
    constexpr uint16_t kJoinLists = 4; // lists may be put together too: nothing worked out before JoinEnd can change one

    // `x` of EachPrep: every item is taken apart. And of Unpack (with kMoveSource): what is taken apart comes from a loop.
    constexpr uint16_t kEachParts = 1;

    // `x` of Index2 is the number of the register that holds the second index.
    constexpr uint32_t kSecondIndexCells = 1u << 16;

    // `x` of the call instructions.
    constexpr uint16_t kCallAwaited = 1;
    constexpr uint16_t kCallDiscard = 2; // the call is a statement of its own: nothing uses its value
    constexpr uint16_t kCallTypes = 4;   // CallF, CallC: the types of the arguments have to be checked at every call
    // Registers above the arguments, which become the callee's, may still hold a counted value that an expression worked
    // out earlier needed for a moment. It is let go first: a call begins with none, and RegisterKinds counts on that.
    constexpr uint16_t kCallLitter = 8;

    // The types the compiler could prove of the first arguments of a call, four bits each (a TypeKind, 0 for unknown).
    constexpr uint32_t kProvenArgs = 8;

    // What a statically known error is (Raise).
    enum class RaiseKind : uint16_t
    {
        ConstantName,     // a constant whose name is not in capitals
        ConstantAssign,   // an assignment to a constant
        ConstantCollection,
        StopOutsideLoop,
        SkipOutsideLoop,
        ReturnOutsideFunction,
        PureFieldWrite,
        PureFieldWriteCollection,
        LoopConstant, // a constant used as a loop variable
        NothingReturned, // the end of a function that has to return a value of its type
    };

    // Where a place (the target of an assignment, `add` or `remove`) starts.
    enum class RootKind : uint16_t
    {
        Self,    // c: unused
        WithObj, // c: the register of the `with` object
        Local,   // c: the variable's register
        Global,  // c: the variable (g)
        Name,    // c: a NameRec, looked up when the statement runs
    };
    constexpr uint16_t kRootMask = 0x0F;
    constexpr uint16_t kRootCollection = 0x10; // the place is the target of `add` or `remove`, not of an assignment

    // An `or_else`: an error raised by instructions [start, end) of the function continues at `target`. `errCell`
    // is the register that receives the Error object, or kNoCell. `type` is the type it is declared with (see
    // Compiler::typeCode): an error that is not of it goes past the handler.
    struct Handler
    {
        uint32_t start;
        uint32_t end;
        uint32_t target;
        int32_t errCell;
        uint32_t type;
    };

    // One step of looking a name up when the program runs, from the innermost scope outwards.
    struct NameStep
    {
        enum Kind : uint8_t
        {
            Local,      // a: register. The variable if its declaration has run
            LocalSure,  // a: register. Its declaration has run
            With,       // a: register of a `with` object, b: cache. A field of that object
            Bridge,     // a: register whose meta says `global name` has run, b: g
            BridgeSure, // b: g. `global name` has run
            Global,     // b: g. A variable of the top level this code belongs to
        };
        Kind kind;
        int32_t a;
        int32_t b;
    };

    struct NameRec
    {
        uint32_t nameId;
        const std::string *name;
        uint32_t firstStep;
        uint32_t stepCount;
    };

    // What GetField or SetField found out about the class of the last object: the field's place, and for a write its
    // declared type (see typeCode). `cls` is only filled in when the code the instruction is in may do this to the field
    // of any object of that class, so a match settles that too.
    struct FieldCache
    {
        const void *cls = nullptr; // ClassInfo
        uint32_t index = 0;
        uint32_t type = 0;
    };

    struct Proto;
    class VarTable;

    // The same for a method call: the method, which the code may call, and its compiled form.
    struct MethodCache
    {
        const void *cls = nullptr;    // ClassInfo
        const void *method = nullptr; // ClassInfo::Method
        Proto *proto = nullptr;
        uint32_t proven = 0;     // see kProvenArgs
        bool checkTypes = false; // the types of the arguments have to be checked at every call
        uint32_t receiver = 0;         // a built-in method: the ValueType of its receiver plus one,
        const void *library = nullptr; // and its function (NativeFn)
    };

    // Whether a class has a field of a given name, for a name written inside a `with` block.
    struct WithCache
    {
        uint32_t serial = 0;
        int32_t index = -1;
    };

    // What a frame is for. The calls, which count against limits::kMaxCallDepth, come last.
    enum class FrameKind : uint8_t
    {
        Value,     // a default value
        TopLevel,  // a statement of a program's top level; `extra` is the program's variables (VarTable)
        Call,
        HostCall,  // a call the engine or a host makes: `extra` is its location (a call from bytecode has its instruction)
        Construct, // an `init`: `extra` is the object, which is the call's result
    };

    struct FrameFlags
    {
        bool isPure = false;
        bool inFunction = false;
        bool noStamp = false; // the error leaving it points into the caller's text, not its own
        FrameKind kind = FrameKind::Value;
    };

    // The compiled form of a function, of one statement of a program's top level, or of the default value of a field.
    struct Proto
    {
        enum class Kind : uint8_t
        {
            Function,
            TopLevel,
            Thunk
        };

        std::vector<Instr> code;
        std::vector<const void *> nodes; // the syntax tree node each instruction came from: names and locations for errors
        std::vector<Value> consts;
        std::vector<Reg *> gcells;
        VarTable *home = nullptr;   // the variables of the top level that the code is written under
        const Reg *frame = nullptr; // a top-level statement that takes the program's variables as operands: its registers
        std::vector<Handler> handlers;
        std::vector<NameRec> names;
        std::vector<NameStep> steps;
        std::vector<std::vector<int32_t>> withLists; // the `with` objects around a call, innermost first
        std::vector<FieldCache> fieldCaches;
        std::vector<MethodCache> methodCaches;
        std::vector<WithCache> withCaches;
        std::vector<uint32_t> paramMeta;
        std::unordered_map<uint32_t, const SourceLocation *> tickLocs; // the loop a pass-counting jump belongs to
        std::vector<std::pair<uint32_t, uint32_t>> provenArgs; // the calls with a type to tell (kProvenArgs), in order
        std::unordered_map<uint32_t, uint32_t> callRecs; // a call by a name that a variable in scope also has: its NameRec

        Kind kind = Kind::Function;
        FrameFlags callFlags; // what the frame of a call to it starts with
        bool ready = false;
        bool isPure = false;
        bool isAsync = false;
        bool isMethod = false;
        bool typedParams = false;
        bool usesMeta = false;       // some variable's meta is read: clear the named registers' meta on entry
        bool usesSnapshot = false;   // compiled against what the program's variables were declared as at the time
        uint32_t numCells = 0;
        uint32_t heldBegin = 1; // the registers, after the first, that can hold something counted when a call returns:
        uint32_t heldEnd = 0;   // all others need not be looked at (Compiler::RegisterKinds)
        uint32_t namedBegin = 0; // the registers of named variables other than parameters
        uint32_t namedEnd = 0;
        uint32_t nparams = 0;
        uint32_t required = 0;
        uint32_t paramBase = 0; // 1 for a method: register 0 is `self`
        const FunctionDecl *decl = nullptr;
        SourceRef source;
        uint32_t line = 0; // where the code was written, for a listing

        // The register after the last argument of a call.
        static uint32_t firstAboveArguments(const Instr &call)
        {
            const Op op = static_cast<Op>(call.op);
            const bool receiver = op == Op::CallM || op == Op::CallW || op == Op::CallS; // in front of the arguments
            return static_cast<uint32_t>(call.a / kCellBytes + call.b) + (receiver ? 1 : 0);
        }
    };

    // The variables of a program's top level (or of a module's). The compiler gives each name a slot when it first
    // meets it, declared or not, and compiled code holds the slot's address, which never changes.
    class VarTable
    {
    public:
        VarTable() = default;
        VarTable(const VarTable &) = delete;
        VarTable &operator=(const VarTable &) = delete;

        Reg *slotFor(uint32_t nameId)
        {
            auto it = index_.find(nameId);
            if (it != index_.end())
                return at(it->second);
            const uint32_t idx = size_;
            if ((idx & (kChunk - 1)) == 0)
                chunks_.push_back(std::make_unique<Reg[]>(kChunk));
            index_.emplace(nameId, idx);
            ++size_;
            return at(idx);
        }

        Reg *find(uint32_t nameId)
        {
            auto it = index_.find(nameId);
            return it == index_.end() ? nullptr : at(it->second);
        }

        bool isDeclared(uint32_t nameId) const
        {
            auto it = index_.find(nameId);
            return it != index_.end() && (chunks_[it->second / kChunk][it->second % kChunk].meta() & kMetaDeclared);
        }

        // The modules that the text of this table names in a `use`, in any part of it.
        struct Module
        {
            uint32_t nameId;
            const UseStmt *use;
            bool several = false;     // another `use` has the name and another path, so it may come to stand for two modules
            bool ambiguous = false;   // it does
            VarTable *vars = nullptr; // what it stands for, from the time its `use` runs
        };
        std::vector<Module> modules;
        bool complete = false; // the table of a module that has run to its end: nothing in it is declared any more
        bool failed = false;   // the table of a module that ended with an error: its file can be loaded again

        // True when a name that stood for one module may stand for two from now on.
        CUFF_COLD bool addModule(const UseStmt &use)
        {
            const uint32_t nameId = internName(use.name);
            if (Module *known = module(nameId))
            {
                const bool before = known->several;
                known->several = before || known->use->path != use.path;
                return known->several != before;
            }
            modules.push_back({nameId, &use});
            return false;
        }

        CUFF_NOINLINE Module *module(uint32_t nameId)
        {
            for (Module &m : modules)
                if (m.nameId == nameId)
                    return &m;
            return nullptr;
        }

    private:
        Reg *at(size_t i) { return &chunks_[i / kChunk][i % kChunk]; }

        static constexpr size_t kChunk = 64;
        std::vector<std::unique_ptr<Reg[]>> chunks_;
        uint32_t size_ = 0;
        std::unordered_map<uint32_t, uint32_t> index_;
    };

}
