#pragma once

#include "Signatures.h"
#include "../common/CodeRef.h"
#include "../common/CuffError.h"
#include "../common/ErrorFormat.h"
#include "../interpreter/Interpreter.h"
#include "../parser/ASTNodes.h"
#include <algorithm>
#include <string>
#include <vector>

namespace cuff
{

    // The check of a program before it runs: one walk over its syntax tree that works out what type each value can have
    // and reports what cannot work whenever it is run. It never guesses. A type that is not certain is every type, a
    // name that something else may still declare is no mistake, and neither is anything that an `or_else` around it would
    // catch. Mistakes of a value (a division by zero, a position outside a list) are left to the run.
    //
    // It asks the interpreter for the functions, classes and variables that are there, and an error is the one that the
    // run would raise: the same code of the interpreter throws it, given a value of the type in question.
    class Checker
    {
    public:
        Checker(Interpreter &in, const Program &program, bc::VarTable &vars, bool missingModules)
            : in_(in), program_(program), topVars_(vars), varsKnown_(missingModules || in.last_ || &vars != &in.globals_),
              topKnown_(!missingModules && !in.functionsLoadModules_), bodiesKnown_(topKnown_ && in.last_ && &vars == &in.globals_)
        {
        }

        CUFF_COLD void run(size_t from)
        {
            const Body &all = program_.statements;
            openScope(false);
            for (size_t k = from; k < all.size(); ++k)
                collect(*all[k], false);
            for (size_t k = 0; k < all.size(); ++k)
                if (k >= from || all[k]->kind == StmtKind::FunctionDecl || all[k]->kind == StmtKind::ClassDecl)
                    statement(*all[k]);
            topSlots_.swap(slots_);
            scopes_.clear();
            for (size_t k = 0; k < functions_.size(); ++k)
                function(*functions_[k].decl, functions_[k].owner);
            finish();
        }

    private:
        using Body = std::vector<std::unique_ptr<Stmt>>;
        using Exprs = std::vector<std::unique_ptr<Expr>>;

        // What a value can be. For an object, `cls` is its class or an ancestor of it (null: any), and `exact` says that
        // it is of that very class. `constant`: it belongs to a constant, so what it holds cannot be changed.
        struct Type
        {
            Kinds kinds = kAnyKind;
            bool exact = false;
            bool constant = false;
            const ClassInfo *cls = nullptr;
        };

        struct Var
        {
            uint32_t nameId;
            uint32_t previous; // what the name stood for before, as a slot
            uint32_t scope;
            uint32_t code; // the type it is declared with (bc::typeCode)
            Type type;     // what it can hold: more than that type when an `or_else` may have left it `empty`
            bool uniform;  // every declaration of it has the same type
            bool constant; // every declaration of it is constant
            bool declared; // a declaration of it may have run
            bool sure;     // and one has, wherever the code being looked at runs
        };

        struct Scope
        {
            size_t vars;
            int loops;     // that are open in it
            uint32_t with; // the innermost `with` block at or around it, as a number of a scope; 0 for none
        };

        // What a name stands for where it is used.
        struct Found
        {
            enum State : uint8_t
            {
                Certain,
                Unknown, // a member of a `with` object, or something that a later text declares
                Missing
            } state = Unknown;
            bool uniform = false;
            bool constant = false;
            uint32_t code = 0;
            Type type;
        };

        struct Queued
        {
            const FunctionDecl *decl;
            const ClassInfo *owner;
        };

        static constexpr size_t kMostProblems = 20;

        Interpreter &in_;
        const Program &program_;
        bc::VarTable &topVars_;
        const bool varsKnown_;   // every variable of the top level that a function can reach is in the text, or there
        const bool topKnown_;    // every function and class that the statements of the top level can use is there
        const bool bodiesKnown_; // the same for the functions, which may run later

        std::vector<Var> vars_;
        std::vector<uint32_t> slots_;    // by the number of a name: the variable it stands for, counted from 1
        std::vector<uint32_t> topSlots_; // those of the top level, once that is done
        std::vector<Scope> scopes_;
        std::vector<uint32_t> sure_; // the variables that are `sure`, in the order of their declarations
        std::vector<Type> withTypes_;
        std::vector<Type> arguments_; // of the calls that are being looked at, one after the other
        std::vector<std::pair<const Expr *, Type>> again_; // of the indexes of the place that is assigned to (AgainExpr)
        std::vector<Queued> functions_;
        std::vector<std::unique_ptr<CuffError>> problems_;
        std::vector<uint32_t> toldNames_; // the names that were reported as missing from the code being looked at
        size_t moreProblems_ = 0;

        // The code being looked at.
        const FunctionDecl *decl_ = nullptr;
        const ClassInfo *owner_ = nullptr;
        bool fieldDefault_ = false;
        bool returnsValue_ = false; // it has a `return` with a value
        bool mayNotEnd_ = false;    // it has something that may keep it from reaching its end
        int loopDepth_ = 0;
        int guards_ = 0; // the statements around, protected by an `or_else` that takes every error
        bool gaveUp_ = false; // the code is nested deeper than there is stack for

        // ---- reporting -----------------------------------------------------------------------------------------------

        // Keeps the error that `raise` throws. `node` is what the machine's instruction for it has as its syntax tree node,
        // or null when it has others too (Interpreter::refusedWorks). `args` are the arguments that an error about one of
        // them counts. An error that the code around it cannot catch is reported behind an `or_else` too (`always`).
        CUFF_COLD void report(const void *node, CodeRef raise, const Exprs *args = nullptr, bool always = false)
        {
            if (guards_ > 0 && !always)
                return;
            const bool held = Interpreter::kHoldsCheck && !in_.config_.check;
            if (!held && problems_.size() >= kMostProblems)
            {
                ++moreProblems_;
                return;
            }
            try
            {
                raise();
            }
            catch (CuffError &e)
            {
                if (args && e.argument >= 1 && static_cast<size_t>(e.argument) <= args->size())
                    e.relocate(startOf(*(*args)[static_cast<size_t>(e.argument) - 1]));
                e.argument = 0;
                e.category = "Check Error";
                e.source = program_.source;
                if (held && node)
                    in_.refused_.emplace(node, errorHeadline(e));
                for (const auto &known : problems_) // `place += value` looks at its place twice
                    if (known->location.offset == e.location.offset && known->message == e.message)
                        return;
                // In the order of the text.
                size_t at = problems_.size();
                problems_.push_back(std::make_unique<CuffError>(e));
                for (; at > 0 && problems_[at - 1]->location.offset > e.location.offset; --at)
                    problems_[at].swap(problems_[at - 1]);
            }
        }

        // Whether there is no stack left for code this deep. What is not looked at can be what declares a name, so nothing is
        // reported then.
        bool tooDeep()
        {
            if (stackPointer() >= in_.stackLimit_)
                return false;
            gaveUp_ = true;
            return true;
        }

        // Throws the first problem, with the reports of the others after its own.
        CUFF_COLD void finish()
        {
            if (problems_.empty() || gaveUp_ || !in_.config_.check)
                return;
            CuffError &first = *problems_.front();
            for (size_t k = 1; k < problems_.size(); ++k)
                first.more += "\n\nERROR: " + renderErrorWithSnippet(*problems_[k], std::string());
            if (moreProblems_ != 0)
                first.more += "\n\n... and " + std::to_string(moreProblems_) + " more";
            throw CuffError(first);
        }

