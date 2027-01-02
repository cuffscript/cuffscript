#pragma once

#include "Bytecode.h"
#include "../common/Arithmetic.h"
#include "../common/Attributes.h"
#include "../common/CuffError.h"
#include "../parser/ASTNodes.h"
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cuff::bc
{

    inline uint32_t typeCode(const TypeSpec &type)
    {
        return type.kind == TypeKind::Class ? kClassTypeBase + type.classNameId : static_cast<uint32_t>(type.kind);
    }

    // Turns one function, one statement of a program's top level, or the default value of a field into a Proto.
    //
    // A variable of a function lives in a register, and the compiler decides for every use of a name what it stands
    // for. Where the text settles it (the declaration is an earlier statement of the same block or of a block around
    // it, so it has run whenever the use runs), the use is the register itself. Where it does not (a name declared in
    // an `if` and used after it, a name inside a `with` block, a declaration recovered by `or_else`), the use becomes a
    // lookup the machine performs with the rules of the language, and the variable's meta records what the compiler
    // could not know. The second form is always right; the first is used only where it gives the same answer.
    class Compiler
    {
    public:
        // Where the machine does each instruction, by its Op; null when it goes through a switch.
        void setMachineCode(const void *const *table) { machine_ = table; }
        const void *machineCode(Op op) const { return machine_ ? machine_[static_cast<size_t>(op)] : nullptr; }

        // Below this address the compiler stops following nested syntax and raises E4-017 (Interpreter::planStack).
        void setStackLimit(uintptr_t limit) { stackLimit_ = limit; }

        // `home`: the variables that `global` reaches, those of the text that the function is in.
        void compileFunction(const FunctionDecl &decl, VarTable &home, Proto &p)
        {
            begin(Proto::Kind::Function, home, decl.source);
            decl_ = &decl;
            scanFunction(decl);
            run(p, [&] { genFunction(decl); });
            p.decl = &decl;
            p.line = static_cast<uint32_t>(decl.loc.line);
            p.isPure = decl.isPure;
            p.callFlags.isPure = decl.isPure;
            p.callFlags.inFunction = true;
            p.callFlags.kind = FrameKind::Call;
            p.isAsync = decl.isAsync;
            p.isMethod = decl.isMethod;
            p.typedParams = decl.hasTypedParams;
            p.nparams = static_cast<uint32_t>(decl.params.size());
            p.required = static_cast<uint32_t>(decl.requiredParams);
            p.paramBase = decl.isMethod ? 1 : 0;
            p.paramMeta.clear();
            for (const TypeSpec &t : decl.paramTypes)
                p.paramMeta.push_back(makeMeta(typeCode(t), false));
        }

        // `frame` is where the first register of the statement's frame will be. A statement is run once, right after it
        // is compiled, so the distance from there to each of the program's variables is known here, and an instruction
        // can take such a variable for an operand as it takes a register. With no `frame` (or for a variable too far
        // away) they are read and written by instructions of their own.
        void compileStatement(const Stmt &stmt, VarTable &table, const SourceRef &source, Proto &p, [[maybe_unused]] const Reg *frame)
        {
            begin(Proto::Kind::TopLevel, table, source);
#if !defined(CUFF_DYNAMIC_NAMES) && !defined(CUFF_FAR_GLOBALS)
            frame_ = frame;
#endif
            scanStmt(stmt, 0, false);
            finishScan();
            run(p, [&]
                {
                    compileStmt(stmt);
                    emit(Op::RetNil);
                });
            p.line = static_cast<uint32_t>(stmt.location().line);
        }

        void compileThunk(const Expr &expr, VarTable &home, const SourceRef &source, Proto &p)
        {
            begin(Proto::Kind::Thunk, home, source);
            finishScan();
            run(p, [&]
                {
                    const Operand v = gen(expr, kNoCell);
                    emit(Op::Ret, 0, off(v.cell));
                });
            p.line = static_cast<uint32_t>(locOf(expr).line);
        }

    private:
        // ---- what the text declares ------------------------------------------------------------------------------

        struct Var
        {
            uint32_t nameId = 0;
            uint32_t scope = 0;
            uint32_t cell = 0;
            uint32_t firstMeta = 0;
            bool sameAttrs = true;    // every statement that declares it gives it the same type, and none is constant
            bool anyConst = false;
            bool placeholder = false; // a declaration of it is guarded by or_else, which declares it `empty` on failure
            bool loopVar = false;
            bool needsMeta = false;   // some use has to ask the machine whether, and as what, it is declared
            bool hidden = false;      // a parameter whose default has not been reached yet
            bool definite = false;    // declared for certain at the statement being compiled
            bool defStatic = false;   // ... and as what is known too
            uint32_t defMeta = 0;
        };

        struct Scope
        {
            int parent = -1;
            bool isWith = false;
            int32_t withCell = kNoCell;
            std::vector<uint32_t> vars;
        };

        struct Bridge
        {
            uint32_t nameId = 0;
            uint32_t cell = 0;
            bool definite = false;
        };

        struct Operand
        {
            uint32_t cell;
            bool temp; // a register this expression owns: it may be taken from
        };

        struct Undo
        {
            enum Kind : uint8_t
            {
                OfVar,
                OfBridge,
                OfGlobal
            } kind;
            uint32_t index;
            bool definite;
            bool defStatic;
            uint32_t defMeta;
        };

        struct LoopCtx
        {
            std::vector<uint32_t> stops;
            std::vector<uint32_t> skips;
        };

        const void *const *machine_ = nullptr;
        uintptr_t stackLimit_ = 0;

        Proto::Kind kind_ = Proto::Kind::Function;
        VarTable *table_ = nullptr; // the variables of the top level that the code is written under
        const FunctionDecl *decl_ = nullptr;
        SourceRef source_;

        std::vector<Var> vars_;
        std::vector<Scope> scopes_;
        std::vector<Bridge> bridges_;
        std::unordered_map<uint64_t, uint32_t> varIndex_;
        std::unordered_map<const void *, uint32_t> scopeOf_;
        // The names this top-level statement declares at the top level. `same`: always as `meta`, which is no constant's.
        struct TopSite
        {
            uint32_t meta;
            bool same;
        };
        std::unordered_map<uint32_t, TopSite> topSites_;
        const Reg *frame_ = nullptr; // see compileStatement
        uint32_t namedEnd_ = 0;

        // Reset for each pass.
        Proto *p_ = nullptr;
        uint32_t top_ = 0;
        uint32_t maxCells_ = 0;
        uint32_t curScope_ = 0;
        bool restart_ = false;
        bool usesMeta_ = false;
        bool usesSnapshot_ = false;
        std::vector<Undo> undo_;
        std::vector<std::pair<const Expr *, uint32_t>> again_; // the registers of the indexes of the place being assigned to (AgainExpr)
        std::vector<LoopCtx> loops_;
        std::unordered_map<uint32_t, bool> topDefinite_;
        std::unordered_map<uint64_t, int32_t> numberConsts_;
        std::unordered_map<const void *, int32_t> pointerConsts_;
        std::unordered_map<Reg *, int32_t> gIndex_;
        std::unordered_map<int32_t, TypeKind> globalKinds_; // of each variable of the top level taken as an operand, by its `off`
        bool hasLoop_ = false;

        // A cell from here on stands for a variable of the top level that is reached as a register is: the g of the
        // variable, added to this.
        static constexpr uint32_t kGlobalCells = 1u << 28;

        int32_t off(uint32_t cell) const
        {
            if (cell < kGlobalCells)
                return static_cast<int32_t>(cell) * kCellBytes;
            return static_cast<int32_t>(distance(p_->gcells[cell - kGlobalCells]));
        }

        // The cell for variable `g` of the top level, whose value is of this type wherever the statement uses it as a cell
        // (Any when that is not known).
        uint32_t globalCell(int32_t g, TypeKind kind)
        {
            const uint32_t cell = kGlobalCells + static_cast<uint32_t>(g);
            TypeKind &known = globalKinds_.emplace(off(cell), kind).first->second;
            if (known != kind)
                known = TypeKind::Any;
            return cell;
        }

        intptr_t distance(const Reg *slot) const { return reinterpret_cast<intptr_t>(slot) - reinterpret_cast<intptr_t>(frame_); }

        bool inReach(const Reg *slot) const
        {
            return frame_ && distance(slot) >= INT32_MIN && distance(slot) <= INT32_MAX;
        }

        void begin(Proto::Kind kind, VarTable &table, const SourceRef &source)
        {
            kind_ = kind;
            table_ = &table;
            decl_ = nullptr;
            source_ = source;
            vars_.clear();
            scopes_.clear();
            bridges_.clear();
            varIndex_.clear();
            scopeOf_.clear();
            topSites_.clear();
            frame_ = nullptr;
            scopes_.emplace_back();
        }

        template <typename Body>
        void run(Proto &p, Body body)
        {
            p_ = &p;
#ifdef CUFF_DYNAMIC_NAMES
            // A build for the tests: every variable is asked for at run time, so the paths that ordinary code only
            // takes for its unusual names run the whole suite.
            for (Var &v : vars_)
                v.needsMeta = true;
#endif
            // The first pass assumes that no variable needs its meta kept. A use that does (needMeta) asks for another
            // pass, and that pass can find more of them. They are few, so this settles at once in practice; after three
            // passes every variable keeps its meta, which leaves nothing to ask for.
            for (int pass = 0;; ++pass)
            {
                resetPass(p);
                body();
                if (!restart_)
                    break;
                if (pass == 2)
                    for (Var &v : vars_)
                        v.needsMeta = true;
            }
            p.kind = kind_;
            p.source = source_;
            p.home = table_;
            p.frame = frame_;
            p.numCells = maxCells_ + 1; // one spare register, so a call with no arguments has somewhere to return to
            p.namedBegin = kind_ == Proto::Kind::Function && decl_ ? (decl_->isMethod ? 1u : 0u) + static_cast<uint32_t>(decl_->params.size()) : 0;
            p.namedEnd = namedEnd_;
            p.usesMeta = usesMeta_;
            p.usesSnapshot = usesSnapshot_;
            p.heldBegin = 1;
            p.heldEnd = p.numCells;
            // Code that runs once, a statement without a loop, is not worth looking through.
            if (kind_ != Proto::Kind::TopLevel || hasLoop_)
                RegisterKinds(*this, p).apply();
            p.ready = true;
            p_ = nullptr;
        }

        // ---- what the registers hold ------------------------------------------------------------------------------------
        //
        // A pass over finished code. For each register it works out what any instruction of the code can put there, without
        // regard to the order, and an instruction whose operands can only be numbers becomes its `N` form, which does not ask.
        // Until something is written to it, a register holds what earlier calls left: never something counted, since a call
        // lets go of that when it returns. The first one can hold the value of the call before, which nobody used; the first
        // instruction that writes to it is never an `N` form, as its left operand would have to be in the register already.
        class RegisterKinds
        {
        public:
            RegisterKinds(Compiler &c, Proto &p) : c_(c), p_(p), cells_(p.numCells, None), pinned_(p.numCells, false) {}

            void apply()
            {
                // A variable declared with one type holds that, whatever is assigned to it: assignments are checked.
                for (const Var &v : c_.vars_)
                    if (v.sameAttrs && !v.placeholder)
                        pin(v.cell, ofType(v.firstMeta >> kMetaTypeShift));
                if (c_.kind_ == Proto::Kind::Function && c_.decl_)
                {
                    if (c_.decl_->isMethod)
                        pin(0, Any);
                    for (uint32_t k = 0; k < c_.decl_->params.size(); ++k)
                        join(c_.vars_[k].cell, ofType(c_.vars_[k].firstMeta >> kMetaTypeShift));
                }
                for (const Handler &h : p_.handlers)
                    if (h.errCell != kNoCell)
                        write(h.errCell, Any);
                // One time over the code finds nearly everything, and the next that there is no more. Code made to need more, a
                // long row of copies from the last to the first, is given up on: reading a program takes no more than
                // time in proportion to its length.
                constexpr int kEnough = 6;
                changed_ = true;
                for (int times = 0; changed_ && times < kEnough; ++times)
                {
                    changed_ = false;
                    for (size_t pc = 0; pc < p_.code.size(); ++pc)
                        follow(p_.code[pc], p_.nodes[pc]);
                }
                for (size_t k = 0; changed_ && k < cells_.size(); ++k)
                    if (!pinned_[k])
                        cells_[k] = Any;
                p_.heldBegin = p_.numCells;
                p_.heldEnd = 0;
                for (uint32_t k = 1; k < p_.numCells; ++k)
                    if (cells_[k] == Any)
                    {
                        p_.heldBegin = std::min(p_.heldBegin, k);
                        p_.heldEnd = k + 1;
                    }
                for (Instr &ins : p_.code)
                    settle(ins);
            }

        private:
            // Each includes those before it. Plain is what needs no counting: a number, a boolean, `empty`.
            enum Kind : uint8_t
            {
                None,
                Number,
                Plain,
                Any
            };

            Compiler &c_;
            Proto &p_;
            std::vector<Kind> cells_;
            std::vector<bool> pinned_;
            bool changed_ = false;

            static Kind ofType(uint32_t type)
            {
                switch (static_cast<TypeKind>(type >= kClassTypeBase ? static_cast<uint32_t>(TypeKind::Class) : type))
                {
                case TypeKind::Number:
                    return Number;
                case TypeKind::Boolean:
                case TypeKind::Empty:
                    return Plain;
                default:
                    return Any;
                }
            }

            static Kind ofValue(const Value &v) { return v.isNumber() ? Number : v.isBool() || v.isEmpty() ? Plain : Any; }

            bool isCell(int32_t offset) const { return offset >= 0 && offset < static_cast<int32_t>(p_.numCells) * kCellBytes; }

            Kind of(int32_t offset) const
            {
                if (isCell(offset))
                    return cells_[static_cast<size_t>(offset / kCellBytes)];
                const auto it = c_.globalKinds_.find(offset);
                return it == c_.globalKinds_.end() || it->second == TypeKind::Any ? Any : ofType(static_cast<uint32_t>(it->second));
            }

            void pin(uint32_t cell, Kind kind)
            {
                cells_[cell] = kind;
                pinned_[cell] = true;
            }

            void join(uint32_t cell, Kind kind)
            {
                if (!pinned_[cell] && kind > cells_[cell])
                {
                    cells_[cell] = kind;
                    changed_ = true;
                }
            }

            void write(int32_t offset, Kind kind)
            {
                if (offset != kNoCell && isCell(offset))
                    join(static_cast<uint32_t>(offset / kCellBytes), kind);
            }

            const Value &constant(int32_t offset) const { return p_.consts[static_cast<size_t>(offset / kConstBytes)]; }

            // What an instruction writes. One that is not named writes to no register.
            void follow(const Instr &ins, const void *node)
            {
                switch (static_cast<Op>(ins.op))
                {
                case Op::LoadK:
                    write(ins.a, ofValue(constant(ins.b)));
                    break;
                case Op::Move:
                case Op::Take:
                    write(ins.a, of(ins.b));
                    break;
                case Op::Sub: case Op::Mul: case Op::Div: case Op::Mod: case Op::Pow:
                case Op::AddK: case Op::SubK: case Op::MulK: case Op::DivK: case Op::ModK: case Op::PowK:
                case Op::KSub: case Op::KDiv: case Op::Neg:
                    write(ins.a, Number); // or it fails
                    break;
                case Op::Add:
                    if (of(ins.b) == Number || of(ins.c) == Number) // the other one is a number too, or it fails
                        write(ins.a, Number);
                    else if (of(ins.b) != None && of(ins.c) != None)
                        write(ins.a, Any);
                    break;
                case Op::LoadNil: case Op::LoadBool: case Op::PlaceholdL: case Op::Not: case Op::ToBool:
                case Op::Lt: case Op::Le: case Op::Gt: case Op::Ge: case Op::Eq: case Op::Ne: case Op::Matches: case Op::Isa:
                case Op::JAnd: case Op::JOr:
                    write(ins.a, Plain);
                    break;
                case Op::Store:
                    write(ins.a, ofType(static_cast<uint32_t>(ins.c)));
                    break;
                case Op::Decl:
                case Op::BindL:
                    write(ins.a, ofType(static_cast<uint32_t>(ins.c) >> kMetaTypeShift));
                    break;
                case Op::ChkDecl:
                    write(ins.b, ofType(ins.x));
                    break;
                case Op::ForPrep:
                    write(ins.a + 2 * kCellBytes, Number);
                    write(ins.b, Number);
                    break;
                case Op::ForNext:
                    write(ins.a, Number);
                    write(ins.b, Number);
                    break;
                case Op::EachPrep:
                    write(ins.a, Any);
                    write(ins.a + kCellBytes, Number);
                    if (ins.x & kEachParts)
                        write(ins.a + 3 * kCellBytes, Any);
                    break;
                case Op::Unpack:
                    for (int32_t k = 0; k < ins.c; ++k)
                        write(ins.a + k * kCellBytes, Any);
                    break;
                case Op::EachNext:
                case Op::EachLoop:
                    write(ins.a + 2 * kCellBytes, Any);
                    write(ins.b, ofType(ins.x));
                    break;
                case Op::Call:
                {
                    // Making an object moves the arguments up by one register to put it in front of them.
                    write(ins.a, Any);
                    const auto &call = (ins.x & kCallAwaited) ? *std::get_if<FunctionCall>(&static_cast<const AwaitExpr *>(node)->call->data)
                                                              : *static_cast<const FunctionCall *>(node);
                    const char first = call.functionName.empty() ? 'A' : call.functionName[0];
                    if (first >= 'A' && first <= 'Z')
                        write(ins.a + ins.b * kCellBytes, Any);
                    break;
                }
                case Op::GetG: case Op::GetGC: case Op::GetName: case Op::GetModule: case Op::Freeze: case Op::NewList: case Op::NewMap:
                case Op::Index: case Op::IndexK: case Op::Index2: case Op::Slice: case Op::ToStr: case Op::Concat: case Op::GetField: case Op::With:
                case Op::JoinPart: case Op::JoinEnd:
                case Op::CallW: case Op::CallM: case Op::CallS: case Op::Await:
                    write(ins.a, Any);
                    break;
                case Op::PlaceSet:
                    if (static_cast<RootKind>(ins.x & kRootMask) == RootKind::Local)
                        write(ins.c, Any);
                    else if (static_cast<RootKind>(ins.x & kRootMask) == RootKind::Name)
                    {
                        const NameRec &rec = p_.names[static_cast<size_t>(ins.c)];
                        for (uint32_t k = 0; k < rec.stepCount; ++k)
                            if (const NameStep &step = p_.steps[rec.firstStep + k]; step.kind == NameStep::Local || step.kind == NameStep::LocalSure)
                                write(step.a, Any);
                    }
                    break;
                default:
                    break;
                }
            }

            static Op numbers(Op op, Op from, Op to) { return static_cast<Op>(static_cast<int>(op) - static_cast<int>(from) + static_cast<int>(to)); }

            void settle(Instr &ins)
            {
                const Op op = static_cast<Op>(ins.op);
                Op known = op;
                if (op == Op::Call || op == Op::CallM || op == Op::CallW || op == Op::CallS)
                {
                    if (p_.firstAboveArguments(ins) >= p_.heldEnd)
                        ins.x &= static_cast<uint16_t>(~kCallLitter);
                }
                else if (op == Op::Move)
                {
                    if (of(ins.a) != Any && of(ins.b) != Any && of(ins.b) != None)
                        known = Op::MoveN;
                }
                else if (op >= Op::Add && op <= Op::Mod)
                {
                    if (of(ins.a) != Any && of(ins.b) == Number && of(ins.c) == Number)
                        known = numbers(op, Op::Add, Op::AddN);
                }
                else if (op >= Op::AddK && op <= Op::ModK)
                {
                    if (of(ins.a) != Any && of(ins.b) == Number)
                        known = numbers(op, Op::AddK, Op::AddNK);
                }
                else if (op == Op::KSub || op == Op::KDiv)
                {
                    if (of(ins.a) != Any && of(ins.b) == Number)
                        known = op == Op::KSub ? Op::KSubN : Op::KDivN;
                }
                else if ((op >= Op::JLt && op <= Op::JEq) || (op >= Op::JNotLt && op <= Op::JNotEq))
                {
                    if (of(ins.a) == Number && of(ins.b) == Number)
                        known = op <= Op::JEq ? numbers(op, Op::JLt, Op::JLtN) : numbers(op, Op::JNotLt, Op::JNotLtN);
                }
                else if ((op >= Op::JLtK && op <= Op::JEqK) || (op >= Op::JNotLtK && op <= Op::JNotEqK))
                {
                    if (of(ins.a) == Number && constant(ins.b).isNumber())
                        known = op <= Op::JEqK ? numbers(op, Op::JLtK, Op::JLtNK) : numbers(op, Op::JNotLtK, Op::JNotLtNK);
                }
                if (known != op)
                {
                    ins.op = static_cast<uint16_t>(known);
                    ins.code = c_.machineCode(known);
                }
            }
        };

        void resetPass(Proto &p)
        {
            p.code.clear();
            p.nodes.clear();
            p.consts.clear();
            p.gcells.clear();
            p.handlers.clear();
            p.names.clear();
            p.steps.clear();
            p.withLists.clear();
            p.fieldCaches.clear();
            p.methodCaches.clear();
            p.withCaches.clear();
            p.tickLocs.clear();
            p.provenArgs.clear();
            p.callRecs.clear();
            top_ = namedEnd_;
            maxCells_ = namedEnd_;
            curScope_ = 0;
            restart_ = false;
            usesMeta_ = false;
            usesSnapshot_ = false;
            undo_.clear();
            loops_.clear();
            topDefinite_.clear();
            numberConsts_.clear();
            pointerConsts_.clear();
            gIndex_.clear();
            globalKinds_.clear();
            hasLoop_ = false;
            for (Var &v : vars_)
            {
                v.definite = false;
                v.defStatic = false;
                v.hidden = false;
                if (v.needsMeta)
                    usesMeta_ = true;
            }
            for (Bridge &b : bridges_)
                b.definite = false;
            for (Scope &s : scopes_)
                s.withCell = kNoCell;
        }

        CUFF_ALWAYS_INLINE void guard(const SourceLocation &loc) const
        {
            if (stackPointer() < stackLimit_)
                stackExhausted(loc);
        }

        [[noreturn]] CUFF_COLD static void stackExhausted(const SourceLocation &loc)
        {
            throw StackOverflowError("native stack budget exhausted — calls and blocks are nested too deeply", loc);
        }

        // ---- the scan: which names each scope declares -------------------------------------------------------------

        static uint64_t scopeNameKey(uint32_t scope, uint32_t nameId)
        {
            return (static_cast<uint64_t>(scope) << 32) | nameId;
        }

        Var *findVar(uint32_t scope, uint32_t nameId)
        {
            auto it = varIndex_.find(scopeNameKey(scope, nameId));
            return it == varIndex_.end() ? nullptr : &vars_[it->second];
        }

        Bridge *findBridge(uint32_t nameId)
        {
            for (Bridge &b : bridges_)
                if (b.nameId == nameId)
                    return &b;
            return nullptr;
        }

        // A declaration of the name in the scope. `meta`: its type and whether it is constant; `placeholder`: an `or_else`
        // guards it, and declares it `empty` when it fails.
        void addSite(uint32_t scope, uint32_t nameId, uint32_t meta, bool placeholder, bool loopVar)
        {
            if (scope == 0 && kind_ == Proto::Kind::TopLevel)
            {
                const bool plain = !placeholder && !(meta & kMetaConst);
                TopSite &site = topSites_.emplace(nameId, TopSite{meta, plain}).first->second;
                site.same = site.same && plain && site.meta == meta;
                return;
            }
            Var *v = findVar(scope, nameId);
            if (!v)
            {
                varIndex_[scopeNameKey(scope, nameId)] = static_cast<uint32_t>(vars_.size());
                scopes_[scope].vars.push_back(static_cast<uint32_t>(vars_.size()));
                vars_.emplace_back();
                v = &vars_.back();
                v->nameId = nameId;
                v->scope = scope;
                v->firstMeta = meta;
            }
            else if (v->firstMeta != meta)
            {
                v->sameAttrs = false;
            }
            if (meta & kMetaConst)
            {
                v->anyConst = true;
                v->sameAttrs = false;
            }
            v->placeholder = v->placeholder || placeholder;
            v->loopVar = v->loopVar || loopVar;
        }

        uint32_t newScope(uint32_t parent, bool isWith, const void *node)
        {
            const uint32_t id = static_cast<uint32_t>(scopes_.size());
            scopes_.emplace_back();
            scopes_[id].parent = static_cast<int>(parent);
            scopes_[id].isWith = isWith;
            scopeOf_[node] = id;
            return id;
        }

        void scanBody(const std::vector<std::unique_ptr<Stmt>> &body, uint32_t scope)
        {
            for (const auto &s : body)
                scanStmt(*s, scope, false);
        }

        void scanStmt(const Stmt &stmt, uint32_t scope, bool guarded)
        {
            switch (stmt.kind)
            {
            case StmtKind::Declaration:
            case StmtKind::Unpack:
                guard(stmt.location());
                eachDeclaration(stmt, [&](const DeclarationStmt &d) { addSite(scope, d.nameId, makeMeta(typeCode(d.type), d.isConstant), guarded, false); });
                break;
            case StmtKind::LoopStmt:
            {
                const auto &l = stmt.apart<LoopStmt>();
                guard(l.loc);
                for (const DeclarationStmt &d : l.names)
                    addSite(scope, d.nameId, makeMeta(typeCode(d.type), false), false, false);
                if (l.hasVariable())
                    addSite(scope, l.repeatVarId, makeMeta(typeCode(l.varType), false), false, true);
                scanBody(l.body, scope);
                break;
            }
            case StmtKind::IfStmt:
            {
                const auto &i = *std::get_if<IfStmt>(&stmt.data);
                guard(i.loc);
                for (const auto &branch : i.branches)
                    scanBody(branch.body, scope);
                break;
            }
            case StmtKind::WithStmt:
            {
                const auto &w = *std::get_if<WithStmt>(&stmt.data);
                guard(w.loc);
                const uint32_t inner = newScope(scope, true, &w);
                scanBody(w.body, inner);
                break;
            }
            case StmtKind::OrElse:
            {
                const auto &oe = *std::get_if<OrElseStmt>(&stmt.data);
                guard(oe.loc);
                scanStmt(*oe.primaryStmt, scope, true);
                const uint32_t inner = newScope(scope, false, &oe);
                if (!oe.errorName.empty())
                    addSite(inner, oe.errorNameId, makeMeta(typeCode(oe.errorType), false), false, false);
                scanBody(oe.fallbackBody, inner);
                break;
            }
            case StmtKind::Global:
                if (kind_ == Proto::Kind::Function)
                    for (const auto &n : std::get_if<GlobalStmt>(&stmt.data)->names)
                        if (!findBridge(n.nameId))
                        {
                            bridges_.emplace_back();
                            bridges_.back().nameId = n.nameId;
                        }
                break;
            default:
                break;
            }
        }

        void scanFunction(const FunctionDecl &decl)
        {
            for (size_t i = 0; i < decl.params.size(); ++i)
                addSite(0, decl.paramIds[i], makeMeta(typeCode(decl.paramTypes[i]), false), false, false);
            scanBody(decl.body, 0);
            finishScan();
        }

        // Gives every named variable its register: `self`, the parameters in order, the other variables of the function,
        // then those of the blocks inside it, then one per `global` name (only its meta is used).
        void finishScan()
        {
            uint32_t next = decl_ && decl_->isMethod ? 1 : 0;
            for (uint32_t s = 0; s < scopes_.size(); ++s)
                for (uint32_t vi : scopes_[s].vars)
                    vars_[vi].cell = next++;
            for (Bridge &b : bridges_)
                b.cell = next++;
            namedEnd_ = next;
            for (Var &v : vars_)
                v.needsMeta = v.placeholder || (v.loopVar && v.anyConst);
        }

        // ---- emitting ----------------------------------------------------------------------------------------------

        uint32_t pc() const { return static_cast<uint32_t>(p_->code.size()); }

        uint32_t emit(Op op, uint16_t x = 0, int32_t a = 0, int32_t b = 0, int32_t c = 0, const void *node = nullptr)
        {
            p_->code.push_back(Instr{machineCode(op), static_cast<uint16_t>(op), x, a, b, c});
            p_->nodes.push_back(node);
            return pc() - 1;
        }

        uint32_t emitJump(Op op, uint16_t x = 0, int32_t a = 0, int32_t b = 0, const void *node = nullptr)
        {
            return emit(op, x, a, b, 0, node);
        }

        void patchTo(uint32_t at, uint32_t target)
        {
            p_->code[at].c = static_cast<int32_t>(target) - static_cast<int32_t>(at + 1);
        }

        void patchHere(const std::vector<uint32_t> &jumps)
        {
            for (uint32_t j : jumps)
                patchTo(j, pc());
        }

        uint32_t allocTemp()
        {
            const uint32_t cell = top_++;
            if (top_ > maxCells_)
                maxCells_ = top_;
            return cell;
        }

        void reserveTo(uint32_t top)
        {
            top_ = top;
            if (top_ > maxCells_)
                maxCells_ = top_;
        }

        int32_t numberConst(double d)
        {
            uint64_t bits;
            std::memcpy(&bits, &d, sizeof bits);
            auto it = numberConsts_.find(bits);
            if (it != numberConsts_.end())
                return it->second;
            const int32_t k = static_cast<int32_t>(p_->consts.size()) * kConstBytes;
            p_->consts.push_back(Value::makeNumber(d));
            numberConsts_.emplace(bits, k);
            return k;
        }

        int32_t valueConst(const void *key, Value v)
        {
            auto it = pointerConsts_.find(key);
            if (it != pointerConsts_.end())
                return it->second;
            const int32_t k = static_cast<int32_t>(p_->consts.size()) * kConstBytes;
            p_->consts.push_back(std::move(v));
            pointerConsts_.emplace(key, k);
            return k;
        }

        int32_t gcell(Reg *slot)
        {
            auto it = gIndex_.find(slot);
            if (it != gIndex_.end())
                return it->second;
            const int32_t g = static_cast<int32_t>(p_->gcells.size());
            p_->gcells.push_back(slot);
            gIndex_.emplace(slot, g);
            return g;
        }

        // ---- what is declared for certain ----------------------------------------------------------------------------

        void needMeta(Var &v)
        {
            usesMeta_ = true;
            if (!v.needsMeta)
            {
                v.needsMeta = true;
                restart_ = true; // its declarations were compiled without the meta this use reads
            }
        }

        void markDefinite(Var &v, uint32_t meta, bool attrsStatic)
        {
            undo_.push_back(Undo{Undo::OfVar, static_cast<uint32_t>(&v - vars_.data()), v.definite, v.defStatic, v.defMeta});
            v.definite = true;
            v.defStatic = attrsStatic;
            v.defMeta = meta;
        }

        void markBridgeDefinite(Bridge &b)
        {
            undo_.push_back(Undo{Undo::OfBridge, static_cast<uint32_t>(&b - bridges_.data()), b.definite, false, 0});
            b.definite = true;
        }

        void markGlobalDefinite(uint32_t nameId)
        {
            auto it = topDefinite_.find(nameId);
            undo_.push_back(Undo{Undo::OfGlobal, nameId, it != topDefinite_.end() && it->second, false, 0});
            topDefinite_[nameId] = true;
        }

        void restoreDefinite(size_t mark)
        {
            while (undo_.size() > mark)
            {
                const Undo &u = undo_.back();
                switch (u.kind)
                {
                case Undo::OfVar:
                    vars_[u.index].definite = u.definite;
                    vars_[u.index].defStatic = u.defStatic;
                    vars_[u.index].defMeta = u.defMeta;
                    break;
                case Undo::OfBridge:
                    bridges_[u.index].definite = u.definite;
                    break;
                case Undo::OfGlobal:
                    topDefinite_[u.index] = u.definite;
                    break;
                }
                undo_.pop_back();
            }
        }

        // ---- what a name stands for --------------------------------------------------------------------------------

        struct Resolved
        {
            enum Kind : uint8_t
            {
                Local,  // a register
                Global, // a variable of the top level (g)
                Lookup  // a NameRec the machine walks
            } kind = Lookup;
            Var *var = nullptr;
            int32_t g = 0;
            bool checked = false;    // Global: it may not be declared yet
            bool attrsKnown = false; // what it was declared as is known here: `meta`
            uint32_t meta = 0;
            uint32_t rec = 0;
        };

        uint32_t makeRec(uint32_t nameId, const std::string &name, const std::vector<NameStep> &steps)
        {
            NameRec rec;
            rec.nameId = nameId;
            rec.name = &name;
            rec.firstStep = static_cast<uint32_t>(p_->steps.size());
            rec.stepCount = static_cast<uint32_t>(steps.size());
            p_->steps.insert(p_->steps.end(), steps.begin(), steps.end());
            p_->names.push_back(rec);
            return static_cast<uint32_t>(p_->names.size()) - 1;
        }

        int32_t newWithCache()
        {
            p_->withCaches.emplace_back();
            return static_cast<int32_t>(p_->withCaches.size()) - 1;
        }

        // A variable of the top level as this unit may treat it: declared for certain if it is declared right now
        // (a variable is never undeclared), and with known attributes if nothing this unit runs can declare it again.
        Resolved globalHere(Reg *slot, uint32_t nameId, bool bridged)
        {
            Resolved r;
            r.kind = Resolved::Global;
            r.g = gcell(slot);
            const bool declared = (slot->meta() & kMetaDeclared) != 0;
            auto it = topDefinite_.find(nameId);
            const bool definiteHere = !bridged && it != topDefinite_.end() && it->second;
            r.checked = !declared && !definiteHere;
            const auto site = topSites_.find(nameId);
            if (bridged || site == topSites_.end())
            {
                r.attrsKnown = declared;
                r.meta = slot->meta();
            }
            else
            {
                r.attrsKnown = definiteHere && site->second.same;
                r.meta = site->second.meta;
            }
            if (bridged)
            {
                // A function outlives the statement that first called it, so it is compiled again if this changes.
                slot->meta() |= kMetaWatched;
                usesSnapshot_ = true;
            }
            return r;
        }

        // `variablesOnly` leaves out what is not a variable of the running code: the members of `with` objects, and
        // (for a top-level statement) the program's variables, which the machine can find by name.
        Resolved resolve(uint32_t nameId, const std::string &name, bool forceLookup = false, bool variablesOnly = false)
        {
#ifdef CUFF_DYNAMIC_NAMES
            forceLookup = true;
#endif
            std::vector<NameStep> steps;
            auto finish = [&]() -> Resolved
            {
                Resolved r;
                r.kind = Resolved::Lookup;
                r.rec = makeRec(nameId, name, steps);
                return r;
            };

            for (uint32_t s = curScope_;; s = static_cast<uint32_t>(scopes_[s].parent))
            {
                Var *v = findVar(s, nameId);
                if (v && !v->hidden)
                {
                    if (v->definite)
                    {
                        if (steps.empty() && !forceLookup && v->defStatic)
                        {
                            Resolved r;
                            r.kind = Resolved::Local;
                            r.var = v;
                            r.attrsKnown = true;
                            r.meta = v->defMeta;
                            return r;
                        }
                        if (steps.empty() && !forceLookup)
                        {
                            Resolved r;
                            r.kind = Resolved::Local;
                            r.var = v;
                            return r;
                        }
                        needMeta(*v);
                        steps.push_back(NameStep{NameStep::LocalSure, off(v->cell), 0});
                        return finish();
                    }
                    needMeta(*v);
                    steps.push_back(NameStep{NameStep::Local, off(v->cell), 0});
                }
                if (s != 0)
                {
                    if (scopes_[s].isWith && !variablesOnly)
                        steps.push_back(NameStep{NameStep::With, off(static_cast<uint32_t>(scopes_[s].withCell)), newWithCache()});
                    continue;
                }

                if (kind_ == Proto::Kind::TopLevel)
                {
                    if (variablesOnly)
                        return finish();
                    Reg *slot = table_->slotFor(nameId);
                    Resolved g = globalHere(slot, nameId, false);
                    if (steps.empty() && !forceLookup)
                        return g;
                    steps.push_back(NameStep{NameStep::Global, 0, g.g});
                    return finish();
                }
                if (Bridge *b = findBridge(nameId))
                {
                    Reg *slot = table_->slotFor(nameId);
                    if (b->definite)
                    {
                        if (steps.empty() && !forceLookup)
                            return globalHere(slot, nameId, true);
                        steps.push_back(NameStep{NameStep::BridgeSure, 0, gcell(slot)});
                    }
                    else
                    {
                        usesMeta_ = true;
                        steps.push_back(NameStep{NameStep::Bridge, off(b->cell), gcell(slot)});
                    }
                }
                return finish();
            }
        }

        // The `with` objects around the code being compiled, innermost first: where a call by a plain name looks for
        // a method before it looks for a function.
        bool withObjects(std::vector<int32_t> &cells) const
        {
            for (uint32_t s = curScope_; s != 0; s = static_cast<uint32_t>(scopes_[s].parent))
                if (scopes_[s].isWith)
                    cells.push_back(off(static_cast<uint32_t>(scopes_[s].withCell)));
            return !cells.empty();
        }

        int32_t innermostWith() const
        {
            for (uint32_t s = curScope_; s != 0; s = static_cast<uint32_t>(scopes_[s].parent))
                if (scopes_[s].isWith)
                    return off(static_cast<uint32_t>(scopes_[s].withCell));
            return off(0);
        }

        // ---- what type an expression gives -------------------------------------------------------------------------

        static TypeKind kindOfMeta(uint32_t meta)
        {
            const uint32_t type = meta >> kMetaTypeShift;
            return type >= kClassTypeBase ? TypeKind::Class : static_cast<TypeKind>(type);
        }

        // The type of a variable's value, where the text guarantees it: the variable is declared for certain, as one
        // type, and never by a declaration that `or_else` may have recovered (which leaves `empty` in it).
        TypeKind kindOfName(uint32_t nameId) const
        {
            Compiler *self = const_cast<Compiler *>(this);
            for (uint32_t s = curScope_;; s = static_cast<uint32_t>(scopes_[s].parent))
            {
                const Var *v = self->findVar(s, nameId);
                if (v && !v->hidden)
                    return v->definite && v->defStatic && !v->placeholder ? kindOfMeta(v->defMeta) : TypeKind::Any;
                if (s != 0)
                {
                    if (scopes_[s].isWith)
                        return TypeKind::Any;
                    continue;
                }
                if (kind_ != Proto::Kind::TopLevel)
                    return TypeKind::Any;
                if (const auto site = topSites_.find(nameId); site != topSites_.end())
                {
                    const auto definite = topDefinite_.find(nameId);
                    return definite != topDefinite_.end() && definite->second && site->second.same ? kindOfMeta(site->second.meta) : TypeKind::Any;
                }
                const Reg *slot = table_->find(nameId);
                if (!slot || !(slot->meta() & kMetaDeclared) || (slot->meta() & kMetaLoose))
                    return TypeKind::Any;
                return kindOfMeta(slot->meta());
            }
        }

        // Any: not known. Otherwise the expression gives a value of that type or raises an error.
        TypeKind staticKind(const Expr &e, int depth = 0) const
        {
            switch (e.kind)
            {
            case ExprKind::Number:
                return TypeKind::Number;
            case ExprKind::String:
            case ExprKind::FString:
                return TypeKind::Str;
            case ExprKind::Bool:
            case ExprKind::Isa:
                return TypeKind::Boolean;
            case ExprKind::Pattern:
                return TypeKind::Pattern;
            case ExprKind::List:
                return TypeKind::List;
            case ExprKind::Map:
                return TypeKind::Map;
            case ExprKind::Identifier:
                return kindOfName(std::get_if<IdentifierExpr>(&e.data)->nameId);
            case ExprKind::Member:
            {
                const auto &ma = *std::get_if<MemberAccess>(&e.data);
                return moduleOf(ma) ? kindOfSettled(settledModuleVariable(ma)) : TypeKind::Any;
            }
            case ExprKind::UnaryOp:
                return std::get_if<UnaryOp>(&e.data)->op == UnOp::Not ? TypeKind::Boolean : TypeKind::Number;
            case ExprKind::BinaryOp:
            {
                const auto &b = *std::get_if<BinaryOp>(&e.data);
                switch (b.op)
                {
                case BinOp::Sub:
                case BinOp::Mul:
                case BinOp::Div:
                case BinOp::Mod:
                case BinOp::Pow:
                    return TypeKind::Number;
                case BinOp::Add:
                {
                    // `+` takes two numbers, two strings or two lists, so one operand of a known type settles it.
                    const TypeKind r = staticKind(*b.right, depth + 1);
                    if (r == TypeKind::Number || r == TypeKind::Str || r == TypeKind::List)
                        return r;
                    if (depth >= 8)
                        return TypeKind::Any;
                    const TypeKind l = staticKind(*b.left, depth + 1);
                    return l == TypeKind::Number || l == TypeKind::Str || l == TypeKind::List ? l : TypeKind::Any;
                }
                default:
                    return TypeKind::Boolean;
                }
            }
            default:
                return TypeKind::Any;
            }
        }

        bool valueFits(const Expr &value, uint32_t meta) const
        {
            const TypeKind declared = kindOfMeta(meta);
            if (declared == TypeKind::Any)
                return true;
            if (declared == TypeKind::Class || declared == TypeKind::Object || declared == TypeKind::Empty ||
                declared == TypeKind::Match)
                return false;
            return staticKind(value) == declared;
        }

        // ---- expressions -------------------------------------------------------------------------------------------

        static SourceLocation locOf(const Expr &e)
        {
            return e.location();
        }

        // The register a result goes to: the one asked for, the operand's own if it is a temporary, or a new one.
        uint32_t resultCell(int32_t dst, const Operand *reuse = nullptr)
        {
            if (dst != kNoCell)
                return static_cast<uint32_t>(dst);
            if (reuse && reuse->temp)
                return reuse->cell;
            return allocTemp();
        }

        Operand done(uint32_t cell, int32_t dst, uint32_t mark)
        {
            if (dst != kNoCell)
            {
                top_ = mark;
                return Operand{cell, false};
            }
            top_ = cell + 1;
            return Operand{cell, true};
        }

        // Compiles `e`. With a destination, the value is written there by the last instruction and by no other, so a
        // variable that is the destination still has its old value while the expression is worked out and if it fails.
        // Without one, the result is a variable's own register or a temporary at the top of the frame.
        //
        // A chain that leans to the left (a + b + c, x[1][2], a.b.c) is as tall as it is long, so it is compiled
        // from its first operand outwards in a loop, not by recursion.
        Operand gen(const Expr &e, int32_t dst)
        {
            const Expr *first = leftOperand(e);
            if (!first)
                return genLeaf(e, dst);
            guard(locOf(e));
            const uint32_t mark = top_;
            Operand acc;
            if (!leftOperand(*first))
                return genFromConstant(e, *first, dst, mark, acc) ? acc : genStep(e, gen(*first, kNoCell), dst, mark);
            std::vector<const Expr *> chain;
            const Expr *node = &e;
            while (const Expr *next = leftOperand(*node))
            {
                chain.push_back(node);
                node = next;
            }
            size_t k = chain.size();
            if (genFromConstant(*chain.back(), *node, kNoCell, mark, acc)) // a chain has more than one step
                --k;
            else
                acc = gen(*node, kNoCell);
            while (k-- > 0)
                acc = genStep(*chain[k], acc, k == 0 ? dst : kNoCell, mark);
            return acc;
        }

        // `1 - x` and the like, an operator with a number on its left: the number needs no register.
        bool genFromConstant(const Expr &e, const Expr &first, int32_t dst, uint32_t mark, Operand &out)
        {
            double k = 0, other = 0;
            if (e.kind != ExprKind::BinaryOp || !numberLiteral(first, k))
                return false;
            const auto &b = *std::get_if<BinaryOp>(&e.data);
            Op op;
            switch (b.op)
            {
            case BinOp::Add: op = Op::AddK; break;
            case BinOp::Mul: op = Op::MulK; break;
            case BinOp::Sub: op = Op::KSub; break;
            case BinOp::Div: op = Op::KDiv; break;
            default: return false;
            }
            if (numberLiteral(*b.right, other))
                return false;
            const Operand right = gen(*b.right, kNoCell);
            const uint32_t r = resultCell(dst, &right);
            emit(op, kConstantLeft, off(r), off(right.cell), numberConst(k), &b);
            out = done(r, dst, mark);
            return true;
        }

        // Whether working out `e` may run code of the program: a call of any kind, or a value shown in an f-string, which
        // can be an object with a `to_str`. Looks at a few nodes, and says yes for what is larger.
        static bool mayRunCode(const Expr &e, int &budget)
        {
            if (--budget < 0)
                return true;
            auto any = [&budget](const std::vector<std::unique_ptr<Expr>> &items)
            {
                for (const auto &item : items)
                    if (mayRunCode(*item, budget))
                        return true;
                return false;
            };
            switch (e.kind)
            {
            case ExprKind::Number:
            case ExprKind::String:
            case ExprKind::Bool:
            case ExprKind::Empty:
            case ExprKind::Pattern:
            case ExprKind::Identifier:
            case ExprKind::Self:
            case ExprKind::Again:
                return false;
            case ExprKind::UnaryOp:
                return mayRunCode(*std::get_if<UnaryOp>(&e.data)->operand, budget);
            case ExprKind::BinaryOp:
            {
                const auto &b = *std::get_if<BinaryOp>(&e.data);
                return mayRunCode(*b.left, budget) || mayRunCode(*b.right, budget);
            }
            case ExprKind::IndexAccess:
            {
                const auto &idx = *std::get_if<IndexAccess>(&e.data);
                return mayRunCode(*idx.target, budget) || mayRunCode(*idx.index, budget);
            }
            case ExprKind::SliceAccess:
            {
                const auto &sl = *std::get_if<SliceAccess>(&e.data);
                return mayRunCode(*sl.target, budget) || mayRunCode(*sl.start, budget) || mayRunCode(*sl.end, budget);
            }
            case ExprKind::Member:
            {
                const auto &ma = *std::get_if<MemberAccess>(&e.data);
                return ma.target && mayRunCode(*ma.target, budget);
            }
            case ExprKind::List:
                return any(std::get_if<ListLiteral>(&e.data)->elements);
            default:
                return true;
            }
        }

        // `first` is used after `later` has been worked out. A register cannot change meanwhile, since no expression
        // assigns to a variable, but a variable of the top level can, if `later` runs a function that assigns to it:
        // its value is then copied before.
        Operand settle(Operand first, const Expr &later)
        {
            int budget = 16;
            if (first.cell < kGlobalCells || !mayRunCode(later, budget))
                return first;
            const uint32_t t = allocTemp();
            emit(Op::Move, 0, off(t), off(first.cell));
            return Operand{t, true};
        }

        // The constant a literal stands for.
        bool literalConst(const Expr &e, int32_t &k)
        {
            static constexpr char keys[3] = {}; // of `empty`, `false` and `true` among the constants
            double number = 0;
            if (numberLiteral(e, number))
                k = numberConst(number);
            else if (e.kind == ExprKind::String)
            {
                const auto &s = *std::get_if<StringLiteral>(&e.data);
                k = valueConst(s.shared.get(), Value::makeStr(s.shared));
            }
            else if (e.kind == ExprKind::Bool)
            {
                const bool b = std::get_if<BoolLiteral>(&e.data)->value;
                k = valueConst(b ? &keys[2] : &keys[1], Value::makeBool(b));
            }
            else if (e.kind == ExprKind::Empty)
                k = valueConst(&keys[0], Value());
            else
                return false;
            return true;
        }

        static bool numberLiteral(const Expr &e, double &out)
        {
            if (e.kind == ExprKind::Number)
            {
                out = std::get_if<NumberLiteral>(&e.data)->value;
                return true;
            }
            if (e.kind == ExprKind::UnaryOp)
            {
                const auto &u = *std::get_if<UnaryOp>(&e.data);
                if (u.op == UnOp::Negate && u.operand->kind == ExprKind::Number)
                {
                    out = -std::get_if<NumberLiteral>(&u.operand->data)->value;
                    return true;
                }
            }
            return false;
        }

        // One node of a chain, with its first operand already in `left`.
        Operand genStep(const Expr &e, Operand left, int32_t dst, uint32_t mark)
        {
            switch (e.kind)
            {
            case ExprKind::BinaryOp:
            {
                const auto &b = *std::get_if<BinaryOp>(&e.data);
                if (b.op == BinOp::And || b.op == BinOp::Or)
                {
                    const uint32_t r = resultCell(dst, &left);
                    const uint32_t jump = emitJump(b.op == BinOp::And ? Op::JAnd : Op::JOr, 0, off(r), off(left.cell));
                    const uint32_t inner = top_;
                    const Operand right = gen(*b.right, kNoCell);
                    emit(Op::ToBool, 0, off(r), off(right.cell));
                    top_ = inner;
                    patchTo(jump, pc());
                    return done(r, dst, mark);
                }
                double k = 0;
                if (arithmeticOp(b.op) && numberLiteral(*b.right, k) && plainConstant(b.op, k))
                {
                    const uint32_t r = resultCell(dst, &left);
                    emit(static_cast<Op>(static_cast<int>(Op::AddK) + (static_cast<int>(b.op) - static_cast<int>(BinOp::Add))), 0, off(r),
                         off(left.cell), numberConst(k), &b);
                    return done(r, dst, mark);
                }
                left = settle(left, *b.right);
                const Operand right = gen(*b.right, kNoCell);
                const uint32_t r = resultCell(dst, left.temp ? &left : &right);
                const bool takes = b.op == BinOp::Add && left.temp && left.cell != r;
                emit(binaryOpcode(b.op), takes ? kMoveSource : 0, off(r), off(left.cell), off(right.cell), &b);
                return done(r, dst, mark);
            }
            case ExprKind::IndexAccess:
            {
                const auto &idx = *std::get_if<IndexAccess>(&e.data);
                int32_t k = 0;
                const auto *again = std::get_if<AgainExpr>(&idx.index->data);
                if (literalConst(again ? *again->of : *idx.index, k))
                {
                    const uint32_t r = resultCell(dst, &left);
                    emit(Op::IndexK, 0, off(r), off(left.cell), k, &idx);
                    return done(r, dst, mark);
                }
                left = settle(left, *idx.index);
                const uint32_t before = pc();
                const Operand index = gen(*idx.index, kNoCell);
                const uint32_t r = resultCell(dst, left.temp ? &left : &index);
                // rows[i][j], where the second index is a variable: both steps in one instruction, so that the row is not
                // copied into a register for a moment.
                if (left.temp && pc() == before && before != 0 && index.cell < kSecondIndexCells)
                    if (Instr &row = p_->code.back(); row.op == static_cast<uint16_t>(Op::Index) && row.a == off(left.cell))
                    {
                        row = Instr{machineCode(Op::Index2), static_cast<uint16_t>(Op::Index2), static_cast<uint16_t>(index.cell), off(r), row.b, row.c};
                        p_->nodes.back() = &idx;
                        return done(r, dst, mark);
                    }
                emit(Op::Index, 0, off(r), off(left.cell), off(index.cell), &idx);
                return done(r, dst, mark);
            }
            case ExprKind::SliceAccess:
            {
                const auto &sl = *std::get_if<SliceAccess>(&e.data);
                left = settle(settle(left, *sl.start), *sl.end);
                const uint32_t base = top_;
                reserveTo(base + 2);
                top_ = base + 1;
                gen(*sl.start, static_cast<int32_t>(base));
                top_ = base + 2;
                gen(*sl.end, static_cast<int32_t>(base + 1));
                const uint32_t r = dst != kNoCell ? static_cast<uint32_t>(dst) : (left.temp ? left.cell : base);
                emit(Op::Slice, 0, off(r), off(left.cell), off(base), &sl);
                return done(r, dst, mark);
            }
            case ExprKind::Member:
            {
                const auto &ma = *std::get_if<MemberAccess>(&e.data);
                const uint32_t r = resultCell(dst, &left);
                emit(Op::GetField, 0, off(r), off(left.cell), newFieldCache(), &ma);
                return done(r, dst, mark);
            }
            case ExprKind::MethodCall:
            {
                const auto &mc = *std::get_if<MethodCall>(&e.data);
                uint32_t base;
                if (left.temp)
                    base = left.cell;
                else
                {
                    base = allocTemp();
                    emit(Op::Move, 0, off(base), off(left.cell));
                }
                return genMethodCall(mc, base, dst, mark, nullptr);
            }
            default:
            {
                const auto &isa = *std::get_if<IsaExpr>(&e.data);
                const uint32_t r = resultCell(dst, &left);
                emit(Op::Isa, 0, off(r), off(left.cell), 0, &isa);
                return done(r, dst, mark);
            }
            }
        }

        // A variable of a top level that is declared for certain, and whose value is of this type there.
        Operand genGlobal(int32_t g, TypeKind kind, int32_t dst, uint32_t mark, const IdentifierExpr *node)
        {
            if (inReach(p_->gcells[static_cast<size_t>(g)]))
            {
                const uint32_t cell = globalCell(g, kind);
                if (dst == kNoCell)
                    return Operand{cell, false};
                if (static_cast<uint32_t>(dst) != cell)
                    emit(Op::Move, 0, off(static_cast<uint32_t>(dst)), off(cell));
                return Operand{static_cast<uint32_t>(dst), false};
            }
            const uint32_t out = resultCell(dst);
            emit(Op::GetG, 0, off(out), g, 0, node);
            return done(out, dst, mark);
        }

        // `module.name`, where what it stands for is settled: null otherwise. Once a module has run to its end, its top level declares
        // nothing more and its variables stay what they were declared as, and one path alone cannot give the name to a second module.
        Reg *settledModuleVariable(const MemberAccess &ma) const
        {
#ifndef CUFF_DYNAMIC_NAMES
            const IdentifierExpr &name = *moduleOf(ma);
            if (kind_ == Proto::Kind::Thunk || pureFunction() || name.inWith)
                return nullptr;
            const VarTable::Module *from = table_->module(name.nameId);
            if (!from || from->several || !from->vars || !from->vars->complete)
                return nullptr;
            Reg *slot = from->vars->find(ma.nameId);
            return slot && (slot->meta() & kMetaDeclared) ? slot : nullptr;
#else
            return static_cast<void>(ma), nullptr;
#endif
        }

        static TypeKind kindOfSettled(const Reg *slot)
        {
            return !slot || (slot->meta() & kMetaLoose) ? TypeKind::Any : kindOfMeta(slot->meta());
        }

        CUFF_COLD Operand genModuleVariable(const MemberAccess &ma, int32_t dst, uint32_t mark)
        {
            if (Reg *slot = settledModuleVariable(ma))
            {
                usesSnapshot_ = true; // a later text of the program can have another `use` of the name
                return genGlobal(gcell(slot), kindOfSettled(slot), dst, mark, nullptr);
            }
            // In a `with` block a member of the object comes first, as it does for every name.
            const IdentifierExpr &name = *moduleOf(ma);
            std::vector<NameStep> steps;
            for (uint32_t s = curScope_; name.inWith && s != 0; s = static_cast<uint32_t>(scopes_[s].parent))
                if (scopes_[s].isWith)
                    steps.push_back(NameStep{NameStep::With, off(static_cast<uint32_t>(scopes_[s].withCell)), newWithCache()});
            const uint32_t out = resultCell(dst);
            emit(Op::GetModule, 0, off(out), static_cast<int32_t>(makeRec(name.nameId, name.name, steps)), 0, &ma);
            return done(out, dst, mark);
        }

        static bool arithmeticOp(BinOp op) { return op <= BinOp::Pow; }

        // Whether `x op k` is an instruction with a constant. The one for `%` is for a divisor that is a whole number.
        static bool plainConstant(BinOp op, double k) { return op != BinOp::Mod || (k != 0 && arith::isExactWhole(k)); }

        static Op binaryOpcode(BinOp op)
        {
            switch (op)
            {
            case BinOp::Add: return Op::Add;
            case BinOp::Sub: return Op::Sub;
            case BinOp::Mul: return Op::Mul;
            case BinOp::Div: return Op::Div;
            case BinOp::Mod: return Op::Mod;
            case BinOp::Pow: return Op::Pow;
            case BinOp::Is: return Op::Eq;
            case BinOp::IsNot: return Op::Ne;
            case BinOp::Matches: return Op::Matches;
            case BinOp::Greater: return Op::Gt;
            case BinOp::Less: return Op::Lt;
            case BinOp::GreaterEq: return Op::Ge;
            case BinOp::LessEq: return Op::Le;
            case BinOp::And:
            case BinOp::Or:
                break;
            }
            return Op::Add;
        }

        int32_t newFieldCache()
        {
            p_->fieldCaches.emplace_back();
            return static_cast<int32_t>(p_->fieldCaches.size()) - 1;
        }

        int32_t newMethodCache()
        {
            p_->methodCaches.emplace_back();
            return static_cast<int32_t>(p_->methodCaches.size()) - 1;
        }

        // Arguments go into consecutive registers from `first`; each is written by its own last instruction.
        void genArgs(const std::vector<std::unique_ptr<Expr>> &args, uint32_t first)
        {
            reserveTo(first + static_cast<uint32_t>(args.size()));
            for (size_t i = 0; i < args.size(); ++i)
            {
                top_ = first + static_cast<uint32_t>(i) + 1;
                gen(*args[i], static_cast<int32_t>(first + i));
            }
            top_ = first + static_cast<uint32_t>(args.size());
        }

        Operand callResult(uint32_t base, int32_t dst, uint32_t mark)
        {
            if (dst != kNoCell)
            {
                emit(Op::Take, 0, off(static_cast<uint32_t>(dst)), off(base));
                top_ = mark;
                return Operand{static_cast<uint32_t>(dst), false};
            }
            top_ = base + 1;
            return Operand{base, true};
        }

        // receiver.name(args), with the receiver already in `base`. `awaited` is the `await` the call stands under.
        Operand genMethodCall(const MethodCall &mc, uint32_t base, int32_t dst, uint32_t mark, const AwaitExpr *awaited)
        {
            if (awaited)
                emit(Op::AwaitM, 0, off(base), 0, 0, awaited);
            genArgs(mc.args, base + 1);
            const int32_t cache = newMethodCache();
            p_->methodCaches.back().proven = provenTypes(mc.args);
            emit(Op::CallM, awaited ? kCallAwaited | kCallLitter : kCallLitter, off(base), static_cast<int32_t>(mc.args.size()), cache,
                 awaited ? static_cast<const void *>(awaited) : static_cast<const void *>(&mc));
            return callResult(base, dst, mark);
        }

        Operand genCall(const FunctionCall &fc, int32_t dst, const AwaitExpr *awaited)
        {
            const uint32_t mark = top_;
            const void *node = awaited ? static_cast<const void *>(awaited) : static_cast<const void *>(&fc);
            const uint16_t x = awaited ? kCallAwaited | kCallLitter : kCallLitter;
            std::vector<int32_t> holders;
            if (withObjects(holders))
            {
                p_->withLists.push_back(std::move(holders));
                const int32_t list = static_cast<int32_t>(p_->withLists.size()) - 1;
                if (awaited)
                    emit(Op::AwaitF, 1, 0, 0, list, awaited);
                const uint32_t base = allocTemp(); // the receiver, if the name turns out to be a method of a `with` object
                genArgs(fc.args, base + 1);
                noteCallName(emit(Op::CallW, x, off(base), static_cast<int32_t>(fc.args.size()), list, node), fc);
                return callResult(base, dst, mark);
            }
            if (awaited)
                emit(Op::AwaitF, 0, 0, 0, 0, awaited);
            const uint32_t base = top_;
            reserveTo(base + 1);
            genArgs(fc.args, base);
            if (fc.args.empty())
                top_ = base + 1;
            if (const uint32_t proven = provenTypes(fc.args))
                p_->provenArgs.emplace_back(pc(), proven);
            noteCallName(emit(Op::Call, x, off(base), static_cast<int32_t>(fc.args.size()), static_cast<int32_t>(fc.functionNameId), node), fc);
            return callResult(base, dst, mark);
        }

        uint32_t provenTypes(const std::vector<std::unique_ptr<Expr>> &args) const
        {
            uint32_t types = 0;
            for (size_t k = 0; k < args.size() && k < kProvenArgs; ++k)
                types |= static_cast<uint32_t>(staticKind(*args[k])) << (4 * k);
            return types;
        }

        // A call to a name that is no function says "x is a number, not a function" when a variable has the name.
        // Only a call whose name some scope around it declares needs a way to look that variable up.
        void noteCallName(uint32_t at, const FunctionCall &fc)
        {
            bool possible = kind_ == Proto::Kind::Function && findBridge(fc.functionNameId);
            for (uint32_t s = curScope_; !possible; s = static_cast<uint32_t>(scopes_[s].parent))
            {
                possible = findVar(s, fc.functionNameId) != nullptr;
                if (s == 0)
                    break;
            }
            if (possible)
                p_->callRecs[at] = resolve(fc.functionNameId, fc.functionName, true, true).rec;
        }

        Operand genSuperCall(const SuperCall &sc, int32_t dst, const AwaitExpr *awaited)
        {
            const uint32_t mark = top_;
            if (awaited)
                emit(Op::AwaitS, 0, 0, 0, 0, awaited);
            const uint32_t base = allocTemp();
            emit(Op::Move, 0, off(base), off(0));
            genArgs(sc.args, base + 1);
            emit(Op::CallS, awaited ? kCallAwaited | kCallLitter : kCallLitter, off(base), static_cast<int32_t>(sc.args.size()), 0,
                 awaited ? static_cast<const void *>(awaited) : static_cast<const void *>(&sc));
            return callResult(base, dst, mark);
        }

        Operand genAwait(const AwaitExpr &aw, int32_t dst)
        {
            const Expr &call = *aw.call;
            switch (call.kind)
            {
            case ExprKind::MethodCall:
            {
                const auto &mc = *std::get_if<MethodCall>(&call.data);
                const uint32_t mark = top_;
                const uint32_t base = allocTemp();
                if (!mc.target)
                    emit(Op::Move, 0, off(base), innermostWith());
                else
                    gen(*mc.target, static_cast<int32_t>(base));
                top_ = base + 1;
                return genMethodCall(mc, base, dst, mark, &aw);
            }
            case ExprKind::SuperCall:
                return genSuperCall(*std::get_if<SuperCall>(&call.data), dst, &aw);
            case ExprKind::FunctionCall:
                return genCall(*std::get_if<FunctionCall>(&call.data), dst, &aw);
            default:
            {
                // Not a call: the value is a task, and the task's result takes its place.
                guard(aw.loc);
                const uint32_t mark = top_;
                const uint32_t base = allocTemp();
                gen(call, static_cast<int32_t>(base));
                top_ = base + 1;
                emit(Op::Await, 0, off(base), 0, 0, &aw);
                return callResult(base, dst, mark);
            }
            }
        }

        Operand genLeaf(const Expr &e, int32_t dst)
        {
            guard(locOf(e));
            const uint32_t mark = top_;
            switch (e.kind)
            {
            case ExprKind::Number:
            {
                const uint32_t r = resultCell(dst);
                emit(Op::LoadK, 0, off(r), numberConst(std::get_if<NumberLiteral>(&e.data)->value));
                return done(r, dst, mark);
            }
            case ExprKind::String:
            {
                const auto &s = *std::get_if<StringLiteral>(&e.data);
                const uint32_t r = resultCell(dst);
                emit(Op::LoadK, 0, off(r), valueConst(s.shared.get(), Value::makeStr(s.shared)));
                return done(r, dst, mark);
            }
            case ExprKind::Bool:
            {
                const uint32_t r = resultCell(dst);
                emit(Op::LoadBool, std::get_if<BoolLiteral>(&e.data)->value ? 1 : 0, off(r));
                return done(r, dst, mark);
            }
            case ExprKind::Empty:
            {
                const uint32_t r = resultCell(dst);
                emit(Op::LoadNil, 0, off(r));
                return done(r, dst, mark);
            }
            case ExprKind::Pattern:
            {
                const auto &pat = *std::get_if<PatternLiteral>(&e.data);
                const uint32_t r = resultCell(dst);
                emit(Op::LoadK, 0, off(r), valueConst(pat.value.get(), Value::makePattern(pat.value)));
                return done(r, dst, mark);
            }
            case ExprKind::Identifier:
            {
                const auto &id = *std::get_if<IdentifierExpr>(&e.data);
                const Resolved r = resolve(id.nameId, id.name);
                if (r.kind == Resolved::Local)
                {
                    if (dst == kNoCell)
                        return Operand{r.var->cell, false};
                    if (static_cast<uint32_t>(dst) != r.var->cell)
                        emit(Op::Move, 0, off(static_cast<uint32_t>(dst)), off(r.var->cell));
                    return Operand{static_cast<uint32_t>(dst), false};
                }
                if (r.kind == Resolved::Global && !r.checked)
                    return genGlobal(r.g, frame_ ? kindOfName(id.nameId) : TypeKind::Any, dst, mark, &id);
                const uint32_t out = resultCell(dst);
                if (r.kind == Resolved::Global)
                    emit(Op::GetGC, 0, off(out), r.g, 0, &id);
                else
                    emit(Op::GetName, 0, off(out), static_cast<int32_t>(r.rec), 0, &id);
                return done(out, dst, mark);
            }
            case ExprKind::Self:
                if (dst == kNoCell)
                    return Operand{0, false};
                emit(Op::Move, 0, off(static_cast<uint32_t>(dst)), off(0));
                return Operand{static_cast<uint32_t>(dst), false};
            case ExprKind::List:
                return genList(*std::get_if<ListLiteral>(&e.data), dst, mark);
            case ExprKind::Map:
                return genMap(*std::get_if<MapLiteral>(&e.data), dst, mark);
            case ExprKind::FString:
                return genFString(*std::get_if<FStringExpr>(&e.data), dst, mark);
            case ExprKind::UnaryOp:
            {
                const auto &u = *std::get_if<UnaryOp>(&e.data);
                double k = 0;
                if (numberLiteral(e, k))
                {
                    const uint32_t r = resultCell(dst);
                    emit(Op::LoadK, 0, off(r), numberConst(k));
                    return done(r, dst, mark);
                }
                const Operand operand = gen(*u.operand, kNoCell);
                const uint32_t r = resultCell(dst, &operand);
                emit(u.op == UnOp::Not ? Op::Not : Op::Neg, 0, off(r), off(operand.cell), 0, &u);
                return done(r, dst, mark);
            }
            case ExprKind::FunctionCall:
                return genCall(*std::get_if<FunctionCall>(&e.data), dst, nullptr);
            case ExprKind::SuperCall:
                return genSuperCall(*std::get_if<SuperCall>(&e.data), dst, nullptr);
            case ExprKind::Await:
                return genAwait(*std::get_if<AwaitExpr>(&e.data), dst);
            case ExprKind::Member:
            {
                // `.name`: a member of the innermost `with` object.
                const auto &ma = *std::get_if<MemberAccess>(&e.data);
                if (ma.target)
                    return genModuleVariable(ma, dst, mark);
                const uint32_t r = resultCell(dst);
                emit(Op::GetField, 0, off(r), innermostWith(), newFieldCache(), &ma);
                return done(r, dst, mark);
            }
            case ExprKind::MethodCall:
            {
                const auto &mc = *std::get_if<MethodCall>(&e.data);
                const uint32_t base = allocTemp();
                emit(Op::Move, 0, off(base), innermostWith());
                return genMethodCall(mc, base, dst, mark, nullptr);
            }
            case ExprKind::Again: // only as the index of an IndexAccess, which asks for no register
                for (const auto &known : again_)
                    if (known.first == std::get_if<AgainExpr>(&e.data)->of)
                        return Operand{known.second, false};
                break;
            default:
                break;
            }
            throw InternalEngineError("unhandled expression kind");
        }

        static constexpr size_t kInlineListItems = 32;

        Operand genList(const ListLiteral &list, int32_t dst, uint32_t mark)
        {
            const size_t n = list.elements.size();
            if (n <= kInlineListItems)
            {
                const uint32_t base = top_;
                reserveTo(base + 1);
                genArgs(list.elements, base);
                const uint32_t r = dst != kNoCell ? static_cast<uint32_t>(dst) : base;
                emit(Op::NewList, 0, off(r), off(base), static_cast<int32_t>(n));
                return done(r, dst, mark);
            }
            const uint32_t r = allocTemp();
            emit(Op::NewList, 0, off(r), off(r), 0);
            for (const auto &el : list.elements)
            {
                const Operand v = gen(*el, kNoCell);
                emit(Op::ListAdd, v.temp ? kMoveSource : 0, off(r), off(v.cell));
                top_ = r + 1;
            }
            return finishBuilt(r, dst, mark);
        }

        // A value that was built in a temporary over several instructions goes to its destination in one.
        Operand finishBuilt(uint32_t r, int32_t dst, uint32_t mark)
        {
            if (dst == kNoCell)
            {
                top_ = r + 1;
                return Operand{r, true};
            }
            emit(Op::Take, 0, off(static_cast<uint32_t>(dst)), off(r));
            top_ = mark;
            return Operand{static_cast<uint32_t>(dst), false};
        }

        Operand genMap(const MapLiteral &map, int32_t dst, uint32_t mark)
        {
            const uint32_t r = allocTemp();
            emit(Op::NewMap, 0, off(r), 0, static_cast<int32_t>(map.pairs.size()));
            for (const auto &pair : map.pairs)
            {
                const Operand key = settle(gen(*pair.key, kNoCell), *pair.value);
                if (pair.key->kind != ExprKind::String)
                    emit(Op::ChkKey, 0, off(key.cell), 0, 0, &map);
                const Operand value = gen(*pair.value, kNoCell);
                emit(Op::MapSet, value.temp ? kMoveSource : 0, off(r), off(key.cell), off(value.cell));
                top_ = r + 1;
            }
            return finishBuilt(r, dst, mark);
        }

        Operand genFString(const FStringExpr &fs, int32_t dst, uint32_t mark)
        {
            size_t exprs = 0;
            for (const auto &seg : fs.segments)
                if (seg.isExpression)
                    ++exprs;
            if (exprs == 0)
            {
                std::string text;
                for (const auto &seg : fs.segments)
                    text += seg.text;
                const uint32_t r = resultCell(dst);
                emit(Op::LoadK, 0, off(r), valueConst(&fs, Value::makeStr(std::move(text))));
                return done(r, dst, mark);
            }
            const uint32_t base = top_;
            reserveTo(base + static_cast<uint32_t>(exprs));
            uint32_t i = 0;
            for (const auto &seg : fs.segments)
            {
                if (!seg.isExpression)
                    continue;
                top_ = base + i + 1;
                gen(*seg.expr, static_cast<int32_t>(base + i));
                emit(Op::ToStr, 0, off(base + i), 0, 0, &fs);
                ++i;
            }
            top_ = base + static_cast<uint32_t>(exprs);
            const uint32_t r = dst != kNoCell ? static_cast<uint32_t>(dst) : base;
            emit(Op::Concat, r != base ? kMoveSource : 0, off(r), off(base), 0, &fs);
            return done(r, dst, mark);
        }

        // ---- conditions --------------------------------------------------------------------------------------------

        static constexpr uint32_t kMaxConditionHeight = 24;

        // Emits jumps that are taken when the truth of `e` is `when`; control falls through otherwise. `extra` is put
        // on the jumps that leave through `jumps` (a loop's backward jump counts a pass).
        void genCond(const Expr &e, bool when, std::vector<uint32_t> &jumps, uint16_t extra = 0)
        {
            guard(locOf(e));
            const uint32_t mark = top_;
            if (e.kind == ExprKind::UnaryOp)
            {
                const auto &u = *std::get_if<UnaryOp>(&e.data);
                if (u.op == UnOp::Not)
                {
                    genCond(*u.operand, !when, jumps, extra);
                    return;
                }
            }
            else if (e.kind == ExprKind::BinaryOp && e.height <= kMaxConditionHeight)
            {
                const auto &b = *std::get_if<BinaryOp>(&e.data);
                if (b.op == BinOp::And || b.op == BinOp::Or)
                {
                    // `a and b` is false as soon as a is, `a or b` true as soon as a is.
                    const bool decides = b.op == BinOp::Or;
                    if (when == decides)
                    {
                        genCond(*b.left, when, jumps, extra);
                        genCond(*b.right, when, jumps, extra);
                    }
                    else
                    {
                        std::vector<uint32_t> skip;
                        genCond(*b.left, decides, skip);
                        genCond(*b.right, when, jumps, extra);
                        patchHere(skip);
                    }
                    return;
                }
                Op op = Op::Count;
                bool flip = false;
                switch (b.op)
                {
                case BinOp::Less: op = Op::JLt; break;
                case BinOp::LessEq: op = Op::JLe; break;
                case BinOp::Greater: op = Op::JGt; break;
                case BinOp::GreaterEq: op = Op::JGe; break;
                case BinOp::Is: op = Op::JEq; break;
                case BinOp::IsNot: op = Op::JEq; flip = true; break;
                default: break;
                }
                if (op != Op::Count)
                {
                    const bool holds = when != flip;
                    Operand left = gen(*b.left, kNoCell);
                    double number = 0;
                    int32_t k = 0;
                    if (op == Op::JEq ? literalConst(*b.right, k) : numberLiteral(*b.right, number))
                    {
                        const Op opK = static_cast<Op>(static_cast<int>(Op::JLtK) + (static_cast<int>(op) - static_cast<int>(Op::JLt)));
                        jumps.push_back(emitJump(holds ? opK : jumpUnless(opK), extra, off(left.cell), op == Op::JEq ? k : numberConst(number), &b));
                    }
                    else
                    {
                        left = settle(left, *b.right);
                        const Operand right = gen(*b.right, kNoCell);
                        jumps.push_back(emitJump(holds ? op : jumpUnless(op), extra, off(left.cell), off(right.cell), &b));
                    }
                    top_ = mark;
                    return;
                }
            }
            const Operand v = gen(e, kNoCell);
            jumps.push_back(emitJump(when ? Op::JmpIf : Op::JNotIf, extra, off(v.cell)));
            top_ = mark;
        }

        // ---- statements --------------------------------------------------------------------------------------------

        void compileBlock(const std::vector<std::unique_ptr<Stmt>> &body)
        {
            const size_t mark = undo_.size();
            for (const auto &s : body)
                compileStmt(*s);
            restoreDefinite(mark);
        }

        bool pureFunction() const { return kind_ == Proto::Kind::Function && decl_->isPure; }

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

        void compileStmt(const Stmt &stmt)
        {
            const uint32_t mark = top_;
            switch (stmt.kind)
            {
            case StmtKind::Declaration:
                compileDeclaration(*std::get_if<DeclarationStmt>(&stmt.data), false);
                break;
            case StmtKind::Assign:
                compileAssign(*std::get_if<AssignStmt>(&stmt.data));
                break;
            case StmtKind::Unpack:
                compileUnpack(*std::get_if<UnpackStmt>(&stmt.data), false);
                break;
            case StmtKind::Global:
            {
                const auto &g = *std::get_if<GlobalStmt>(&stmt.data);
                emit(Op::GlobalChk, 0, 0, 0, 0, &g);
                if (kind_ == Proto::Kind::Function)
                    for (const auto &n : g.names)
                    {
                        Bridge &b = *findBridge(n.nameId);
                        emit(Op::Bridge, 0, off(b.cell));
                        markBridgeDefinite(b);
                    }
                break;
            }
            case StmtKind::FunctionDecl:
                emit(Op::DefFunc, 0, 0, 0, 0, &stmt.apart<FunctionDecl>());
                break;
            case StmtKind::ClassDecl:
                break;
            case StmtKind::IfStmt:
                compileIf(*std::get_if<IfStmt>(&stmt.data));
                break;
            case StmtKind::LoopStmt:
                compileLoop(stmt.apart<LoopStmt>());
                break;
            case StmtKind::WithStmt:
                compileWith(*std::get_if<WithStmt>(&stmt.data));
                break;
            case StmtKind::StopStmt:
            {
                const auto &s = *std::get_if<StopStmt>(&stmt.data);
                if (loops_.empty())
                    emit(Op::Raise, static_cast<uint16_t>(RaiseKind::StopOutsideLoop), 0, 0, 0, &s);
                else
                    loops_.back().stops.push_back(emitJump(Op::Jmp));
                break;
            }
            case StmtKind::SkipStmt:
            {
                const auto &s = *std::get_if<SkipStmt>(&stmt.data);
                if (loops_.empty())
                    emit(Op::Raise, static_cast<uint16_t>(RaiseKind::SkipOutsideLoop), 0, 0, 0, &s);
                else
                    loops_.back().skips.push_back(emitJump(Op::Jmp));
                break;
            }
            case StmtKind::ReturnStmt:
            {
                const auto &r = *std::get_if<ReturnStmt>(&stmt.data);
                guard(r.loc);
                if (kind_ == Proto::Kind::Function)
                {
                    if (!r.value)
                    {
                        returnNothing(&r);
                        break;
                    }
                    const Operand v = gen(*r.value, kNoCell);
                    const TypeSpec &type = decl_->returnType;
                    if (!valueFits(*r.value, makeMeta(typeCode(type), false)))
                        emit(Op::ChkRet, static_cast<uint16_t>(type.kind), off(v.cell), 0, 0, &r);
                    emit(Op::Ret, 0, off(v.cell));
                    break;
                }
                if (r.value)
                {
                    emit(Op::RetChk, 0, 0, 0, 0, &r);
                    gen(*r.value, kNoCell);
                }
                emit(Op::Raise, static_cast<uint16_t>(RaiseKind::ReturnOutsideFunction), 0, 0, 0, &r);
                break;
            }
            case StmtKind::FailStmt:
            {
                const auto &f = *std::get_if<FailStmt>(&stmt.data);
                guard(f.loc);
                const Operand v = gen(*f.value, kNoCell);
                emit(Op::Fail, 0, off(v.cell), 0, 0, &f);
                break;
            }
            case StmtKind::AwaitStmt:
                genAwait(*std::get_if<AwaitStmt>(&stmt.data)->expr, kNoCell);
                break;
            case StmtKind::UseStmt:
                emit(Op::Use, 0, 0, 0, 0, std::get_if<UseStmt>(&stmt.data));
                break;
            case StmtKind::ExprStmt:
            {
                const Expr &e = *std::get_if<ExprStmt>(&stmt.data)->expr;
                gen(e, kNoCell);
                // A call that is a statement of its own: an async function started this way is not given a Task value.
                if (e.kind == ExprKind::FunctionCall || e.kind == ExprKind::MethodCall || e.kind == ExprKind::SuperCall)
                {
                    Instr &last = p_->code.back();
                    const Op op = static_cast<Op>(last.op);
                    if (op == Op::Call || op == Op::CallW || op == Op::CallM || op == Op::CallS)
                        last.x |= kCallDiscard;
                }
                break;
            }
            case StmtKind::CollectionOp:
                compileCollectionOp(*std::get_if<CollectionOpStmt>(&stmt.data));
                break;
            case StmtKind::OrElse:
                compileOrElse(*std::get_if<OrElseStmt>(&stmt.data));
                break;
            }
            top_ = mark;
        }

        // A `return` without a value, or (null) the end of the function's body.
        void returnNothing(const ReturnStmt *at)
        {
            const TypeKind type = decl_->returnType.kind;
            if (type == TypeKind::Any || type == TypeKind::Empty)
                emit(Op::RetNil);
            else
                emit(Op::Raise, static_cast<uint16_t>(RaiseKind::NothingReturned), 0, 0, 0, at);
        }

        // Stores a value that is already known to fit into a register variable, with its meta if some use reads it.
        void storeLocal(Var &v, Operand value, uint32_t meta, bool declares)
        {
            if (declares && v.needsMeta)
                emit(Op::Decl, value.temp ? kMoveSource : 0, off(v.cell), off(value.cell), static_cast<int32_t>(meta));
            else if (value.cell != v.cell)
                emit(value.temp ? Op::Take : Op::Move, 0, off(v.cell), off(value.cell));
        }

        // The register of a variable that a statement here declares; null for a variable of the top level.
        Var *declaredHere(uint32_t nameId)
        {
            return curScope_ == 0 && kind_ == Proto::Kind::TopLevel ? nullptr : findVar(curScope_, nameId);
        }

        void compileDeclaration(const DeclarationStmt &d, bool guarded)
        {
            guard(d.loc);
            const uint32_t meta = makeMeta(typeCode(d.type), d.isConstant);
            Var *v = declaredHere(d.nameId);
            const bool fits = valueFits(*d.value, meta);
            if (v && fits && !(d.isConstant && (freezes(d) || !isValidConstantName(d.name))))
            {
                gen(*d.value, static_cast<int32_t>(v->cell));
                if (v->needsMeta)
                    emit(Op::SetMeta, 0, off(v->cell), 0, static_cast<int32_t>(meta));
                markDefinite(*v, meta, !guarded || (v->sameAttrs && !v->anyConst));
                return;
            }
            declareAs(d, v, gen(*d.value, kNoCell), fits, guarded);
        }

        // Whether a constant of the type can hold something that has to be made read-only.
        static bool freezes(const DeclarationStmt &d)
        {
            return d.type.kind == TypeKind::List || d.type.kind == TypeKind::Map || d.type.kind == TypeKind::Object || d.type.kind == TypeKind::Class ||
                   d.type.kind == TypeKind::Any;
        }

        // Declares a variable with a value that is in a register. `fits`: the value is known to be of the type.
        void declareAs(const DeclarationStmt &d, Var *v, Operand value, bool fits, bool guarded)
        {
            const uint32_t meta = makeMeta(typeCode(d.type), d.isConstant);
            if (d.isConstant && !isValidConstantName(d.name))
            {
                emit(Op::Raise, static_cast<uint16_t>(RaiseKind::ConstantName), 0, 0, 0, &d);
                return;
            }
            const bool frozen = d.isConstant && freezes(d);
            // The check moves the value to where it goes, when nothing is left to be done with it.
            const bool moves = !fits && v && !v->needsMeta && value.temp && !frozen;
            if (!fits)
                emit(Op::ChkDecl, static_cast<uint16_t>(d.type.kind), off(value.cell), moves ? off(v->cell) : kNoCell, 0, &d);
            if (frozen)
            {
                if (!value.temp)
                {
                    const uint32_t t = allocTemp();
                    emit(Op::Move, 0, off(t), off(value.cell));
                    value = Operand{t, true};
                }
                emit(Op::Freeze, 0, off(value.cell));
            }
            if (v && !moves)
                storeLocal(*v, value, meta, true);
            else if (!v)
                emit(Op::DeclG, value.temp ? kMoveSource : 0, gcell(table_->slotFor(d.nameId)), off(value.cell), static_cast<int32_t>(meta));
            if (v)
                markDefinite(*v, meta, !guarded || (v->sameAttrs && !v->anyConst));
            else
                markGlobalDefinite(d.nameId);
        }

        CUFF_COLD void compileUnpack(const UnpackStmt &u, bool guarded)
        {
            guard(u.loc);
            const Operand value = gen(*u.value, kNoCell);
            unpack(u.names, value, 0, &u, guarded);
        }

        // Declares a variable for each item of the list in `from`. `node` is the statement, or the loop that gives the list.
        void unpack(const std::vector<DeclarationStmt> &names, Operand from, uint16_t x, const void *node, bool guarded)
        {
            const uint32_t base = top_, count = static_cast<uint32_t>(names.size());
            reserveTo(base + count);
            emit(Op::Unpack, static_cast<uint16_t>(x | (from.temp ? kMoveSource : 0)), off(base), off(from.cell), static_cast<int32_t>(count), node);
            for (uint32_t k = 0; k < count; ++k)
                declareAs(names[k], declaredHere(names[k].nameId), Operand{base + k, true}, names[k].type.kind == TypeKind::Any, guarded);
        }

        void compileIf(const IfStmt &ifs)
        {
            guard(ifs.loc);
            std::vector<uint32_t> ends;
            for (size_t i = 0; i < ifs.branches.size(); ++i)
            {
                const auto &branch = ifs.branches[i];
                std::vector<uint32_t> next;
                if (branch.condition)
                    genCond(*branch.condition, false, next);
                compileBlock(branch.body);
                if (i + 1 < ifs.branches.size())
                    ends.push_back(emitJump(Op::Jmp));
                patchHere(next);
            }
            patchHere(ends);
        }

        // Binds the loop variable to the value in `from` at the start of a pass, where the loop instruction itself
        // could not write it: a variable of the top level, or one whose meta is read.
        void bindLoopVar(const LoopStmt &loop, Var *v, uint32_t from)
        {
            const int32_t meta = static_cast<int32_t>(makeMeta(typeCode(loop.varType), false));
            if (v)
                emit(Op::BindL, 0, off(v->cell), off(from), meta, &loop);
            else
                emit(Op::BindG, 0, gcell(table_->slotFor(loop.repeatVarId)), off(from), meta, &loop);
        }

        void compileLoop(const LoopStmt &loop)
        {
            guard(loop.loc);
            hasLoop_ = true;
            const size_t defMark = undo_.size();
            const bool top = curScope_ == 0 && kind_ == Proto::Kind::TopLevel;
            Var *v = !loop.hasVariable() || top ? nullptr : findVar(curScope_, loop.repeatVarId);
            const uint32_t meta = makeMeta(typeCode(loop.varType), false);
            const bool direct = v && !v->needsMeta;
            // A variable of the top level is bound on the first pass, which declares it. If nothing in this statement declares
            // it as something else, the loop instruction can write it on the others.
            uint32_t topCell = 0;
            if (top && loop.hasVariable() && topSites_.at(loop.repeatVarId).same)
                if (Reg *slot = table_->slotFor(loop.repeatVarId); inReach(slot))
                    topCell = globalCell(gcell(slot), loop.varType.kind);
            loops_.emplace_back();

            switch (loop.kind)
            {
            case LoopStmt::LoopKind::While:
            {
                const uint32_t enter = emitJump(Op::Jmp);
                const uint32_t body = pc();
                compileBlock(loop.body);
                patchHere(loops_.back().skips);
                patchTo(enter, pc());
                std::vector<uint32_t> back;
                genCond(*loop.condition, true, back, kJumpTicks);
                for (uint32_t j : back)
                {
                    patchTo(j, body);
                    p_->tickLocs.emplace(j, &loop.loc);
                }
                break;
            }
            case LoopStmt::LoopKind::Repeat:
            {
                const uint32_t base = top_;
                reserveTo(base + 3);
                top_ = base + 1;
                gen(*loop.repeatStart, static_cast<int32_t>(base));
                top_ = base + 2;
                gen(*loop.repeatEnd, static_cast<int32_t>(base + 1));
                top_ = base + 3;
                if (loop.repeatStep)
                    gen(*loop.repeatStep, static_cast<int32_t>(base + 2));
                const bool inPlace = direct && (loop.varType.kind == TypeKind::Number || loop.varType.kind == TypeKind::Any);
                loops_.back().stops.push_back(emit(Op::ForPrep, 0, off(base), inPlace ? off(v->cell) : kNoCell, 0, &loop));
                uint32_t body = pc();
                // A plain register of another declared type needs no binding: ForPrep refuses the type first.
                if (!inPlace && !direct)
                    bindLoopVar(loop, v, base);
                if (topCell)
                    body = pc();
                markLoopVar(loop, v, meta);
                compileBlock(loop.body);
                patchHere(loops_.back().skips);
                const uint32_t next = emit(Op::ForNext, 0, off(base), inPlace ? off(v->cell) : topCell ? off(topCell) : kNoCell, 0, &loop);
                patchTo(next, body);
                break;
            }
            case LoopStmt::LoopKind::Each:
            {
                const uint32_t base = top_;
                const bool parts = !loop.names.empty();
                const uint32_t own = base + (parts ? 4 : 3);
                reserveTo(own);
                const Operand coll = gen(*loop.collection, kNoCell);
                emit(Op::EachPrep, parts ? kEachParts : 0, off(base), off(coll.cell), 0, &loop);
                top_ = own;
                const TypeKind kind = loop.varType.kind;
                const bool simpleKind = kind != TypeKind::Class;
                const bool inPlace = direct && simpleKind;
                const uint16_t check = inPlace ? static_cast<uint16_t>(kind) : 0;
                const uint32_t next = emit(Op::EachNext, check, off(base), inPlace ? off(v->cell) : off(base + 2), 0, &loop);
                uint32_t body = pc();
                if (parts)
                    unpack(loop.names, Operand{base + 2, true}, kEachParts, &loop, false);
                else if (!inPlace)
                {
                    if (kind != TypeKind::Any)
                        emit(Op::ChkLoop, static_cast<uint16_t>(kind), off(base + 2), 0, 0, &loop);
                    if (direct)
                        emit(Op::Take, 0, off(v->cell), off(base + 2));
                    else
                        bindLoopVar(loop, v, base + 2);
                }
                const bool topDirect = topCell && simpleKind;
                if (topDirect)
                    body = pc();
                markLoopVar(loop, v, meta);
                compileBlock(loop.body);
                patchHere(loops_.back().skips);
                const uint32_t again = emit(Op::EachLoop, topDirect ? static_cast<uint16_t>(kind) : check, off(base),
                                            topDirect ? off(topCell) : inPlace ? off(v->cell) : off(base + 2), 0, &loop);
                patchTo(again, body);
                patchTo(next, pc());
                break;
            }
            }
            patchHere(loops_.back().stops);
            loops_.pop_back();
            restoreDefinite(defMark);
        }

        void markLoopVar(const LoopStmt &loop, Var *v, uint32_t meta)
        {
            if (v)
                markDefinite(*v, meta, v->sameAttrs && !v->anyConst);
            else if (loop.hasVariable())
                markGlobalDefinite(loop.repeatVarId);
        }

        // Entering a block that has variables of its own: none of them is declared yet, whatever an earlier pass left.
        void enterScope(uint32_t scope)
        {
            const Scope &s = scopes_[scope];
            if (!s.vars.empty())
            {
                bool any = false;
                for (uint32_t vi : s.vars)
                    any = any || vars_[vi].needsMeta;
                if (any)
                    emit(Op::Undecl, 0, off(vars_[s.vars.front()].cell), static_cast<int32_t>(s.vars.size()));
            }
        }

        void compileWith(const WithStmt &w)
        {
            guard(w.loc);
            const uint32_t scope = scopeOf_.at(&w);
            const uint32_t holder = allocTemp();
            const Operand object = gen(*w.object, kNoCell);
            emit(Op::With, 0, off(holder), off(object.cell), 0, &w);
            top_ = holder + 1;
            scopes_[scope].withCell = static_cast<int32_t>(holder);
            enterScope(scope);
            const uint32_t outer = curScope_;
            curScope_ = scope;
            compileBlock(w.body);
            curScope_ = outer;
        }

        void compileOrElse(const OrElseStmt &oe)
        {
            guard(oe.loc);
            const uint32_t scope = scopeOf_.at(&oe);
            const size_t defMark = undo_.size();

            const uint32_t start = pc();
            const uint32_t mark = top_;
            if (const auto *decl = std::get_if<DeclarationStmt>(&oe.primaryStmt->data))
                compileDeclaration(*decl, true);
            else if (const auto *several = std::get_if<UnpackStmt>(&oe.primaryStmt->data))
                compileUnpack(*several, true);
            else
                compileStmt(*oe.primaryStmt);
            top_ = mark;
            const uint32_t end = pc();
            const uint32_t skip = emitJump(Op::Jmp);

            // The handler: what the primary statement declared for certain is not certain here.
            restoreDefinite(defMark);
            const uint32_t target = pc();
            eachDeclaration(*oe.primaryStmt, [&](const DeclarationStmt &d)
                            {
                                const uint32_t meta = makeMeta(typeCode(d.type), false) | kMetaLoose;
                                if (Var *v = declaredHere(d.nameId))
                                {
                                    emit(Op::PlaceholdL, 0, off(v->cell), 0, static_cast<int32_t>(meta));
                                    markDefinite(*v, meta, v->sameAttrs && !v->anyConst);
                                    return;
                                }
                                emit(Op::PlaceholdG, 0, gcell(table_->slotFor(d.nameId)), 0, static_cast<int32_t>(meta));
                                markGlobalDefinite(d.nameId);
                            });
            enterScope(scope);
            Var *error = oe.errorName.empty() ? nullptr : findVar(scope, oe.errorNameId);
            if (error)
            {
                const uint32_t meta = makeMeta(typeCode(oe.errorType), false);
                if (oe.errorType.kind == TypeKind::Class) // for a class that does not exist: the machine tests the others first
                    emit(Op::ErrChk, 0, off(error->cell), 0, 0, &oe);
                if (error->needsMeta)
                    emit(Op::SetMeta, 0, off(error->cell), 0, static_cast<int32_t>(meta));
            }
            p_->handlers.push_back(Handler{start, end, target, error ? off(error->cell) : kNoCell, error ? typeCode(oe.errorType) : 0});

            const uint32_t outer = curScope_;
            curScope_ = scope;
            if (error)
                markDefinite(*error, makeMeta(typeCode(oe.errorType), false), true);
            compileBlock(oe.fallbackBody);
            curScope_ = outer;
            patchTo(skip, pc());

            restoreDefinite(defMark);
            eachDeclaration(*oe.primaryStmt, [&](const DeclarationStmt &d)
                            {
                                if (Var *v = declaredHere(d.nameId))
                                    markDefinite(*v, makeMeta(typeCode(d.type), d.isConstant), v->sameAttrs && !v->anyConst);
                                else
                                    markGlobalDefinite(d.nameId);
                            });
        }

        // ---- places ------------------------------------------------------------------------------------------------

        struct Root
        {
            RootKind kind = RootKind::Name;
            int32_t operand = 0;     // a register, a g or a NameRec
            bool variable = false;   // a variable for certain (not an object, and not a name that may be a member)
            bool attrsKnown = false;
            bool constant = false;
            bool checked = false;    // a top-level variable that may not be declared yet
            uint32_t meta = 0;
            Var *var = nullptr;
        };

        Root classifyRoot(const Place &pl)
        {
            Root root;
            if (pl.root == Place::Root::Self)
            {
                root.kind = RootKind::Self;
                return root;
            }
            if (pl.root == Place::Root::With)
            {
                root.kind = RootKind::WithObj;
                root.operand = innermostWith();
                return root;
            }
            Resolved r = resolve(pl.nameId, pl.name);
            if (r.kind == Resolved::Local && !r.attrsKnown)
                r = resolve(pl.nameId, pl.name, true);
            switch (r.kind)
            {
            case Resolved::Local:
                root.kind = RootKind::Local;
                root.operand = off(r.var->cell);
                root.var = r.var;
                root.variable = true;
                root.attrsKnown = true;
                root.meta = r.meta;
                root.constant = (r.meta & kMetaConst) != 0;
                break;
            case Resolved::Global:
                root.kind = RootKind::Global;
                root.operand = r.g;
                root.variable = true;
                root.attrsKnown = r.attrsKnown;
                root.checked = r.checked;
                root.meta = r.meta;
                root.constant = r.attrsKnown && (r.meta & kMetaConst) != 0;
                break;
            case Resolved::Lookup:
                root.kind = RootKind::Name;
                root.operand = static_cast<int32_t>(r.rec);
                break;
            }
            return root;
        }

        static bool hasFieldStep(const Place &pl)
        {
            for (const auto &s : pl.steps)
                if (!s.isIndex)
                    return true;
            return false;
        }

        // The index expressions of a place, in order, into consecutive registers.
        uint32_t genPlaceIndexes(const Place &pl)
        {
            const uint32_t base = top_;
            uint32_t n = 0;
            for (const auto &s : pl.steps)
                if (s.isIndex)
                    ++n;
            reserveTo(base + n);
            uint32_t i = 0;
            for (const auto &s : pl.steps)
            {
                if (!s.isIndex)
                    continue;
                top_ = base + i + 1;
                gen(*s.index, static_cast<int32_t>(base + i));
                again_.emplace_back(s.index.get(), base + i);
                ++i;
            }
            top_ = base + n;
            return base;
        }

        // The register that holds a variable root's value now.
        uint32_t rootValue(const Root &root)
        {
            if (root.kind == RootKind::Local)
                return static_cast<uint32_t>(root.operand / kCellBytes);
            if (inReach(p_->gcells[static_cast<size_t>(root.operand)]))
                return globalCell(root.operand, TypeKind::Any);
            const uint32_t t = allocTemp();
            emit(Op::GetG, 0, off(t), root.operand);
            return t;
        }

        // What has to be settled before the indexes and the value of a place statement are worked out: that its
        // first name exists, that a constant is not written, that a pure function writes no field. Returns false
        // when the statement cannot run at all.
        bool genPlaceGuards(const Place &pl, const Root &root, bool collection, const void *node)
        {
            const bool objectRoot = root.kind == RootKind::Self || root.kind == RootKind::WithObj;
            const bool touches = objectRoot || hasFieldStep(pl);
            const bool staticRoot = objectRoot || (root.variable && root.attrsKnown);
            const uint16_t x = static_cast<uint16_t>(static_cast<uint16_t>(root.kind) | (collection ? kRootCollection : 0));

            if (staticRoot && root.constant)
            {
                emit(Op::Raise, static_cast<uint16_t>(collection ? RaiseKind::ConstantCollection : RaiseKind::ConstantAssign), 0, 0, 0, node);
                return false;
            }
            if (!staticRoot || (kind_ != Proto::Kind::Function && touches))
            {
                emit(Op::PlaceChk, x, 0, 0, root.operand, node);
                return true;
            }
            if (pureFunction() && touches)
            {
                emit(Op::Raise, static_cast<uint16_t>(collection ? RaiseKind::PureFieldWriteCollection : RaiseKind::PureFieldWrite), 0, 0, 0,
                     node);
                return false;
            }
            return true;
        }

        // The first operand of `x + a + b + ...` when that is an assignment's value and `x` its target, and `ops` is then
        // every `+`, the last one first. Not for what is known to be about numbers, which are better off without.
        // Whether `x` is the target is only looked at roughly, since nothing but speed depends on it.
        const Expr *joinedTarget(const AssignStmt &c, std::vector<const BinaryOp *> &ops) const
        {
            const Expr *first = c.value.get();
            while (first->kind == ExprKind::BinaryOp)
            {
                const auto &b = *std::get_if<BinaryOp>(&first->data);
                if (b.op != BinOp::Add)
                    return nullptr;
                if (staticKind(*b.right) == TypeKind::Number)
                    return nullptr;
                ops.push_back(&b);
                first = b.left.get();
            }
            if (ops.size() < 2 || staticKind(*first) == TypeKind::Number)
                return nullptr;
            size_t steps = 0;
            const Expr *root = first;
            for (; root->kind == ExprKind::IndexAccess || root->kind == ExprKind::Member; ++steps)
            {
                const Expr *next = leftOperand(*root);
                if (!next) // `.name` in a `with` block
                    return nullptr;
                root = next;
            }
            const Place &pl = c.target;
            if (steps != pl.steps.size())
                return nullptr;
            const bool same = root->kind == ExprKind::Identifier
                                  ? pl.root == Place::Root::Name && std::get_if<IdentifierExpr>(&root->data)->nameId == pl.nameId
                                  : root->kind == ExprKind::Self && pl.root == Place::Root::Self;
            return same ? first : nullptr;
        }

        // The value of an assignment. For `x = x + a + b`, the texts (or lists) `a` and `b` are put together first and added
        // to `x` at once, where it is (binarySlow): adding `a` alone would give a value that is not the one of `x` any more,
        // a copy of it. Each part is still checked against `x` as soon as it is worked out, so every error is the same.
        Operand genAssigned(const AssignStmt &c, int32_t dst)
        {
            std::vector<const BinaryOp *> ops;
            const Expr *first = c.value->kind == ExprKind::BinaryOp ? joinedTarget(c, ops) : nullptr;
            if (!first)
                return gen(*c.value, dst);
            guard(c.loc);
            const uint32_t mark = top_;
            Operand x = gen(*first, kNoCell);
            for (size_t k = ops.size(); k-- > 0;)
                x = settle(x, *ops[k]->right);
            // A text never changes under its holder; a list does, so it has to be joined before code runs that can do that.
            bool still = true;
            for (size_t k = ops.size() - 1; k-- > 0 && still;)
            {
                int budget = 16;
                still = !mayRunCode(*ops[k]->right, budget);
            }
            const uint16_t lists = still ? kJoinLists : 0;
            const uint32_t joined = allocTemp();
            for (size_t k = ops.size(); k-- > 0;)
            {
                const uint32_t inner = top_;
                const Operand part = gen(*ops[k]->right, kNoCell);
                emit(Op::JoinPart,
                     static_cast<uint16_t>(lists | (k + 1 == ops.size() ? kJoinFirst : 0) | (part.temp ? kJoinTake : 0)),
                     off(joined), off(x.cell), off(part.cell), ops[k]);
                top_ = inner;
            }
            const uint32_t r = dst != kNoCell ? static_cast<uint32_t>(dst) : x.temp ? x.cell : joined;
            emit(Op::JoinEnd, static_cast<uint16_t>(lists | (x.temp && x.cell != r ? kMoveSource : 0)), off(r), off(x.cell), off(joined), ops[0]);
            return done(r, dst, mark);
        }

        void compileAssign(const AssignStmt &c)
        {
            guard(c.loc);
            again_.clear();
            const Place &pl = c.target;
            const Root root = classifyRoot(pl);
            const bool plainVar = root.variable && root.attrsKnown && !root.constant;

            if (pl.steps.empty() && plainVar)
            {
                if (root.kind == RootKind::Local)
                {
                    if (valueFits(*c.value, root.meta))
                    {
                        genAssigned(c, root.operand / kCellBytes);
                        return;
                    }
                    const Operand v = genAssigned(c, kNoCell);
                    const TypeKind kind = kindOfMeta(root.meta);
                    emit(Op::Store, static_cast<uint16_t>(static_cast<uint16_t>(kind) | (v.temp ? kMoveSource : 0)), root.operand, off(v.cell),
                         static_cast<int32_t>(root.meta >> kMetaTypeShift), &c);
                    return;
                }
                const bool fits = valueFits(*c.value, root.meta);
                if (fits && inReach(p_->gcells[static_cast<size_t>(root.operand)]))
                {
                    genAssigned(c, static_cast<int32_t>(globalCell(root.operand, kindOfMeta(root.meta))));
                    return;
                }
                const Operand v = genAssigned(c, kNoCell);
                emit(fits ? Op::SetGU : Op::SetG, v.temp ? kMoveSource : 0, root.operand, off(v.cell), 0, &c);
                return;
            }
            if (pl.steps.empty() && root.kind == RootKind::Global && !root.attrsKnown)
            {
                emit(Op::CheckG, 0, root.operand, 0, 0, &c);
                const Operand v = genAssigned(c, kNoCell);
                emit(Op::SetG, v.temp ? kMoveSource : 0, root.operand, off(v.cell), 0, &c);
                return;
            }

            if (!genPlaceGuards(pl, root, false, &c))
                return;

            // One field of an object: object.name = value.
            if ((root.kind == RootKind::Self || plainVar) && pl.steps.size() == 1 && !pl.steps[0].isIndex)
            {
                const Operand v = genAssigned(c, kNoCell);
                const uint32_t holder = root.kind == RootKind::Self ? 0 : rootValue(root);
                emit(Op::SetField, v.temp ? kMoveSource : 0, off(holder), off(v.cell), newFieldCache(), &pl.steps[0]);
                return;
            }
            // One item of a list or a map held by a variable: items[i] = value.
            if (plainVar && pl.steps.size() == 1 && pl.steps[0].isIndex)
            {
                const Operand index = settle(gen(*pl.steps[0].index, kNoCell), *c.value);
                again_.emplace_back(pl.steps[0].index.get(), index.cell);
                const Operand v = genAssigned(c, kNoCell);
                const uint32_t container = rootValue(root);
                emit(Op::SetIndex, v.temp ? kMoveSource : 0, off(container), off(index.cell), off(v.cell), &pl.steps[0]);
                return;
            }

            const uint32_t base = genPlaceIndexes(pl);
            const Operand v = genAssigned(c, kNoCell);
            emit(Op::PlaceSet, static_cast<uint16_t>(static_cast<uint16_t>(root.kind) | (v.temp ? kMoveSource : 0)), off(base), off(v.cell),
                 root.operand, &c);
        }

        void compileCollectionOp(const CollectionOpStmt &co)
        {
            guard(co.loc);
            const Place &pl = co.target;
            const Root root = classifyRoot(pl);
            const bool plainVar = root.variable && root.attrsKnown && !root.constant;

            if (!genPlaceGuards(pl, root, true, &co))
                return;

            if (plainVar && pl.steps.empty() && co.opKind == CollectionOpStmt::OpKind::Add)
            {
                const Operand v = gen(*co.value, kNoCell);
                const uint32_t list = rootValue(root);
                emit(Op::ListPush, v.temp ? kMoveSource : 0, off(list), off(v.cell), 0, &co);
                return;
            }

            const uint32_t base = genPlaceIndexes(pl);
            const Operand v = gen(*co.value, kNoCell);
            emit(Op::CollOp, static_cast<uint16_t>(static_cast<uint16_t>(root.kind) | kRootCollection | (v.temp ? kMoveSource : 0)), off(base),
                 off(v.cell), root.operand, &co);
        }

        // ---- a function ----------------------------------------------------------------------------------------------

        void genFunction(const FunctionDecl &decl)
        {
            const size_t n = decl.params.size();
            for (size_t i = decl.requiredParams; i < n; ++i)
                findVar(0, decl.paramIds[i])->hidden = true;
            for (size_t i = 0; i < decl.requiredParams; ++i)
                markDefinite(*findVar(0, decl.paramIds[i]), makeMeta(typeCode(decl.paramTypes[i]), false), true);

            // A parameter that was given no argument gets its default, worked out here, where the parameters before
            // it are already bound and the ones after it are not.
            for (size_t i = decl.requiredParams; i < n; ++i)
            {
                Var &v = *findVar(0, decl.paramIds[i]);
                const uint32_t meta = makeMeta(typeCode(decl.paramTypes[i]), false);
                const uint32_t given = emitJump(Op::ArgJmp, 0, static_cast<int32_t>(i));
                const uint32_t mark = top_;
                gen(*decl.paramDefaults[i], static_cast<int32_t>(v.cell));
                top_ = mark;
                emit(Op::DefChk, static_cast<uint16_t>(decl.paramTypes[i].kind), off(v.cell), static_cast<int32_t>(i),
                     v.needsMeta ? static_cast<int32_t>(meta) : 0, &decl);
                patchTo(given, pc());
                v.hidden = false;
                markDefinite(v, meta, true);
            }
            for (const auto &s : decl.body)
                compileStmt(*s);
            returnNothing(nullptr);
        }
    };

}
