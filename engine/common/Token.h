#pragma once

#include "SourceText.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace cuff
{

    // Every sign and every reserved word of the language, once: the name of its token and how it is written. The kinds of
    // tokens, their names in a listing and the words the lexer knows are all made from these two lists.
#define CUFF_SIGNS(X)                                                                                                  \
    X(PLUS, "+") X(MINUS, "-") X(STAR, "*") X(SLASH, "/") X(PERCENT, "%") X(POWER, "**")                               \
    X(GE, ">=") X(LE, "<=") X(GT, ">") X(LT, "<") X(BANG, "!")                                                         \
    X(LPAREN, "(") X(RPAREN, ")") X(LBRACKET, "[") X(RBRACKET, "]") X(LBRACE, "{") X(RBRACE, "}")                      \
    X(COMMA, ",") X(COLON, ":") X(DOT, ".") X(TILDE, "~") X(ASSIGN, "=")                                               \
    X(PLUS_ASSIGN, "+=") X(MINUS_ASSIGN, "-=") X(STAR_ASSIGN, "*=") X(SLASH_ASSIGN, "/=")

    // KW_IN, KW_TRUE and KW_FALSE: IN, TRUE and FALSE are macros of <windows.h>.
#define CUFF_RESERVED_WORDS(X)                                                                                         \
    X(CONSTANT, "constant") X(GLOBAL, "global") X(ADD, "add") X(REMOVE, "remove") X(TO, "to") X(AT, "at")              \
    X(IF, "if") X(ELSE, "else") X(DO, "do") X(END, "end") X(WITH, "with") X(OR_ELSE, "or_else")                        \
    X(LOOP, "loop") X(REPEAT, "repeat") X(WHILE, "while") X(EACH, "each") X(KW_IN, "in")                               \
    X(STOP, "stop") X(SKIP, "skip") X(RETURN, "return") X(FAIL, "fail") X(AWAIT, "await")                              \
    X(USE, "use") X(FROM, "from") X(NOTE, "note") X(ENDNOTE, "endnote")                                                \
    X(FUNCTION, "func") X(ASYNC, "async") X(PURE, "pure") X(PRIVATE, "private")                                        \
    X(CLASS, "class") X(EXTENDS, "extends") X(SELF, "self") X(SUPER, "super")                                          \
    X(NOT, "not") X(AND, "and") X(OR, "or") X(IS, "is") X(MATCHES, "matches") X(ISA, "isa")                            \
    X(KW_TRUE, "true") X(KW_FALSE, "false") X(EMPTY, "empty")

    // The tokenizer gives every word as WORD; the lexer makes it a reserved word or an IDENTIFIER.
    enum class TokenType
    {
#define CUFF_TOKEN_ENUM(name, text) name,
        WORD,
        NUMBER,
        STRING,
        FSTRING,
        PATTERN,
        CUFF_SIGNS(CUFF_TOKEN_ENUM)
        NEWLINE,
        INDENT,
        DEDENT,
        EOF_TOKEN,
        CUFF_RESERVED_WORDS(CUFF_TOKEN_ENUM)
        IDENTIFIER,
#undef CUFF_TOKEN_ENUM
    };

    inline bool isReservedWord(TokenType t) { return t > TokenType::EOF_TOKEN && t < TokenType::IDENTIFIER; }

    inline const char *tokenTypeName(TokenType t)
    {
#define CUFF_TOKEN_TEXT(name, text) text,
        static const char *const names[] = {"WORD", "NUMBER", "STRING", "FSTRING", "PATTERN",
                                            CUFF_SIGNS(CUFF_TOKEN_TEXT) "NEWLINE", "INDENT", "DEDENT", "EOF",
                                            CUFF_RESERVED_WORDS(CUFF_TOKEN_TEXT) "IDENTIFIER"};
#undef CUFF_TOKEN_TEXT
        static_assert(sizeof names / sizeof *names == static_cast<size_t>(TokenType::IDENTIFIER) + 1, "a name for every kind of token");
        return names[static_cast<size_t>(t)];
    }

    // Flag bits of a PATTERN token (the letters written after the closing quote of p"...").
    constexpr uint8_t kPatternFlagIgnoreCase = 1;
    constexpr uint8_t kPatternFlagMultiline = 2;

    struct Token
    {
        TokenType type;
        std::string value;
        SourceLocation location;
        bool hasSpaceBefore = false;
        uint8_t patternFlags = 0;
        int indentLevel = 0;

        Token() = default;
        Token(TokenType t, std::string v, SourceLocation loc, bool space = false, int indent = 0)
            : type(t), value(std::move(v)), location(loc), hasSpaceBefore(space), indentLevel(indent) {}

        bool is(TokenType t) const { return type == t; }
    };

}
