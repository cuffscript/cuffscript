#pragma once

#include "../common/Text.h"
#include "../common/Token.h"
#include "../common/Attributes.h"
#include "../common/CuffError.h"
#include "../common/Limits.h"
#include "../common/SourceText.h"
#include "../common/WordHints.h"
#include "ASTNodes.h"
#include <algorithm>
#include <cstdio>
#include <vector>
#include <string>
#include <utility>

namespace cuff
{

    inline bool isWordLikeToken(const Token &t)
    {
        if (t.is(TokenType::STRING) || t.is(TokenType::FSTRING) || t.is(TokenType::NUMBER) || t.is(TokenType::PATTERN))
            return false;
        if (t.value.empty())
            return false;
        if (!(ascii::isLetter(static_cast<unsigned char>(t.value[0])) || t.value[0] == '_'))
            return false;
        for (char c : t.value)
            if (!(ascii::isLetterOrDigit(static_cast<unsigned char>(c)) || c == '_'))
                return false;
        return true;
    }

    // A token that can be used as a name: a reserved word never can.
    inline bool isNameToken(const Token &t)
    {
        return t.is(TokenType::IDENTIFIER);
    }

    CUFF_COLD inline std::string reservedWordHint(const Token &word)
    {
        return "'" + word.value + "' is a reserved word, so it cannot be used as a name";
    }

    struct DeclaredNames;

    // Where the parser is in the program, as far as the rules of `self`, `super`, `.name` and `class` are concerned.
    // An f-string's expression is parsed by a parser of its own that starts from a copy of the outer context.
    struct ParseContext
    {
        int blockDepth = 0;     // bodies of if, loop, with, func, class and or_else that enclose the statement
        bool inFunction = false;
        bool inMethod = false;  // `self` is available
        bool hasParent = false; // `super` is available
        int withDepth = 0;      // `with` blocks enclosing the statement within the same function
        const std::vector<uint32_t> *modules = nullptr; // the names of the modules that the program uses
        DeclaredNames *names = nullptr;                 // those of the function around the statement
    };

    // How a token reads in an error message: "end of line" rather than a raw '\n'.
    inline std::string describeToken(const Token &t)
    {
        switch (t.type)
        {
        case TokenType::NEWLINE:
            return "end of line";
        case TokenType::EOF_TOKEN:
            return "end of file";
        case TokenType::INDENT:
        case TokenType::DEDENT:
            return "a change of indentation";
        case TokenType::PATTERN:
            return "a pattern literal";
        default:
            return "'" + t.value + "'";
        }
    }

    // Lowest stack address the parser's recursion may reach; 0 = no floor.
    inline uintptr_t &parseStackFloor()
    {
        static thread_local uintptr_t floor = 0;
        return floor;
    }

    struct ParseStackFloorScope
    {
        uintptr_t previous;
        ParseStackFloorScope()
        {
            previous = parseStackFloor();
            const uintptr_t sp = stackPointer();
            size_t avail = availableStackBytes();
            size_t budget = avail
                                ? (avail > limits::kParseStackMargin ? avail - limits::kParseStackMargin : avail / 2)
                                : limits::kParseStackBudget;
            budget = std::min(budget, limits::kParseStackBudget);
            parseStackFloor() = sp > budget ? sp - budget : 0;
#ifdef CUFF_DEBUG_STACK
            std::fprintf(stderr, "[parse-stack] sp=%zu avail=%zu budget=%zu floor=%zu\n",
                         (size_t)sp, avail, budget, (size_t)parseStackFloor());
#endif
        }
        ~ParseStackFloorScope() { parseStackFloor() = previous; }
    };

    // Counts native recursion across all parsers (f-string sub-parsers included) so hostile nesting fails cleanly.
    class ParseDepthScope
    {
    public:
        explicit ParseDepthScope(const SourceLocation &loc)
        {
            const uintptr_t floor = parseStackFloor();
            if (++depth() > limits::kMaxParseDepth || (floor != 0 && stackPointer() < floor))
            {
                --depth();
                throw SyntaxError(ErrorCode::NestingTooDeep,
                                  "code is nested too deeply (maximum nesting depth is " +
                                      std::to_string(limits::kMaxParseDepth) + ")",
                                  loc);
            }
        }
        ~ParseDepthScope() { --depth(); }
        ParseDepthScope(const ParseDepthScope &) = delete;
        ParseDepthScope &operator=(const ParseDepthScope &) = delete;