        // A value of the type, for the code that throws the error about it.
        CUFF_COLD Value sample(const Type &t) const
        {
            const Kinds kinds = t.kinds == kEmptyKind ? t.kinds : static_cast<Kinds>(t.kinds & ~kEmptyKind);
            if (kinds & kNumberKind)
                return Value::makeNumber(1);
            if (kinds & kStrKind)
                return Value::makeStr(std::string());
            if (kinds & kBooleanKind)
                return Value::makeBool(false);
            if (kinds & kListKind)
                return Value::makeList(makeRef<ValueList>());
            if (kinds & kMapKind)
                return Value::makeMap(makeRef<ValueMap>());
            if (kinds & kMatchKind)
                return Value::makeMatch(makeRef<MatchResult>());
            if (kinds & kPatternKind)
                return Value::makePattern(makeRef<PatternData>());
            if (kinds & kObjectKind)
            {
                auto object = makeRef<ObjectData>();
                const Ref<ClassInfo> *cls = t.cls ? in_.classHandle(t.cls->nameId) : nullptr;
                if (cls)
                    object->cls = *cls;
                else
                {
                    auto some = makeRef<ClassInfo>();
                    some->name = "object";
                    object->cls = std::move(some);
                }
                return Value::makeObject(std::move(object));
            }
            return Value();
        }

        // ---- types -----------------------------------------------------------------------------------------------------

        static Type of(Kinds kinds)
        {
            Type t;
            t.kinds = kinds;
            return t;
        }

        static Type objectOf(const ClassInfo *cls, bool exact)
        {
            Type t = of(kObjectKind);
            t.cls = cls;
            t.exact = exact;
            return t;
        }

        // The class of a name, or null when there is none or another one can take its place.
        const ClassInfo *lastingClass(uint32_t nameId) const
        {
            const ClassInfo *cls = in_.findClass(nameId);
            return cls && !cls->abandoned ? cls : nullptr;
        }

        // What a variable of a declared type holds.
        Type ofCode(uint32_t code) const
        {
            if (code >= bc::kClassTypeBase)
                return objectOf(lastingClass(code - bc::kClassTypeBase), false);
            return code == 0 ? Type() : of(static_cast<Kinds>(1u << (code - 1))); // a TypeKind is one more than the ValueType
        }

        static Type unite(const Type &a, const Type &b)
        {
            Type t = a.kinds & kObjectKind ? a : b;
            t.kinds = static_cast<Kinds>(a.kinds | b.kinds);
            if ((a.kinds & b.kinds & kObjectKind) && a.cls != b.cls)
                t.cls = nullptr;
            t.exact = t.exact && t.cls && (!(a.kinds & b.kinds & kObjectKind) || (a.exact && b.exact));
            t.constant = a.constant && b.constant;
            return t;
        }

        // Whether some value of the type can be stored where the declared type is `code`.
        bool mayStore(uint32_t code, const Type &t) const
        {
            if (code < bc::kClassTypeBase)
                return code == 0 || (t.kinds & (1u << (code - 1)));
            const ClassInfo *cls = lastingClass(code - bc::kClassTypeBase);
            if (!(t.kinds & kObjectKind))
                return false;
            return !cls || !t.cls || t.cls->isSubclassOf(cls) || (!t.exact && cls->isSubclassOf(t.cls));
        }

        bool known() const { return decl_ || fieldDefault_ ? bodiesKnown_ : topKnown_; }

        // Whether an object of the type is of `t.cls` itself: nothing extends that class.
        bool closed(const Type &t) const { return t.exact || (bodiesKnown_ && !t.cls->isExtended); }

        // Whether the type is a class that is there, or no class at all.
        bool hasClass(const TypeSpec &type) const { return type.kind != TypeKind::Class || in_.findClass(type.classNameId); }

        // Reports a type that names no class. True when there is none of that name.
        bool noClass(const TypeSpec &type, const void *node = nullptr)
        {
            if (hasClass(type))
                return false;
            if (known() && firstTime(type.classNameId))
                report(node, [&] { Interpreter::throwUnknownClass(type.className, type.loc); });
            return true;
        }

        CUFF_COLD void store(const void *node, const TypeSpec &type, const Type &value, const std::string &name, const SourceLocation &loc, const char *what)
        {
            if (!noClass(type, node) && !mayStore(bc::typeCode(type), value))
                report(node, [&] { Interpreter::throwDeclarationMismatch(type.name(), sample(value), name, loc, what); });
        }

        // ---- names -----------------------------------------------------------------------------------------------------

        uint32_t &slot(uint32_t nameId)
        {
            if (nameId >= slots_.size())
                slots_.resize(nameId + 1);
            return slots_[nameId];
        }

        void openScope(bool with)
        {
            const uint32_t number = static_cast<uint32_t>(scopes_.size()) + 1;
            scopes_.push_back(Scope{vars_.size(), 0, with ? number : scopes_.empty() ? 0 : scopes_.back().with});
        }

        void closeScope()
        {
            while (vars_.size() > scopes_.back().vars)
            {
                slots_[vars_.back().nameId] = vars_.back().previous;
                vars_.pop_back();
            }
            while (!sure_.empty() && sure_.back() >= vars_.size())
                sure_.pop_back();
            scopes_.pop_back();
        }

        // The statements of a branch or a loop, which may not run: what they declare is certain only as far as they go.
        void maybe(const Body &body, size_t from)
        {
            statements(body);
            for (; sure_.size() > from; sure_.pop_back())
                vars_[sure_.back()].sure = false;
        }

        void declare(uint32_t nameId, uint32_t code, Type type, bool uniform, bool constant, bool declared)
        {
            const uint32_t scope = static_cast<uint32_t>(scopes_.size());
            uint32_t &at = slot(nameId);
            if (at != 0 && vars_[at - 1].scope == scope)
            {
                Var &v = vars_[at - 1];
                v.uniform = v.uniform && uniform && v.code == code;
                v.constant = v.constant && constant;
                v.type = unite(v.type, type);
                return;
            }
            vars_.push_back(Var{nameId, at, scope, code, type, uniform, constant, declared, false});
            at = static_cast<uint32_t>(vars_.size());
        }

        void declare(uint32_t nameId, const TypeSpec &spec, bool constant, bool mayBeEmpty)
        {
            const uint32_t code = bc::typeCode(spec);
            Type type = ofCode(code);
            if (mayBeEmpty)
                type.kinds |= kEmptyKind;
            const Found there = !decl_ && scopes_.size() == 1 ? inTable(topVars_, nameId) : Found();
            if (there.state == Found::Certain) // from an earlier text or a host
                declare(nameId, there.code, there.type, there.uniform, there.constant, true);
            declare(nameId, code, type, true, constant, false);
        }

        // Which names `collect` looks for.
        enum class Names
        {
            Declared, // those that a scope declares, before its statements are looked at
            Again,    // the same, to mark them as declared: what a loop declares is there from its second pass on
            Bridged   // in a block of a function that has a scope of its own: what `global` names there is there after it too
        };

        CUFF_COLD void collect(const Stmt &s, bool guarded, Names names = Names::Declared)
        {
            if (tooDeep())
                return;
            const auto note = [&](uint32_t nameId, const TypeSpec &type, bool constant)
            {
                if (const uint32_t at = names == Names::Again ? slot(nameId) : 0)
                    vars_[at - 1].declared = true;
                else if (names == Names::Declared)
                    declare(nameId, type, constant && !guarded, guarded); // one whose declaration failed can be assigned to
            };
            const auto body = [&](const Body &statements, Names wanted)
            {
                for (const auto &inner : statements)
                    collect(*inner, false, wanted);
            };
            const bool whole = decl_ && scopes_.size() == 1 && names != Names::Again; // the first look at a function
            switch (s.kind)
            {
            case StmtKind::Declaration:
            case StmtKind::Unpack:
                eachDeclaration(s, [&](const DeclarationStmt &d) { note(d.nameId, d.type, d.isConstant); });
                break;
            case StmtKind::LoopStmt:
            {
                const auto &loop = s.apart<LoopStmt>();
                for (const DeclarationStmt &d : loop.names)
                    note(d.nameId, d.type, false);
                if (loop.hasVariable())
                    note(loop.repeatVarId, loop.varType, false);
                body(loop.body, names);
                break;
            }
            case StmtKind::IfStmt:
                for (const auto &branch : std::get_if<IfStmt>(&s.data)->branches)
                    body(branch.body, names);
                break;
            case StmtKind::WithStmt:
                if (whole)
                    body(std::get_if<WithStmt>(&s.data)->body, Names::Bridged);
                break;
            case StmtKind::OrElse:
            {
                const auto &oe = *std::get_if<OrElseStmt>(&s.data);
                collect(*oe.primaryStmt, oe.primaryStmt->kind == StmtKind::Declaration || oe.primaryStmt->kind == StmtKind::Unpack, names);
                if (whole)
                    body(oe.fallbackBody, Names::Bridged);
                break;
            }
            case StmtKind::Global:
                for (const auto &n : std::get_if<GlobalStmt>(&s.data)->names)
                    if (names == Names::Again)
                        markBridged(n.nameId);
                    else if (const Found g = whole ? globalNamed(n.nameId) : Found(); whole && g.state != Found::Missing)
                        declare(n.nameId, g.code, g.type, g.uniform, g.constant, names == Names::Bridged);
                break;
            default:
                break;
            }
        }

        void markDeclared(uint32_t nameId)
        {
            if (const uint32_t at = slot(nameId))
            {
                Var &v = vars_[at - 1];
                v.declared = true;
                if (!v.sure)
                    sure_.push_back(at - 1);
                v.sure = true;
            }
        }

        // `global` has run: the variable is one of the function, also where a block inside it has one of that name.
        void markBridged(uint32_t nameId)
        {
            for (uint32_t at = decl_ ? slot(nameId) : 0; at != 0; at = vars_[at - 1].previous)
                if (vars_[at - 1].scope == 1)
                    vars_[at - 1].declared = true;
        }

        static Found found(const Var &v)
        {
            Found f;
            f.state = Found::Certain;
            f.uniform = v.uniform;
            f.constant = v.constant;
            f.code = v.code;
            f.type = v.type;
            f.type.constant = v.constant;
            return f;
        }

        Found inTable(bc::VarTable &vars, uint32_t nameId) const
        {
            Found f;
            const bc::Reg *reg = vars.find(nameId);
            if (!reg || !(reg->meta() & bc::kMetaDeclared))
            {
                f.state = Found::Missing;
                return f;
            }
            f.state = Found::Certain;
            f.uniform = true;
            f.constant = (reg->meta() & bc::kMetaConst) != 0;
            f.code = reg->meta() >> bc::kMetaTypeShift;
            f.type = ofCode(f.code);
            if (reg->meta() & bc::kMetaLoose)
                f.type.kinds |= kEmptyKind;
            f.type.constant = f.constant;
            return f;
        }

        // The variable of the top level that `global` names in a function.
        Found globalNamed(uint32_t nameId) const
        {
            if (nameId < topSlots_.size() && topSlots_[nameId] != 0)
                return found(vars_[topSlots_[nameId] - 1]);
            const Found f = inTable(topVars_, nameId);
            return f.state == Found::Missing && !varsKnown_ ? Found() : f;
        }

        Found resolve(uint32_t nameId)
        {
            const uint32_t with = scopes_.back().with, at = slot(nameId);
            if (at != 0)
            {
                // A handler or a `with` block has names of its own, and before one of them is declared, or where its declaration
                // may not have run, the name can stand for what is outside.
                const Var &v = vars_[at - 1];
                if (v.scope < with || (!v.sure && v.scope > 1 && (v.declared || v.previous != 0)))
                    return Found();
                if (v.declared)
                    return found(v);
            }
            if (with == 0 && !decl_ && !fieldDefault_)
            {
                const Found f = inTable(topVars_, nameId);
                if (f.state == Found::Certain)
                    return f;
            }
            Found f;
            f.state = with != 0 ? Found::Unknown : Found::Missing;
            return f;
        }

        Interpreter::NameContext context(uint32_t nameId) const
        {
            Interpreter::NameContext c;
            c.isGlobal = decl_ && globalNamed(nameId).state == Found::Certain;
            c.isFunction = in_.findUser(nameId) != nullptr;
            c.isPure = decl_ && decl_->isPure;
            c.fieldDefault = fieldDefault_;
            c.method = decl_ ? owner_ : nullptr;
            in_.modulesOf(c, topVars_, nameId);
            return c;
        }

        // Whether a name that nothing declares has not been reported yet for this code.
        bool firstTime(uint32_t nameId)
        {
            if (problems_.size() >= kMostProblems)
                return guards_ == 0;
            if (guards_ > 0 || std::find(toldNames_.begin(), toldNames_.end(), nameId) != toldNames_.end())
                return false;
            toldNames_.push_back(nameId);
            return true;
        }

        // ---- a function ------------------------------------------------------------------------------------------------

        void enterCode(const FunctionDecl *decl, const ClassInfo *owner)
        {
            decl_ = decl;
            owner_ = owner;
            fieldDefault_ = !decl;
            returnsValue_ = mayNotEnd_ = false;
            loopDepth_ = 0;
            toldNames_.clear();
            openScope(false);
        }

        CUFF_COLD void function(const FunctionDecl &decl, const ClassInfo *owner)
        {
            enterCode(&decl, owner);
            const bool typed = !noClass(decl.returnType) && decl.returnType.kind != TypeKind::Any && decl.returnType.kind != TypeKind::Empty;
            for (size_t k = 0; k < decl.params.size(); ++k)
            {
                const TypeSpec &type = decl.paramTypes[k];
                const bool unknown = noClass(type);
                if (const Expr *fallback = decl.paramDefaults[k].get())
                {
                    const Type value = expression(*fallback);
                    if (!unknown && !mayStore(bc::typeCode(type), value))
                        report(nullptr, [&] { Interpreter::throwParamTypeMismatch(decl.name, decl, k, sample(value), startOf(*fallback)); });
                }
                declare(decl.paramIds[k], type, false, false);
                markDeclared(decl.paramIds[k]);
            }
            block(decl.body);
            if (typed && !returnsValue_ && !mayNotEnd_)
                report(nullptr, [&] { Interpreter::throwReturnMismatch(decl, nullptr, decl.nameLoc); });
            closeScope();
        }

        // The default values of a class's fields, which see no variables, and its methods.
        CUFF_COLD void classBody(const ClassDecl &decl)
        {
            const ClassInfo *cls = in_.findClass(decl.nameId);
            const FunctionDecl *const outerDecl = decl_;
            slots_.swap(topSlots_);
            std::vector<Scope> outer;
            outer.swap(scopes_);
            enterCode(nullptr, nullptr);
            for (const FieldDecl &f : decl.fields)
                store(nullptr, f.type, expression(*f.defaultValue), f.name, f.loc, "field");
            closeScope();
            scopes_.swap(outer);
            slots_.swap(topSlots_);
            fieldDefault_ = false;
            decl_ = outerDecl;
            toldNames_.clear();
            for (const auto &m : decl.methods)
                functions_.push_back(Queued{&m->apart<FunctionDecl>(), cls});
        }

        // ---- statements ------------------------------------------------------------------------------------------------

        // The statements of a scope that has just been opened.
        void block(const Body &body)
        {
            for (const auto &s : body)
                collect(*s, false);
            statements(body);
        }

        void statements(const Body &body)
        {
            for (const auto &s : body)
                statement(*s);
        }