    private:
        static int &depth()
        {
            static thread_local int d = 0;
            return d;
        }
    };

    class ParserCore;

    // The names that the blocks around the statement being parsed have declared, in their order. Looking through a few is
    // quickest; once there have been many, `bits` has one set for each of them as well.
    struct DeclaredNames
    {
        std::vector<uint32_t> list;
        size_t earlier = 0; // how many of them, at the start, earlier texts of the program declared
        // The names of modules that stand for a variable somewhere in the function, and those read as `module.name`: one name
        // cannot do both, wherever in the function that is (ParserCore::useModuleName).
        std::vector<uint32_t> moduleVariables, modulesRead;

        CUFF_NOINLINE bool has(uint32_t id) const
        {
            if (bits.empty())
                return std::find(list.begin(), list.end(), id) != list.end();
            return id / 64 < bits.size() && (bits[id / 64] >> id % 64 & 1) != 0;
        }
        CUFF_NOINLINE void add(uint32_t id)
        {
            list.push_back(id);
            if (bits.empty() && list.size() <= kFew)
                return;
            for (size_t k = bits.empty() ? 0 : list.size() - 1; k < list.size(); ++k)
            {
                if (list[k] / 64 >= bits.size())
                    bits.resize(list[k] / 64 + 1);
                bits[list[k] / 64] |= uint64_t{1} << list[k] % 64;
            }
        }
        CUFF_NOINLINE void keepFirst(size_t count)
        {
            for (size_t k = count; k < list.size() && !bits.empty(); ++k)
                bits[list[k] / 64] &= ~(uint64_t{1} << list[k] % 64);
            list.resize(count);
        }
        void swap(DeclaredNames &other) noexcept
        {
            list.swap(other.list);
            bits.swap(other.bits);
            moduleVariables.swap(other.moduleVariables);
            modulesRead.swap(other.modulesRead);
            std::swap(earlier, other.earlier);
        }

    private:
        static constexpr size_t kFew = 64;
        std::vector<uint64_t> bits; // by a name's number; empty until there are many
    };

    // The names a block declares are forgotten when the block ends: a sibling block may use them again.
    struct NameScope
    {
        DeclaredNames &names;
        size_t mark;
        explicit NameScope(DeclaredNames &n) : names(n), mark(n.list.size()) {}
        ~NameScope() { names.keepFirst(mark); }
        NameScope(const NameScope &) = delete;
        NameScope &operator=(const NameScope &) = delete;
    };

    // A function starts with no names declared: it cannot see the variables of the code around it, nor those that
    // earlier texts declared.
    struct FunctionNames
    {
        DeclaredNames &names;
        DeclaredNames saved;
        explicit FunctionNames(DeclaredNames &n) : names(n) { names.swap(saved); }
        ~FunctionNames() { names.swap(saved); }
        FunctionNames(const FunctionNames &) = delete;
        FunctionNames &operator=(const FunctionNames &) = delete;
    };

    // Restores the parse context when a construct that changes it is left (also when parsing it fails).
    struct ContextGuard
    {
        ParserCore &core;
        ParseContext saved;
        explicit ContextGuard(ParserCore &c);
        ~ContextGuard();
        ContextGuard(const ContextGuard &) = delete;
        ContextGuard &operator=(const ContextGuard &) = delete;
    };

    class ParserCore
    {
    public:
        std::vector<Token> tokens;
        size_t pos = 0;
        SourceRef source; // the text the tokens came from; stamped onto every function declared (see SourceText.h)
        ParseContext ctx;
        DeclaredNames declared;
        // What the program is told about what was read (Program).
        std::vector<std::string> libraries;
        std::vector<uint32_t> blockFunctions;
        std::vector<const UseStmt *> uses;
        std::vector<uint32_t> modules; // the names that `name.member` can be a variable of
        bool loadsModule = false; // since the last statement of the top level
        bool functionsLoadModules = false;

        explicit ParserCore(std::vector<Token> t, SourceRef src = nullptr) : tokens(std::move(t)), source(std::move(src)) {}

        const Token &current() const { return tokens[pos]; }

        const Token &peek(int ahead = 0) const
        {
            size_t idx = pos + ahead;
            if (idx >= tokens.size())
                return tokens.back();
            return tokens[idx];
        }

        bool atEnd() const
        {
            return current().is(TokenType::EOF_TOKEN);
        }