        CUFF_COLD void statement(const Stmt &s)
        {
            if (tooDeep())
                return;
            switch (s.kind)
            {
            case StmtKind::Declaration:
            {
                const auto &d = *std::get_if<DeclarationStmt>(&s.data);
                noClass(d.type, &d); // before `Name()` on the right, which is the same mistake
                declared(d, expression(*d.value));
                break;
            }
            case StmtKind::Unpack:
                unpacked(*std::get_if<UnpackStmt>(&s.data));
                break;
            case StmtKind::Assign:
                assignment(*std::get_if<AssignStmt>(&s.data));
                break;
            case StmtKind::CollectionOp:
                collectionOp(*std::get_if<CollectionOpStmt>(&s.data));
                break;
            case StmtKind::Global:
            {
                const auto &g = *std::get_if<GlobalStmt>(&s.data);
                const bool inFunction = decl_, isPure = decl_ && decl_->isPure;
                if (!inFunction || isPure)
                    report(&g, [&] { Interpreter::globalCheck(inFunction, isPure, g); });
                for (const auto &n : g.names)
                    markBridged(n.nameId);
                break;
            }
            case StmtKind::FunctionDecl:
            {
                const auto &decl = s.apart<FunctionDecl>();
                if (decl_)
                    report(&decl, [&] { Interpreter::throwNestedFunction(decl); });
                else
                    functions_.push_back(Queued{&decl, nullptr});
                break;
            }
            case StmtKind::ClassDecl:
                classBody(s.apart<ClassDecl>());
                break;
            case StmtKind::IfStmt:
                for (const auto &branch : std::get_if<IfStmt>(&s.data)->branches)
                {
                    if (branch.condition)
                        expression(*branch.condition);
                    maybe(branch.body, sure_.size());
                }
                break;
            case StmtKind::LoopStmt:
                loop(s.apart<LoopStmt>());
                break;
            case StmtKind::WithStmt:
            {
                const auto &w = *std::get_if<WithStmt>(&s.data);
                const Type object = expression(*w.object);
                if (!(object.kinds & kObjectKind))
                    report(&w, [&] { Interpreter::throwWithNeedsObject(sample(object), w); });
                withTypes_.push_back(object.kinds & kObjectKind ? object : Type()); // one report is enough
                openScope(true);
                block(w.body);
                closeScope();
                withTypes_.pop_back();
                break;
            }
            case StmtKind::StopStmt:
                if (loopDepth_ == 0)
                    report(nullptr, [&] { Interpreter::throwOutsideOf(ErrorCode::StopOutsideLoop, Interpreter::kStopOutsideLoop, std::get_if<StopStmt>(&s.data)->loc); },
                           nullptr, true);
                break;
            case StmtKind::SkipStmt:
                if (loopDepth_ == 0)
                    report(nullptr, [&] { Interpreter::throwOutsideOf(ErrorCode::StopOutsideLoop, Interpreter::kSkipOutsideLoop, std::get_if<SkipStmt>(&s.data)->loc); },
                           nullptr, true);
                break;
            case StmtKind::ReturnStmt:
                returned(*std::get_if<ReturnStmt>(&s.data));
                break;
            case StmtKind::FailStmt:
            {
                const auto &f = *std::get_if<FailStmt>(&s.data);
                const Type value = expression(*f.value);
                mayNotEnd_ = true;
                if (!(value.kinds & kStrKind) && !mayStore(bc::kClassTypeBase + in_.errorClass_->nameId, value))
                    report(&f, [&] { in_.failWith(sample(value), f); });
                break;
            }
            case StmtKind::AwaitStmt:
                awaited(*std::get_if<AwaitStmt>(&s.data)->expr);
                break;
            case StmtKind::UseStmt:
            {
                const auto &use = *std::get_if<UseStmt>(&s.data);
                for (const auto &lib : use.dlcs)
                    if (!dlcInBuild(lib.name.c_str()))
                        report(&use, [&]
                               {
                                   NativeTable none;
                                   registerDLC(lib.name, none, lib.loc);
                               });
                mayNotEnd_ = mayNotEnd_ || !use.isDLC;
                break;
            }
            case StmtKind::ExprStmt:
                expression(*std::get_if<ExprStmt>(&s.data)->expr);
                break;
            case StmtKind::OrElse:
                orElse(*std::get_if<OrElseStmt>(&s.data));
                break;
            }
        }

        void declared(const DeclarationStmt &d, const Type &value)
        {
            if (d.isConstant && !Interpreter::isValidConstantName(d.name))
                report(&d, [&] { Interpreter::throwConstantName(d.name, d.nameLoc); });
            store(&d, d.type, value, d.name, d.nameLoc, "variable");
            markDeclared(d.nameId);
        }

        // `[TYPE NAME, ...] = value`. Of a list that is written there, the items are known.
        CUFF_COLD void unpacked(const UnpackStmt &u)
        {
            for (const DeclarationStmt &d : u.names)
                noClass(d.type, &d);
            const auto *list = std::get_if<ListLiteral>(&u.value->data);
            std::vector<Type> items(u.names.size());
            if (list && list->elements.size() == items.size())
                for (size_t k = 0; k < items.size(); ++k)
                    items[k] = expression(*list->elements[k]);
            else if (const Type value = expression(*u.value); list || !(value.kinds & kListKind))
                report(&u, [&]
                       {
                           const Value v = sample(value);
                           if (list)
                               v.asList()->items.resize(list->elements.size());
                           Interpreter::throwNotInParts(u.names, v, startOf(*u.value));
                       });
            for (size_t k = 0; k < items.size(); ++k)
                declared(u.names[k], items[k]);
        }

        CUFF_COLD void orElse(const OrElseStmt &oe)
        {
            // An error the check knows of is one that the engine raises: an object of the class Error itself.
            const TypeSpec &type = oe.errorType;
            const Type error = objectOf(in_.errorClass_.get(), true);
            const bool takesAll = oe.errorName.empty() || (hasClass(type) && mayStore(bc::typeCode(type), error));
            guards_ += takesAll;
            statement(*oe.primaryStmt);
            guards_ -= takesAll;

            openScope(false);
            if (!oe.errorName.empty())
            {
                store(nullptr, type, objectOf(in_.errorClass_.get(), false), oe.errorName, type.loc, "error");
                declare(oe.errorNameId, type, false, false);
                markDeclared(oe.errorNameId);
            }
            block(oe.fallbackBody);
            closeScope();
        }

        CUFF_COLD void loop(const LoopStmt &l)
        {
            bc::Reg cells[4];
            const size_t from = sure_.size();
            switch (l.kind)
            {
            case LoopStmt::LoopKind::While:
                expression(*l.condition);
                mayNotEnd_ = true;
                break;
            case LoopStmt::LoopKind::Repeat:
            {
                const Type start = expression(*l.repeatStart);
                const Type end = expression(*l.repeatEnd);
                const Type step = l.repeatStep ? expression(*l.repeatStep) : of(kNumberKind);
                if (!(start.kinds & end.kinds & step.kinds & kNumberKind))
                    report(&l, [&]
                           {
                               cells[0].v = sample(start.kinds & kNumberKind ? of(kNumberKind) : start);
                               cells[1].v = sample(end.kinds & kNumberKind ? of(kNumberKind) : end);
                               cells[2].v = sample(step.kinds & kNumberKind ? of(kNumberKind) : step);
                               in_.forPrepare(cells, l);
                           });
                store(&l, l.varType, of(kNumberKind), l.repeatVar, l.varType.loc, "loop variable");
                markDeclared(l.repeatVarId);
                break;
            }
            case LoopStmt::LoopKind::Each:
            {
                const Type collection = expression(*l.collection);
                const bool parts = !l.names.empty();
                if (!(collection.kinds & (parts ? kListKind | kMapKind : kListKind | kMapKind | kStrKind)) ||
                    (parts && l.names.size() != 2 && collection.kinds == kMapKind))
                    report(&l, [&] { in_.eachPrepare(cells, sample(collection), l); });
                // The values that the variables will have are not known, nor whether there is one.
                for (const DeclarationStmt &d : l.names)
                {
                    noClass(d.type);
                    markDeclared(d.nameId);
                }
                if (!parts)
                {
                    noClass(l.varType);
                    markDeclared(l.repeatVarId);
                }
                break;
            }
            }
            // The names of a loop inside this one are among those of its body.
            ++loopDepth_;
            if (scopes_.back().loops++ == 0)
                for (const auto &s : l.body)
                    collect(*s, false, Names::Again);
            maybe(l.body, from);
            --scopes_.back().loops;
            --loopDepth_;
        }

        CUFF_COLD void returned(const ReturnStmt &r)
        {
            const Type value = r.value ? expression(*r.value) : of(kEmptyKind);
            if (!decl_)
            {
                if (r.value)
                    report(&r, [&] { Interpreter::throwReturnValueOutsideFunction(r.loc); });
                else
                    report(nullptr, [&] { Interpreter::throwOutsideOf(ErrorCode::ReturnOutsideFunction, Interpreter::kReturnOutsideFunction, r.loc); }, nullptr, true);
                return;
            }
            returnsValue_ = returnsValue_ || r.value;
            if (!mayStore(bc::typeCode(decl_->returnType), value))
                report(&r, [&]
                       {
                           const Value v = sample(value);
                           Interpreter::throwReturnMismatch(*decl_, r.value ? &v : nullptr, r.value ? startOf(*r.value) : r.loc);
                       });
        }

        // ---- places ----------------------------------------------------------------------------------------------------

        // Whether a place starts at a member of the innermost `with` object for certain: `.name`, or the name of a field that
        // no variable of the block hides.
        bool startsInWith(const Place &pl)
        {
            if (pl.root != Place::Root::Name)
                return pl.root == Place::Root::With;
            const uint32_t with = scopes_.back().with, at = slot(pl.nameId);
            if (with == 0 || (at != 0 && vars_[at - 1].scope >= with))
                return false;
            const Type &object = withTypes_.back();
            const ClassInfo::Field *f = object.kinds == kObjectKind && object.cls ? object.cls->findField(pl.nameId) : nullptr;
            return f && !f->isPrivate;
        }

        // Reports a change to something that belongs to a constant, when it is of one of the kinds that can be changed so. False
        // when it is not certain to be the mistake that the run finds first.
        bool constantValue(const void *node, const Type &holder, Kinds kinds, const SourceLocation &loc)
        {
            if (!holder.constant || (holder.kinds & ~kinds) != 0)
                return false;
            report(node, [&] { Interpreter::throwConstantValue(sample(holder), loc); });
            return true;
        }

        // What stands at a place, up to its step number `count`; the last step is left to the caller. `loc` is the
        // statement's.
        CUFF_COLD Type placeUpTo(const Place &pl, size_t count, bool collection, const void *stmt, const SourceLocation &loc, Found &root)
        {
            Type at;
            bool field = pl.root != Place::Root::Name;
            if (pl.root == Place::Root::Self)
                at = objectOf(owner_, false);
            else if (startsInWith(pl))
                at = member(nullptr, withTypes_.empty() ? Type() : withTypes_.back(), pl.nameId, pl.name, pl.loc);
            else
            {
                root = resolve(pl.nameId);
                at = root.type;
                if (root.state == Found::Missing && firstTime(pl.nameId))
                    report(Interpreter::guardOf(stmt), [&]
                           {
                               if (!collection)
                                   Interpreter::throwUndefinedTarget(context(pl.nameId), pl);
                               Interpreter::throwUndefinedVariable(context(pl.nameId), pl.nameId, pl.name, pl.loc);
                           });
                if (root.constant)
                    report(Interpreter::guardOf(stmt), [&] { Interpreter::throwConstantChange(pl.name, loc); });
            }
            for (size_t k = 0; k < pl.steps.size(); ++k)
            {
                const PlaceStep &s = pl.steps[k];
                field = field || !s.isIndex;
                if (k < count)
                    at = s.isIndex ? item(nullptr, at, indexOf(s), s.loc, s.index.get()) : member(nullptr, at, s.nameId, s.name, s.loc);
            }
            if (field && decl_ && decl_->isPure)
                report(Interpreter::guardOf(stmt), [&] { Interpreter::throwPureFieldWrite(loc); });
            return at;
        }

        // The type of an index of a place, kept for where `place += value` reads the place.
        Type indexOf(const PlaceStep &s)
        {
            const Type index = expression(*s.index);
            again_.emplace_back(s.index.get(), index);
            return index;
        }

        CUFF_COLD void assignment(const AssignStmt &a)
        {
            const Place &pl = a.target;
            Found root;
            const size_t before = pl.steps.empty() ? 0 : pl.steps.size() - 1;
            again_.clear();
            const Type holder = placeUpTo(pl, before, false, &a, a.loc, root);
            const size_t told = problems_.size() + moreProblems_;
            const Type early = a.compound && before < pl.steps.size() && pl.steps[before].isIndex ? indexOf(pl.steps[before]) : Type();
            const Type value = expression(*a.value);
            if (a.compound && problems_.size() + moreProblems_ > told) // it ends there, and writes nothing
                return;
            if (pl.steps.empty())
            {
                if (startsInWith(pl))
                {
                    const Type object = withTypes_.empty() ? Type() : withTypes_.back();
                    assignField(nullptr, object, pl.nameId, pl.loc, value);
                    constantValue(nullptr, object, kObjectKind, pl.loc);
                }
                else if (root.state == Found::Certain && root.uniform && !mayStore(root.code, value))
                    report(&a, [&] { in_.throwAssignedMismatch(root.code, sample(value), pl.name, pl.loc); });
                return;
            }
            const PlaceStep &last = pl.steps.back();
            if (last.isIndex)
            {
                const Type index = a.compound ? early : expression(*last.index);
                const bool fits = ((holder.kinds & kListKind) && (index.kinds & kNumberKind)) || ((holder.kinds & kMapKind) && (index.kinds & kStrKind));
                if (!root.constant && !constantValue(&last, holder, kListKind | kMapKind, last.loc) && !fits)
                    report(&last, [&] { in_.writeIndex(sample(holder), sample(index), Value(), last.loc, last.index.get()); });
                return;
            }
            member(&last, holder, last.nameId, last.name, last.loc);
            assignField(&last, holder, last.nameId, last.loc, value);
            if (!root.constant)
                constantValue(&last, holder, kObjectKind, last.loc);
        }

        // The type of a field that is assigned to, once `member` has said whether there is one.
        void assignField(const void *node, const Type &object, uint32_t nameId, const SourceLocation &loc, const Type &value)
        {
            const ClassInfo::Field *f = object.kinds == kObjectKind && object.cls ? object.cls->findField(nameId) : nullptr;
            if (f && !mayStore(bc::typeCode(f->decl->type), value) && hasClass(f->decl->type))
                report(node, [&] { Interpreter::throwDeclarationMismatch(f->decl->type.name(), sample(value), f->name, loc, "field"); });
        }