        bool check(TokenType t) const
        {
            return current().is(t);
        }

        bool checkAny(std::initializer_list<TokenType> types) const
        {
            for (TokenType t : types)
            {
                if (current().is(t))
                    return true;
            }
            return false;
        }

        const Token &advance()
        {
            if (!atEnd())
                ++pos;
            return tokens[pos - 1];
        }

        // A hint for a token that was once part of the language and now only stands where something else is
        // expected: the old spelling of an operation, with what to write instead. Empty when there is none.
        CUFF_COLD std::string hintForUnexpected() const
        {
            const Token &t = current();
            if (t.is(TokenType::IDENTIFIER) && t.value == "IS")
            {
                if (peek(1).is(TokenType::STRING))
                    return "use `matches p\"" + peek(1).value + "\"i` for a case-insensitive pattern test";
                return "use `matches p\"...\"i` for a case-insensitive pattern test";
            }
            const Token *before = pos > 0 ? &tokens[pos - 1] : nullptr;
            const Token *beforeThat = pos > 1 ? &tokens[pos - 2] : nullptr;
            if (t.is(TokenType::ASSIGN))
                return beforeThat && beforeThat->is(TokenType::CONSTANT)
                           ? "a constant says its type too: `constant number " + before->value + " = ...`"
                           : "`=` stores a value in a variable; to compare two values write `is`";
            if (t.is(TokenType::BANG) && peek(1).is(TokenType::ASSIGN))
                return "to compare two values write `is not`";
            if (t.is(TokenType::SLASH) && peek(1).is(TokenType::SLASH))
                return "a comment is written `note: ...`";
            if (t.type >= TokenType::PLUS_ASSIGN && t.type <= TokenType::SLASH_ASSIGN)
                return "`x " + t.value + " value` is a statement of its own, and gives no value";
            if (before && t.is(TokenType::PLUS) && before->is(TokenType::PLUS))
                return "to add one write `x += 1`";
            if (before && peek(1).is(TokenType::ASSIGN))
            {
                if (t.is(TokenType::PLUS) || t.is(TokenType::MINUS) || t.is(TokenType::STAR) || t.is(TokenType::SLASH))
                    return "write `" + t.value + "=` without a space in it";
                if (t.is(TokenType::PERCENT) || t.is(TokenType::POWER))
                    return "there is no short form for this one: write `x = x " + t.value + " value`";
            }
            const bool afterWord = before && (before->is(TokenType::IDENTIFIER) || before->is(TokenType::FUNCTION));
            // Any keyword written where a declaration has its name: `number if = 1`, `func end() do:`, `func number end() do:`.
            const bool afterFunc = before && (before->is(TokenType::FUNCTION) || (beforeThat && beforeThat->is(TokenType::FUNCTION)));
            if (isReservedWord(t.type) && afterWord && (peek(1).is(TokenType::ASSIGN) || (afterFunc && peek(1).is(TokenType::LPAREN))))
                return reservedWordHint(t);
            switch (t.type)
            {
            case TokenType::KW_IN:
                if (!peek(1).is(TokenType::COMMA) && !peek(1).is(TokenType::RPAREN))
                    return "to look for a value in a list, a map or a str write `contains(xs, value)`";
                [[fallthrough]];
            case TokenType::ADD:
            case TokenType::TO:
            case TokenType::GLOBAL:
            case TokenType::NOT:
            case TokenType::FROM:
            case TokenType::AT:
                if (afterWord)
                    return reservedWordHint(t);
                if (t.is(TokenType::NOT))
                    return "`not` only follows `is`; to negate a condition write `!`, for example `!ready`";
                break;
            case TokenType::IDENTIFIER:
                if (before && before->is(TokenType::IDENTIFIER) && namesType(before->value) && !peek(1).is(TokenType::ASSIGN))
                    return "to declare '" + t.value + "' write `" + before->value + " " + t.value + " = value`";
                break;
            default:
                break;
            }
            // A word of another language, which reads as a name here, at the start of the statement or where the error is.
            const auto startsStatement = [](const Token *earlier)
            { return !earlier || earlier->is(TokenType::NEWLINE) || earlier->is(TokenType::INDENT) || earlier->is(TokenType::DEDENT) || earlier->is(TokenType::COLON); };
            const char *hint = before && before->is(TokenType::IDENTIFIER) && startsStatement(beforeThat) ? hintForWord(before->value) : nullptr;
            if (!hint && (t.is(TokenType::IDENTIFIER) || t.is(TokenType::WHILE)))
                hint = hintForWord(t.value);
            if (!hint && before && before->is(TokenType::IDENTIFIER))
                hint = hintForWord(before->value);
            return hint ? hint : "";
        }