        CUFF_COLD void collectionOp(const CollectionOpStmt &co)
        {
            Found root;
            const Type target = placeUpTo(co.target, co.target.steps.size(), true, &co, co.loc, root);
            const Type value = expression(*co.value);
            const bool list = (target.kinds & kListKind) && (!co.atPosition || (value.kinds & kNumberKind));
            const bool map = (target.kinds & kMapKind) && co.opKind == CollectionOpStmt::OpKind::Remove && !co.atPosition && (value.kinds & kStrKind);
            const Kinds changed = co.opKind == CollectionOpStmt::OpKind::Add ? kListKind : static_cast<Kinds>(kListKind | kMapKind);
            if (!root.constant && !constantValue(&co, target, changed, co.loc) && !list && !map)
                report(&co, [&]
                       {
                           Value held = sample(target);
                           in_.applyCollectionOp(co, held, sample(value));
                       });
        }

        // ---- expressions -----------------------------------------------------------------------------------------------

        // A chain that leans to the left is as tall as it is long, so it is followed in a loop (see bc::Compiler::gen).
        Type expression(const Expr &e)
        {
            const Expr *first = leftOperand(e);
            if (!first)
                return leaf(e);
            if (tooDeep())
                return Type();
            if (!leftOperand(*first))
                return step(e, leaf(*first));
            std::vector<const Expr *> chain;
            const Expr *node = &e;
            while (const Expr *next = leftOperand(*node))
            {
                chain.push_back(node);
                node = next;
            }
            Type t = leaf(*node);
            for (size_t k = chain.size(); k-- > 0;)
                t = step(*chain[k], t);
            return t;
        }

        CUFF_COLD Type leaf(const Expr &e)
        {
            if (tooDeep())
                return Type();
            switch (e.kind)
            {
            case ExprKind::Number:
                return of(kNumberKind);
            case ExprKind::String:
                return of(kStrKind);
            case ExprKind::Bool:
                return of(kBooleanKind);
            case ExprKind::Empty:
                return of(kEmptyKind);
            case ExprKind::Pattern:
                return of(kPatternKind);
            case ExprKind::Self:
                return objectOf(owner_, false);
            case ExprKind::Identifier:
            {
                const auto &id = *std::get_if<IdentifierExpr>(&e.data);
                const Found f = resolve(id.nameId);
                if (f.state == Found::Missing && firstTime(id.nameId))
                    report(&id, [&] { Interpreter::throwUndefinedVariable(context(id.nameId), id.nameId, id.name, id.loc); });
                return f.type;
            }
            case ExprKind::List:
                for (const auto &element : std::get_if<ListLiteral>(&e.data)->elements)
                    expression(*element);
                return of(kListKind);
            case ExprKind::Map:
            {
                const auto &map = *std::get_if<MapLiteral>(&e.data);
                for (const auto &pair : map.pairs)
                {
                    if (const auto *bare = std::get_if<IdentifierExpr>(&pair.key->data);
                        bare && resolve(bare->nameId).state == Found::Missing && firstTime(bare->nameId))
                        report(bare, [&]
                               {
                                   throw UndefinedVariableError("undefined variable '" + bare->name + "'", bare->loc,
                                                                "the keys of a map are strings: `{\"" + bare->name + "\": ...}`");
                               });
                    if (!(expression(*pair.key).kinds & kStrKind))
                        report(nullptr, [&] { Interpreter::throwMapKey(map.loc); });
                    expression(*pair.value);
                }
                return of(kMapKind);
            }
            case ExprKind::FString:
                for (const auto &segment : std::get_if<FStringExpr>(&e.data)->segments)
                    if (segment.isExpression)
                        shown(expression(*segment.expr));
                return of(kStrKind);
            case ExprKind::UnaryOp:
            {
                const auto &u = *std::get_if<UnaryOp>(&e.data);
                const Type operand = expression(*u.operand);
                if (u.op == UnOp::Not)
                    return of(kBooleanKind);
                if (!(operand.kinds & kNumberKind))
                    report(&u, [&] { Interpreter::throwNegate(sample(operand), u); });
                return of(kNumberKind);
            }
            case ExprKind::FunctionCall:
            {
                const auto &call = *std::get_if<FunctionCall>(&e.data);
                return functionCall(call, nullptr);
            }
            case ExprKind::SuperCall:
                return superCall(*std::get_if<SuperCall>(&e.data), nullptr);
            case ExprKind::Member: // `.name`
            {
                const auto &m = *std::get_if<MemberAccess>(&e.data);
                if (m.target)
                    return moduleVariable(m);
                return member(&m, withTypes_.empty() ? Type() : withTypes_.back(), m.nameId, m.name, m.loc);
            }
            case ExprKind::MethodCall:
                return methodCall(*std::get_if<MethodCall>(&e.data), withTypes_.empty() ? Type() : withTypes_.back(), nullptr);
            case ExprKind::Await:
                return awaited(*std::get_if<AwaitExpr>(&e.data));
            case ExprKind::Again:
                for (const auto &known : again_)
                    if (known.first == std::get_if<AgainExpr>(&e.data)->of)
                        return known.second;
                return Type();
            default:
                return Type();
            }
        }

        // One node of a chain, with the type of its first operand.
        CUFF_COLD Type step(const Expr &e, const Type &left)
        {
            switch (e.kind)
            {
            case ExprKind::BinaryOp:
            {
                const auto &b = *std::get_if<BinaryOp>(&e.data);
                return binary(b, left, expression(*b.right));
            }
            case ExprKind::IndexAccess:
            {
                const auto &access = *std::get_if<IndexAccess>(&e.data);
                return item(&access, left, expression(*access.index), access.loc, access.index.get());
            }
            case ExprKind::SliceAccess:
            {
                const auto &s = *std::get_if<SliceAccess>(&e.data);
                const Type start = expression(*s.start), end = expression(*s.end);
                const Kinds both = static_cast<Kinds>(left.kinds & (kListKind | kStrKind));
                if (!both || !(start.kinds & end.kinds & kNumberKind))
                    report(&s, [&]
                           {
                               in_.sliceInto(sample(both ? of(both) : left), sample(start.kinds & kNumberKind ? of(kNumberKind) : start),
                                             sample(end.kinds & kNumberKind ? of(kNumberKind) : end), s.loc, s.start.get(), s.end.get());
                           });
                return of(both ? both : static_cast<Kinds>(kListKind | kStrKind));
            }
            case ExprKind::Member:
            {
                const auto &m = *std::get_if<MemberAccess>(&e.data);
                return member(&m, left, m.nameId, m.name, m.loc);
            }
            case ExprKind::MethodCall:
                return methodCall(*std::get_if<MethodCall>(&e.data), left, nullptr);
            default:
            {
                const auto &isa = *std::get_if<IsaExpr>(&e.data);
                if (!in_.findClass(isa.classNameId) && known())
                    report(&isa, [&] { Interpreter::throwUnknownClass(isa.className, isa.classLoc); });
                return of(kBooleanKind);
            }
            }
        }

        CUFF_COLD Type binary(const BinaryOp &b, const Type &l, const Type &r)
        {
            Kinds fits = kAnyKind;
            Kinds result = kBooleanKind;
            switch (b.op)
            {
            case BinOp::Add:
                fits = static_cast<Kinds>(l.kinds & r.kinds & (kNumberKind | kStrKind | kListKind));
                result = fits ? fits : static_cast<Kinds>(kNumberKind | kStrKind | kListKind);
                break;
            case BinOp::Sub:
            case BinOp::Mul:
            case BinOp::Div:
            case BinOp::Mod:
            case BinOp::Pow:
                fits = static_cast<Kinds>(l.kinds & r.kinds & kNumberKind);
                result = kNumberKind;
                break;
            case BinOp::Greater:
            case BinOp::Less:
            case BinOp::GreaterEq:
            case BinOp::LessEq:
                fits = static_cast<Kinds>(l.kinds & r.kinds & (kNumberKind | kStrKind));
                break;
            case BinOp::Matches:
                fits = (l.kinds & kStrKind) && (r.kinds & kPatternKind) ? kAnyKind : 0;
                break;
            case BinOp::And:
            case BinOp::Or:
            case BinOp::Is:
            case BinOp::IsNot:
                break;
            }
            if (!fits)
                report(&b, [&] { in_.evalBinaryOpSlow(b, sample(l), sample(r)); });
            return of(result);
        }

        // target[index]
        CUFF_COLD Type item(const void *node, const Type &target, const Type &index, const SourceLocation &loc, const Expr *at)
        {
            const bool list = (target.kinds & kListKind) && (index.kinds & kNumberKind);
            const bool map = (target.kinds & kMapKind) && (index.kinds & kStrKind);
            const bool text = ((target.kinds & (kStrKind | kMatchKind)) && (index.kinds & kNumberKind)) || ((target.kinds & kMatchKind) && (index.kinds & kStrKind));
            if (!list && !map && !text)
                report(node, [&] { in_.indexInto(sample(target), sample(index), loc, at); });
            Type t = text && !list && !map ? of(kStrKind) : Type();
            t.constant = target.constant;
            return t;
        }

        // object.name
        CUFF_COLD Type member(const void *node, const Type &object, uint32_t nameId, const std::string &name, const SourceLocation &loc)
        {
            if (!(object.kinds & kObjectKind))
            {
                report(node, [&] { Interpreter::throwNotAnObject(name, sample(object), loc); });
                return Type();
            }
            if (object.kinds != kObjectKind || !object.cls)
                return Type();
            const ClassInfo &cls = *object.cls;
            if (const ClassInfo::Field *f = cls.findField(nameId))
            {
                if (f->isPrivate && f->declaredIn != owner_)
                    report(node, [&] { Interpreter::throwPrivate(*f->declaredIn, name, "field", loc); });
                Type t = ofCode(bc::typeCode(f->decl->type));
                t.constant = object.constant;
                return t;
            }
            if (cls.findMethod(nameId) || closed(object))
                report(node, [&] { Interpreter::throwNoField(cls, name, nameId, loc); });
            return Type();
        }

        // `module.name`. What a module has is certain once it has run to its end.
        CUFF_COLD Type moduleVariable(const MemberAccess &m)
        {
            const IdentifierExpr &name = *moduleOf(m);
            if (name.inWith) // it can be a member of the object
                return Type();
            const bool isPure = decl_ && decl_->isPure;
            const bc::VarTable::Module *from = topVars_.module(name.nameId);
            const bool settled = from && !from->ambiguous && from->vars && from->vars->complete;
            const Found f = settled ? inTable(*from->vars, m.nameId) : Found();
            if (isPure || (from && from->ambiguous) || f.state == Found::Missing)
                report(&m, [&] { in_.throwNoModuleVariable(from, isPure, m); });
            return f.type;
        }

        // ---- calls -----------------------------------------------------------------------------------------------------

        // Where a call is written.
        struct Site
        {
            const void *node; // the `await`, or else the call
            const SourceLocation &loc;
            bool awaited;
        };

        // The types of the arguments go onto `arguments_`; this gives where they start.
        size_t argumentTypes(const Exprs &args)
        {
            for (const auto &a : args)
            {
                const Type t = expression(*a);
                arguments_.push_back(t);
            }
            return arguments_.size() - args.size();
        }

        // A call of a function or a method of the program with the arguments from `base` on.
        // `pure`: it was found to be fit for a pure function already.
        CUFF_COLD Type invoke(const Site &at, const FunctionDecl &decl, const std::string &name, const Exprs &args, size_t base, bool pure = false)
        {
            const size_t count = args.size();
            if (at.awaited && !decl.isAsync)
                report(at.node, [&] { Interpreter::throwAwaitOnNonAsync(name, at.loc); });
            else if (decl_ && decl_->isPure && !decl.isPure && !pure)
                report(at.node, [&] { Interpreter::throwPureImpureCall(name, at.loc); });
            else if (count < decl.requiredParams || count > decl.params.size())
                report(at.node, [&] { Interpreter::throwArgumentCount(name, decl, count, at.loc); });
            else
                for (size_t k = 0; k < count; ++k)
                    if (hasClass(decl.paramTypes[k]) && !mayStore(bc::typeCode(decl.paramTypes[k]), arguments_[base + k]))
                        report(at.node, [&] { Interpreter::throwParamTypeMismatch(name, decl, k, sample(arguments_[base + k]), at.loc); }, &args);
            return decl.isAsync && !at.awaited ? objectOf(in_.taskClass_.get(), true) : ofCode(bc::typeCode(decl.returnType));
        }

        Type functionCall(const FunctionCall &call, const AwaitExpr *aw)
        {
            const size_t base = argumentTypes(call.args);
            const Type result = namedCall(aw ? Site{aw, aw->loc, true} : Site{&call, call.loc, false}, call, base);
            arguments_.resize(base);
            return result;
        }

        CUFF_COLD Type namedCall(const Site &at, const FunctionCall &call, size_t base)
        {
            const uint32_t id = call.functionNameId;
            const std::string &name = call.functionName;
            const Signature *signature = signatureOf(name.c_str());
            const FunctionDecl *user = in_.findUser(id);
            const bool inWith = scopes_.back().with != 0; // it may be a method of the object
            mayNotEnd_ = mayNotEnd_ || inWith || user || !signature || name == "exit" || name == "assert";
            if (inWith)
                return Type();
            if (user)
                return in_.functionsLoadModules_ || in_.blockFunctions_.count(id) ? Type() : invoke(at, *user, name, call.args, base);
            if (in_.blockFunctions_.count(id))
                return Type();
            if (const ClassInfo *cls = in_.findClass(id))
                return cls->abandoned ? Type() : construct(at, *cls, call, base);
            if (in_.hostNatives_.count(name))
                signature = nullptr;
            const bool there = in_.natives_.count(name) != 0;
            if (there || (signature && in_.usedLibraries_.count(signature->library)))
                return signature ? library(at, *signature, call.args, base, 0) : Type();
            if (known() && firstTime(id))
                report(at.node, [&]
                       {
                           const Found variable = resolve(id);
                           if (variable.state == Found::Certain)
                               Interpreter::throwNotCallable(name, sample(variable.type), at.loc);
                           Interpreter::throwUndefinedFunction(name, at.loc, decl_ ? owner_ : nullptr);
                       });
            return Type();
        }

        CUFF_COLD Type construct(const Site &at, const ClassInfo &cls, const FunctionCall &call, size_t base)
        {
            if (at.awaited)
                report(at.node, [&] { Interpreter::throwAwaitOnNonAsync(cls.name, at.loc); });
            else if (!cls.init)
            {
                if (!call.args.empty())
                    report(at.node, [&] { Interpreter::throwNoInit(cls, call.args.size(), at.loc); });
            }
            else if (cls.init->decl->isPrivate && cls.init->owner != owner_)
                report(at.node, [&] { Interpreter::throwPrivate(*cls.init->owner, "init", "constructor", at.loc); });
            else if (decl_ && decl_->isPure && !Interpreter::isPureInit(*cls.init))
                report(at.node, [&] { Interpreter::throwPureInit(cls, at.loc); });
            else
                invoke(at, *cls.init->decl, cls.name, call.args, base, true);
            return objectOf(&cls, true);
        }

        // The text of an object can come from a `to_str` of the program, which may fail or end the program.
        void shown(const Type &t) { mayNotEnd_ = mayNotEnd_ || (t.kinds & (kObjectKind | kListKind | kMapKind)); }