        [[noreturn]] CUFF_COLD void failUnexpected(const std::string &errMsg) const { failUnexpected(errMsg, hintForUnexpected()); }

        [[noreturn]] CUFF_COLD void failUnexpected(const std::string &errMsg, const std::string &hint) const
        {
            throw SyntaxError(ErrorCode::UnexpectedToken, errMsg + " (got " + describeToken(current()) + ")", current().location, hint);
        }

        Token consume(TokenType t, const std::string &errMsg)
        {
            if (!check(t))
                failUnexpected(errMsg);
            return advance();
        }

        static constexpr const char *kOneEnd = "an `if` has one `end`, after its last `else`";

        // The closing 'end' of a block. When it is missing, say where the block was opened: the mistake is
        // rarely where the text runs out.
        Token consumeEnd(const std::string &errMsg, const SourceLocation &openedAt)
        {
            if (!check(TokenType::END))
            {
                std::string hint = check(TokenType::ELSE) ? kOneEnd : hintForUnexpected();
                if (hint.empty())
                    hint = "the block opened at " + openedAt.toString() + " has no matching 'end'";
                throw SyntaxError(ErrorCode::UnexpectedToken, errMsg + " (got " + describeToken(current()) + ")",
                                  current().location, hint);
            }
            return advance();
        }

        // The bracket that closes a list, a call and so on.
        void consumeClosing(TokenType bracket, const char *errMsg)
        {
            if (!match(bracket))
                failOpenBracket(errMsg);
        }

        // A line may break anywhere before a closing bracket, so what stands in its place can be the next statement: the
        // mistake is then where the line that was left open ends.
        [[noreturn]] CUFF_COLD void failOpenBracket(const char *errMsg) const
        {
            const Token &last = tokens[pos > 0 ? pos - 1 : 0];
            if (!source || atEnd() || current().location.line <= last.location.line || last.value.find('\n') != std::string::npos)
                failUnexpected(errMsg);
            const size_t end = source->text.find_first_of("\r\n", static_cast<size_t>(last.location.offset));
            throw SyntaxError(ErrorCode::UnexpectedToken,
                              errMsg + (" (got " + describeToken(current()) + " on line " + std::to_string(current().location.line) + ")"),
                              locationAfter(source->text, last.location, end),
                              "inside brackets a line break counts as a space: close the bracket, or put a ',' between two values");
        }

        bool match(TokenType t)
        {
            if (check(t))
            {
                advance();
                return true;
            }
            return false;
        }

        void skipNewlines()
        {
            while (check(TokenType::NEWLINE) || check(TokenType::INDENT) || check(TokenType::DEDENT))
            {
                advance();
            }
        }

        bool peekTerminator(std::initializer_list<TokenType> terminators) const
        {
            size_t idx = pos;
            while (idx < tokens.size())
            {
                TokenType tt = tokens[idx].type;
                if (tt == TokenType::NEWLINE || tt == TokenType::INDENT || tt == TokenType::DEDENT)
                {
                    ++idx;
                    continue;
                }
                for (TokenType term : terminators)
                {
                    if (tt == term)
                        return true;
                }
                return false;
            }
            return false;
        }

        // The start of a block whose `do:` ends its line. The lines of the body are indented one level deeper than the
        // header; a body with nothing in it (`end`, `else` or the end of the text comes next) needs no indentation.
        void openBody()
        {
            while (check(TokenType::NEWLINE))
                advance();
            if (check(TokenType::INDENT))
            {
                advance();
                return;
            }
            if (peekTerminator({TokenType::END, TokenType::ELSE, TokenType::EOF_TOKEN}))
                return;
            size_t idx = pos;
            while (tokens[idx].is(TokenType::DEDENT))
                ++idx;
            throw SyntaxError(ErrorCode::UnexpectedToken, "expected the lines of the block to be indented (got " + describeToken(tokens[idx]) + ")",
                              tokens[idx].location, "indent the body one level deeper than the line that ends with 'do:'");
        }