        // A call of a library function with the arguments from `base` on. With `hidden` being 1 it is written as a method: the
        // first of them is the value before the dot, which is not in `args`.
        CUFF_COLD Type library(const Site &site, const Signature &s, const Exprs &args, size_t base, size_t hidden)
        {
            const size_t count = arguments_.size() - base;
            for (size_t k = 0; k < count; ++k)
                shown(arguments_[base + k]);
            SignatureReader word(s);
            const Kinds result = word.kinds;
            size_t least = 0, most = 0, wrong = count;
            Kinds wanted = 0;
            bool endless = false;
            while (word.next())
            {
                endless = word.repeated;
                if (!endless)
                {
                    ++most;
                    least += word.optional ? 0 : 1;
                }
                for (size_t k = endless ? most : most - 1; k < (endless ? count : std::min(count, most)); ++k)
                    if (wrong == count && !(arguments_[base + k].kinds & word.kinds))
                    {
                        wrong = k;
                        wanted = word.kinds;
                    }
            }
            if (count < least || (count > most && !endless))
                report(site.node, [&]
                       {
                           if (endless)
                               throw ArgumentError(std::string(s.name) + "() expects at least " + std::to_string(least - hidden) + " argument(s), got " +
                                                       std::to_string(count - hidden),
                                                   site.loc);
                           throwArgCount(s.name, count - hidden, least - hidden, most - hidden, site.loc);
                       });
            else if (wrong < count)
                report(site.node, [&]
                       {
                           const SourceLocation &at = wrong < hidden ? site.loc : startOf(*args[wrong - hidden]);
                           throw TypeError(std::string(s.name) + "() expects " + (wrong < hidden ? std::string("the value before the dot") : "argument " + std::to_string(wrong + 1 - hidden)) +
                                               " to be " + kindNames(wanted) + ", got " + typeNameOf(sample(arguments_[base + wrong])),
                                           at);
                       });
            else if (std::strcmp(s.name, "copy") == 0)
            {
                Type t = arguments_[base];
                t.kinds &= result;
                t.constant = false;
                return t;
            }
            return of(result);
        }

        // "a number", "a str or a list", "a number, a boolean or a str"
        CUFF_COLD static std::string kindNames(Kinds kinds)
        {
            std::vector<std::string> names;
            for (unsigned k = 0; k <= static_cast<unsigned>(ValueType::Object); ++k)
                if (kinds & (1u << k))
                    names.push_back((static_cast<ValueType>(k) == ValueType::Empty ? "" : static_cast<ValueType>(k) == ValueType::Object ? "an " : "a ") +
                                    valueTypeName(static_cast<ValueType>(k)));
            std::string out;
            for (size_t k = 0; k < names.size(); ++k)
                out += (k == 0 ? "" : k + 1 == names.size() ? " or " : ", ") + names[k];
            return out;
        }

        // receiver.name(...)
        Type methodCall(const MethodCall &call, const Type &receiver, const AwaitExpr *aw)
        {
            arguments_.push_back(receiver);
            const size_t base = argumentTypes(call.args);
            const Type result = methodOf(Site{aw ? static_cast<const void *>(aw) : &call, call.loc, aw != nullptr}, call, receiver, base);
            arguments_.resize(base - 1);
            return result;
        }

        CUFF_COLD Type methodOf(const Site &at, const MethodCall &call, const Type &receiver, size_t base)
        {
            const bool object = receiver.kinds == kObjectKind;
            if ((receiver.kinds & kObjectKind) && (!object || !receiver.cls))
            {
                mayNotEnd_ = true;
                return Type();
            }
            if (object)
            {
                const ClassInfo &cls = *receiver.cls;
                if (const ClassInfo::Method *m = cls.findMethod(call.nameId))
                {
                    mayNotEnd_ = true;
                    if (!closed(receiver)) // a class that extends it can have a method of its own there
                        return Type();
                    if (!m->decl->isPrivate || m->owner == owner_)
                        return invoke(at, *m->decl, call.name, call.args, base);
                    report(at.node, [&] { Interpreter::throwPrivate(*m->owner, call.name, "method", call.loc); });
                    return Type();
                }
                if (at.awaited || !closed(receiver))
                {
                    mayNotEnd_ = true;
                    return Type();
                }
            }
            // A library function that takes the receiver first.
            unsigned bits = object && receiver.cls == in_.taskClass_.get() ? unsigned(RecvTask) : 0u;
            for (unsigned k = 0; k <= static_cast<unsigned>(ValueType::Object); ++k)
                if (receiver.kinds & (1u << k))
                    bits |= receiverBit(static_cast<ValueType>(k));
            const MethodEntry *entry = nullptr;
            const auto entries = in_.builtinMethods_.find(call.nameId);
            if (entries != in_.builtinMethods_.end())
                for (const Interpreter::BoundMethod &b : entries->second)
                    if (b.entry->receivers & bits)
                    {
                        if (entry)
                            return Type();
                        entry = b.entry;
                    }
            if (!entry)
            {
                report(at.node, [&]
                       {
                           if (object)
                               Interpreter::throwNoMethod(*receiver.cls, call.name, call.nameId, call.loc);
                           Interpreter::throwNoBuiltinMethod(sample(receiver), call.name, call.loc);
                       });
                return Type();
            }
            if (at.awaited)
            {
                report(at.node, [&] { Interpreter::throwAwaitOnNonAsync(call.name, call.loc); });
                return Type();
            }
            if (in_.hostNatives_.count(entry->function))
                return Type();
            if (!in_.natives_.count(entry->function) && !in_.usedLibraries_.count(entry->library))
            {
                if (known())
                    report(at.node, [&] { Interpreter::throwMethodNeedsLibrary(sample(receiver), call.name, *entry, call.loc); });
                return Type();
            }
            const Signature *s = signatureOf(entry->function);
            return s ? library(at, *s, call.args, base - 1, 1) : Type();
        }

        // super.name(...): the method is the parent's, whatever the object is.
        CUFF_COLD Type superCall(const SuperCall &call, const AwaitExpr *aw)
        {
            const Site at{aw ? static_cast<const void *>(aw) : &call, call.loc, aw != nullptr};
            const size_t base = argumentTypes(call.args);
            mayNotEnd_ = true;
            Type result;
            const ClassInfo *parent = owner_ ? owner_->parent.get() : nullptr;
            const ClassInfo::Method *m = parent ? parent->findMethod(call.nameId) : nullptr;
            if (m && m->decl->isPrivate && m->owner != owner_)
                report(at.node, [&] { Interpreter::throwPrivate(*m->owner, call.name, "method", call.loc); });
            else if (m)
                result = invoke(at, *m->decl, call.name, call.args, base);
            else if (parent)
                report(at.node, [&] { Interpreter::throwNoMethod(*parent, call.name, call.nameId, call.loc); });
            arguments_.resize(base);
            return result;
        }

        CUFF_COLD Type awaited(const AwaitExpr &aw)
        {
            mayNotEnd_ = true;
            const Expr &call = *aw.call;
            switch (call.kind)
            {
            case ExprKind::FunctionCall:
                return functionCall(*std::get_if<FunctionCall>(&call.data), &aw);
            case ExprKind::SuperCall:
                return superCall(*std::get_if<SuperCall>(&call.data), &aw);
            case ExprKind::MethodCall:
            {
                const auto &m = *std::get_if<MethodCall>(&call.data);
                return methodCall(m, m.target ? expression(*m.target) : withTypes_.empty() ? Type() : withTypes_.back(), &aw);
            }
            default:
            {
                const Type task = expression(call);
                if (!mayStore(bc::kClassTypeBase + in_.taskClass_->nameId, task))
                    report(&aw, [&]
                           {
                               Value v = sample(task);
                               in_.awaitTask(v, aw);
                           });
                return Type();
            }
            }
        }
    };

    inline void Interpreter::check(const Program &program, bc::VarTable &vars, size_t from, bool missingModules)
    {
        Checker(*this, program, vars, missingModules).run(from);
    }

}