        // Between the lines of a block body: line breaks, and the end of a deeper level. A line indented deeper than the
        // one before it, where no block was opened, does not belong to the body.
        void skipBodyBreaks()
        {
            while (check(TokenType::NEWLINE) || check(TokenType::DEDENT))
                advance();
            if (check(TokenType::INDENT))
                throw SyntaxError(ErrorCode::UnexpectedToken, "unexpected indentation", current().location,
                                  "every line of a block is indented the same, one level deeper than the line that ends with 'do:'");
        }

        // Whether the statement just parsed is complete: a statement ends at the end of its line, or where the
        // construct around a one-line form ends.
        bool atStatementEnd() const
        {
            switch (current().type)
            {
            case TokenType::NEWLINE:
            case TokenType::EOF_TOKEN:
            case TokenType::END:
            case TokenType::ELSE:
            case TokenType::DEDENT:
            case TokenType::OR_ELSE:
                return true;
            default:
                return false;
            }
        }

        // A name: a variable, parameter, member or class. `what` completes "expected ... name".
        Token consumeName(const std::string &errMsg)
        {
            if (!isNameToken(current()))
                failUnexpected(errMsg);
            return advance();
        }

        // A name given to a new variable. Within one function (or the top level of a program) a name is declared once,
        // wherever the block that declares it sits inside the ones around it.
        void declareName(const Token &name)
        {
            const uint32_t id = internName(name.value);
            if (declared.has(id))
            {
                const auto earlierEnd = declared.list.begin() + static_cast<std::ptrdiff_t>(declared.earlier);
                const bool here = std::find(declared.list.begin(), earlierEnd, id) == earlierEnd;
                throw SyntaxError(ErrorCode::DuplicateDeclaration, "'" + name.value + (here ? "' is already declared here" : "' is already declared"),
                                  name.location, "give it a new value with `" + name.value + " = ...`, or choose another name");
            }
            declared.add(id);
            variableNamed(name.value, name.location);
        }

        // Whether `name` is the name of a module that the program uses. Most programs use none.
        bool isModule(const std::string &name) const
        {
            return ctx.modules && !ctx.modules->empty() &&
                   std::find(ctx.modules->begin(), ctx.modules->end(), internName(name)) != ctx.modules->end();
        }

        // A variable of the function being read has this name.
        void variableNamed(const std::string &name, const SourceLocation &loc)
        {
            if (isModule(name))
                useModuleName(name, loc, ctx.names->moduleVariables, ctx.names->modulesRead, false);
        }

        // `name.member` is read, where `name` is a module. An earlier text of the program can have a variable of the name.
        void moduleRead(const std::string &name, const SourceLocation &loc)
        {
            useModuleName(name, loc, ctx.names->modulesRead, ctx.names->moduleVariables, ctx.names->has(internName(name)));
        }

        CUFF_COLD static void useModuleName(const std::string &name, const SourceLocation &loc, std::vector<uint32_t> &names,
                                            const std::vector<uint32_t> &others, bool ambiguous)
        {
            const uint32_t id = internName(name);
            if (ambiguous || std::find(others.begin(), others.end(), id) != others.end())
                throw SyntaxError(ErrorCode::AmbiguousName, "'" + name + "' is a variable here and also a module that this file uses", loc,
                                  "give the variable another name");
            if (std::find(names.begin(), names.end(), id) == names.end())
                names.push_back(id);
        }

        // The name after a '.': any word, even one that is a keyword elsewhere (`text.repeat(3)`), because a dot leaves
        // no doubt about what the word is.
        Token consumeMemberName(const std::string &errMsg)
        {
            if (!isWordLikeToken(current()))
                failUnexpected(errMsg);
            return advance();
        }
    };

    inline ContextGuard::ContextGuard(ParserCore &c) : core(c), saved(c.ctx) {}
    inline ContextGuard::~ContextGuard() { core.ctx = saved; }

    inline void requireSelfContext(const ParserCore &p, const Token &tok)
    {
        if (!p.ctx.inMethod)
            throw SyntaxError(ErrorCode::UnexpectedToken, "'self' can only be used inside a method", tok.location,
                              "a method is a func declared in a class body");
    }

    inline void requireWithContext(const ParserCore &p, const Token &tok)
    {
        if (p.ctx.withDepth == 0)
            throw SyntaxError(ErrorCode::UnexpectedToken, "'.name' can only be used inside a 'with' block", tok.location,
                              "write object.name to reach a member of an object");
    }

}
